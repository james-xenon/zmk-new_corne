static bool critical_warning_allowed(void) {
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    int pct = corne_battery_read_percent(); /* cached SOC, no ADC read */
    return !ws2812_usb_vbus_present() && pct >= 0 &&
           pct <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL &&
           indication_allowed(true);
#else
    return false;
#endif
}

static bool animation_should_abort(void) {
    return atomic_get(&animation_abort) != 0 ||
           (critical_animation_running && !critical_warning_allowed());
}

/* Only an already-running critical warning slices its hold/gap waits.
 * Ordinary animations keep their old single interruptible wait. */
static bool animation_sleep(uint32_t ms) {
    if (animation_should_abort()) {
        return true;
    }
    while (ms > 0) {
        uint32_t step = critical_animation_running ? MIN(ms, 20U) : ms;
        if (k_sem_take(&animation_abort_sem, K_MSEC(step)) == 0 || animation_should_abort()) {
            return true;
        }
        ms -= step;
    }
    return false;
}

/* Both fade helpers return true when aborted. */
static bool fade_from_black_to_color(struct led_rgb color, uint16_t duration_ms) {
    if (animation_should_abort()) {
        return true;
    }
	uint16_t steps = fade_step_count(duration_ms);
	if (steps == 0) {
		return set_all_pixels(color) < 0;
	}

	uint16_t delay_ms = MAX(1, duration_ms / steps);

	for (uint16_t step = 0; step <= steps; step++) {
		if (animation_should_abort() || set_all_pixels(scale_rgb(color, step, steps)) < 0 || animation_sleep(delay_ms)) {
			return true;
		}
	}
	return false;
}

static bool fade_from_color_to_black(struct led_rgb color, uint16_t duration_ms) {
    if (animation_should_abort()) {
        return true;
    }
	uint16_t steps = fade_step_count(duration_ms);
	if (steps == 0) {
		return set_all_pixels((struct led_rgb){0, 0, 0}) < 0;
	}

	uint16_t delay_ms = MAX(1, duration_ms / steps);

	for (uint16_t step = 0; step <= steps; step++) {
		if (animation_should_abort() || set_all_pixels(scale_rgb(color, steps - step, steps)) < 0 || animation_sleep(delay_ms)) {
			return true;
		}
	}
	return false;
}

static bool periodic_indication_allowed(void) {
#if IS_ENABLED(CONFIG_WS2812_WIDGET_AUTO_DISABLE_AFTER_INACTIVITY)
	if (display_elapsed_ms() > CONFIG_WS2812_WIDGET_INACTIVITY_DISABLE_MS) {
		return false;
	}
#endif
	return true;
}

static bool indication_allowed(bool periodic) {
	if (!initialized || !widget_enabled || !atomic_get(&activity_active) || display_is_idle()) {
		return false;
	}

	if (corne_activity_sleep_transition() || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP) {
		return false;
	}

	if (periodic && (zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE ||
	                 !periodic_indication_allowed())) {
		return false;
	}

	return true;
}

/* Desired blanking and confirmed rail reconciliation are distinct.
 * The normal path still has a lock-free fast check on ordinary key presses.
 * The RGB manager retries a failed OFF; no periodic power polling is added. */
static int ws2812_set_idle_display_local(bool off) {
	if (!off && (corne_activity_sleep_transition() || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP)) {
		return -EBUSY;
	}
	if (!initialized || !device_is_ready(led_strip)) {
		atomic_set(&idle_display_off, off);
		atomic_set(&idle_reconcile_pending, 1);
		return -EAGAIN;
	}
	if (off == display_is_idle() && !atomic_get(&idle_reconcile_pending)) {
		return 0;
	}

	int rc = 0;
	ws2812_lock_interrupting();
    /* Both halves reject stale OFF jobs after fresh physical activity.
     * Actual system sleep and the common error retry remain authoritative. */
    if (off && !display_is_idle() && !corne_activity_sleep_transition() &&
        zmk_activity_get_state() != ZMK_ACTIVITY_SLEEP && !display_idle_due()) {
        ws2812_lighting_unlock();
        return -EAGAIN;
    }

	/* Recheck after waiting for the animation / LED strip. */
	if (!off && (corne_activity_sleep_transition() || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP)) {
		ws2812_lighting_unlock();
		return -EBUSY;
	}
	if (off != display_is_idle() || atomic_get(&idle_reconcile_pending)) {
		atomic_set(&idle_display_off, off);
		if (off) {
            atomic_inc(&display_epoch);
            k_msgq_purge(&indicator_msgq);
			rc = zmk_rgb_underglow_widget_set_idle(true);
			if (widget_owns_strip) {
				/* Releasing the owner reconciles OFF again. Use its result. */
				rc = release_widget_strip_locked();
			}
		} else {
			if (static_lighting_needed() && atomic_get(&activity_active) &&
                zmk_activity_get_state() == ZMK_ACTIVITY_ACTIVE) {
				(void)acquire_widget_strip_locked();
			}
			rc = zmk_rgb_underglow_widget_set_idle(false);
			if (rc == 0) {
				rc = sync_static_lighting_locked();
			} else {
				(void)release_widget_strip_locked();
				LOG_WRN("WS2812 wake failed: %d", rc);
			}
		}
		atomic_set(&idle_reconcile_pending, rc != 0);
	}
	ws2812_lighting_unlock();
	refresh_battery_reminder();
	return rc;
}

void ws2812_apply_idle_sync(bool off) {
	int rc = ws2812_set_idle_display_local(off);
	if (off && rc == 0 && display_is_idle() &&
	    !atomic_get(&idle_reconcile_pending)) {
		/* Keep the peripheral fallback if the actual OFF command failed. */
		k_work_cancel_delayable(&idle_work);
	}
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#if !DT_NODE_EXISTS(DT_NODELABEL(ws2812_async))
#error "ws2812_async behavior node not found: add #include <behaviors/ws2812_activity_sync.dtsi> to the keymap"
#endif

/* Keep the peripheral's local idle timer aligned while the user is typing on
the central half.  The peripheral already sees its own key presses locally,
so only central-originated activity needs to be mirrored. */
#define WS2812_ACTIVITY_SYNC_INTERVAL_MS 10000U
static int64_t last_activity_sync_ms;
static atomic_t corne_snapshot_sequence;

static uint32_t corne_right_snapshot_param(bool include_rgb) {
    uint32_t sequence = (uint32_t)atomic_inc(&corne_snapshot_sequence) & CORNE_SNAPSHOT_SEQUENCE_MASK;
    uint32_t value = CORNE_SNAPSHOT_TAG | (sequence << 10) |
                     (zmk_keymap_layer_state() & CORNE_RIGHT_LAYER_MASK);
    bool on;
    if (include_rgb && zmk_rgb_underglow_get_state(&on) == 0) {
        value |= CORNE_SNAPSHOT_RGB_VALID | (on ? CORNE_SNAPSHOT_RGB_ON : 0);
    }
    return value;
}

static int corne_queue_layer_snapshot(void) {
    struct zmk_behavior_binding binding = {
        .behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(ws2812_async)),
        .param1 = 2,
        .param2 = corne_right_snapshot_param(true),
    };
    struct zmk_behavior_binding_event event = {.position = 0, .timestamp = k_uptime_get()};
    return zmk_behavior_queue_add(&event, binding, true, 0);
}

/* Retry directly to the peripheral, not behind delayed keymap macros. The
 * immediate layer update still uses the original behavior queue path. */
static int corne_send_right_snapshot(void) {
    struct zmk_behavior_binding binding = {
        .behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(ws2812_async)),
        .param1 = 2,
        .param2 = corne_right_snapshot_param(true),
    };
    struct zmk_behavior_binding_event event = {.position = 0, .timestamp = k_uptime_get()};
    return zmk_split_central_invoke_behavior(0, &binding, event, true);
}

/* Two finite retries with a fresh state snapshot, no periodic wakeup.
 * Re-arm on layer changes or discovery of the peripheral behavior handle. */
static atomic_t corne_snapshot_retries;
static void corne_snapshot_retry_handler(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(corne_snapshot_retry_work, corne_snapshot_retry_handler);
static void corne_snapshot_retry_handler(struct k_work *work) {
    ARG_UNUSED(work);
    atomic_val_t remaining = atomic_get(&corne_snapshot_retries);
    if (remaining <= 0 || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP) {
        return;
    }
    if (!atomic_cas(&corne_snapshot_retries, remaining, remaining - 1)) {
        return;
    }
    int rc = corne_send_right_snapshot();
    if (rc != 0) {
        LOG_WRN("Corne right state snapshot send failed: %d", rc);
    }
    if (atomic_get(&corne_snapshot_retries) > 0) {
        k_work_reschedule(&corne_snapshot_retry_work, K_MSEC(750));
    }
}

void corne_v18_schedule_sync(void);
void corne_right_layers_resync(void);
void corne_right_layers_resync(void) {
    corne_v18_schedule_sync();
    atomic_set(&corne_snapshot_retries, 2);
    k_work_reschedule(&corne_snapshot_retry_work, K_MSEC(250));
}

static void forward_activity_to_all_halves(void) {
	struct zmk_behavior_binding binding = {
		.behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(ws2812_async)),
		.param1 = 0,
		.param2 = corne_right_snapshot_param(true),
	};

	struct zmk_behavior_binding_event event = {
		.position = 0,
		.timestamp = k_uptime_get(),
	};

	int rc = zmk_behavior_queue_add(&event, binding, true, 0);
	if (rc != 0) {
		LOG_WRN("WS2812 activity sync queue full: %d", rc);
	}
}

/* The central half owns the idle deadline. Send the OFF state through the
 * existing GLOBAL behavior so both physical LED strips are blanked by the
 * same timeout event instead of relying on two independent local timers. */
static void forward_idle_off_to_all_halves(void) {
	struct zmk_behavior_binding binding = {
		.behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(ws2812_async)),
		.param1 = 1,
		.param2 = 0,
	};

	struct zmk_behavior_binding_event event = {
		.position = 0,
		.timestamp = k_uptime_get(),
	};

	int rc = zmk_behavior_queue_add(&event, binding, true, 0);
	if (rc != 0) {
		LOG_WRN("WS2812 idle OFF sync queue full: %d", rc);
	}
}
#endif

void ws2812_note_activity(void) {
	/* A queued display-only request cannot undo system sleep. */
	if (corne_activity_sleep_transition() || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP) {
		return;
	}
	atomic_set(&activity_active, 1);
    atomic_set(&display_activity_ms, (atomic_val_t)k_uptime_get_32());

	/* Always wake the local half immediately. On split central, the key/activity
	 * listeners below mirror this wake to the peripheral when required. */
	ws2812_set_idle_display_local(false);
	ws2812_idle_timer_reset();
}

static void idle_work_handler(struct k_work *work) {
	ARG_UNUSED(work);

	if (display_is_idle()) {
        return;
    }
	int64_t timeout_ms = (int64_t)idle_timeout_minutes * 60LL * 1000LL;
    int64_t elapsed_ms = display_elapsed_ms();

	if (!idle_timer_enabled) {
		return;
	}

	if (elapsed_ms < timeout_ms) {
		k_work_reschedule(&idle_work, K_MSEC(timeout_ms - elapsed_ms));
		return;
	}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
	/* Central OFF is still the normal synchronized path. If it is lost,
	 * allow one heartbeat interval of grace, then blank locally. */
	const int64_t fallback_ms = timeout_ms + 10000LL;
	if (elapsed_ms < fallback_ms) {
		k_work_reschedule(&idle_work, K_MSEC(fallback_ms - elapsed_ms));
		return;
	}
#endif

	LOG_INF("WS2812 idle timeout fired after %u min", idle_timeout_minutes);
    int rc = ws2812_set_idle_display_local(true);
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if (rc == 0 && display_is_idle()) {
        forward_idle_off_to_all_halves();
    }
#else
    ARG_UNUSED(rc);
#endif
}

void ws2812_idle_timer_init(void) {
	/* idle_work is statically initialized with K_WORK_DELAYABLE_DEFINE.
	 * This avoids a boot-time race where activity listeners could try to
	 * reschedule the work before the delayed init thread initialized it. */
}

void ws2812_idle_timer_reset(void) {
	if (!idle_timer_enabled) {
		return;
	}

	k_work_reschedule(&idle_work, K_MINUTES(idle_timeout_minutes));
	LOG_DBG("WS2812 local idle timer reset: %u min", idle_timeout_minutes);
}

void ws2812_idle_timer_toggle(void) {
	idle_timer_enabled = !idle_timer_enabled;

	if (idle_timer_enabled) {
		ws2812_idle_timer_reset();
	} else {
		k_work_cancel_delayable(&idle_work);
		ws2812_set_idle_display_local(false);
	}

	LOG_INF("WS2812 local idle timer %s (%u min)", idle_timer_enabled ? "ON" : "OFF",
		idle_timeout_minutes);
}

void ws2812_idle_timeout_change(int8_t direction) {
	if (direction > 0) {
		if (idle_timeout_minutes < 60U) {
			idle_timeout_minutes++;
		}
	} else if (direction < 0 && idle_timeout_minutes > 1U) {
		idle_timeout_minutes--;
	}

	/* &rgb_timer is GLOBAL, so both halves update the same timeout value. */
	idle_timer_enabled = true;
	ws2812_idle_timer_reset();

	LOG_INF("WS2812 local idle timeout: %u min (timer ON)", idle_timeout_minutes);
}

bool ws2812_idle_timer_enabled(void) {
	return idle_timer_enabled;
}

void ws2812_set_indication_enabled(bool enabled) {
	widget_enabled = enabled;
    if (!enabled) {
        atomic_inc(&display_epoch);
        k_msgq_purge(&indicator_msgq);
        ws2812_abort_animation();
    }
	ws2812_note_activity();
	refresh_battery_reminder();

	if (initialized && device_is_ready(led_strip) && static_lighting_needed()) {
		/* Caps/persistent status remains authoritative even if temporary
		 * widget flashes are disabled. With no static owner, toggling the
		 * widget must not write black over normal ZMK underglow. It only
		 * enables/disables temporary indicators. */
		ws2812_request_static_sync(false);
	}

	LOG_INF("WS2812 temporary indications %s", enabled ? "enabled" : "disabled");
}

void ws2812_toggle_indication_enabled(void) {
	ws2812_set_indication_enabled(!widget_enabled);
}

static bool indicator_request_current(const struct indicator_request *request) {
    if (request->display_epoch != atomic_get(&display_epoch) ||
        (uint32_t)(k_uptime_get_32() - request->queued_ms) > CORNE_INDICATOR_MAX_AGE_MS ||
        !indication_allowed(request->kind == INDICATOR_KIND_BATTERY_CRITICAL)) {
        return false;
    }
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    if (request->kind == INDICATOR_KIND_BATTERY_CRITICAL) {
        return critical_warning_allowed();
    }
#endif
    return true;
}

static void execute_indicator_request(const struct indicator_request *request) {
	/* Battery critical warning is local to each half. If this half is powered
	 * through USB, suppress only this half's warning. Other indicators remain
	 * unchanged. V15 checks again after rail startup and throughout the
	 * running warning, including the hold and inter-flash waits. */
	if (request->kind == INDICATOR_KIND_BATTERY_CRITICAL &&
	    ws2812_usb_vbus_present()) {
		return;
	}

	k_mutex_lock(&ws2812_lighting_mutex, K_FOREVER);

	/* Start from a clean abort state, then apply any static-state change that
	 * arrived while this request was waiting for the strip. */
	atomic_set(&animation_abort, 0);
	k_sem_reset(&animation_abort_sem);
	if (atomic_cas(&static_sync_pending, 1, 0)) {
		sync_static_lighting_locked();
	}

	/* Recheck after waiting: a request queued before idle must not relight
	 * the rail after the idle transition. */
	if (!indicator_request_current(request) || !acquire_widget_strip_locked()) {
		ws2812_lighting_unlock();
		return;
	}

    critical_animation_running = request->kind == INDICATOR_KIND_BATTERY_CRITICAL;
    /* GPIO rail startup can wait 50 ms; recheck after acquiring the strip.
     * Freshness limits admission only, not the duration of a valid animation. */
    bool aborted = !indicator_request_current(request) || animation_should_abort();

	for (uint8_t i = 0; i < request->repeat_count && !aborted; i++) {
		if (fade_from_black_to_color(request->color, request->fade_in_ms)) {
			aborted = true;
			break;
		}

		if (request->hold_ms > 0) {
			if (animation_should_abort() || set_all_pixels(request->color) < 0 || animation_sleep(request->hold_ms)) {
				aborted = true;
				break;
			}
		}

		if (fade_from_color_to_black(request->color, request->fade_out_ms)) {
			aborted = true;
			break;
		}
		if (set_all_pixels((struct led_rgb){0, 0, 0}) < 0) {
            aborted = true;
            break;
        }

		if (i + 1 < request->repeat_count && request->gap_ms > 0) {
			if (animation_sleep(request->gap_ms)) {
				aborted = true;
				break;
			}
		}
	}

    critical_animation_running = false;
	if (aborted) {
		set_all_pixels((struct led_rgb){0, 0, 0});
	}

	/* Use the CURRENT static and normal RGB state, not a stale snapshot. */
	sync_static_lighting_locked();

	ws2812_lighting_unlock();
}

static void enqueue_indicator(struct indicator_request request, bool periodic) {
    /* Only explicit manual requests may refresh display activity. An
     * automatic layer notification or battery event is not a key press. */
    if (!periodic && (request.kind == INDICATOR_KIND_MANUAL_LAYER ||
                     request.kind == INDICATOR_KIND_BATTERY_MANUAL ||
                     request.kind == INDICATOR_KIND_CONNECTIVITY) &&
        zmk_activity_get_state() == ZMK_ACTIVITY_ACTIVE) {
        ws2812_note_activity();
    }
    request.queued_ms = k_uptime_get_32();
    request.display_epoch = atomic_get(&display_epoch);

	if (!indication_allowed(periodic)) {
		return;
	}

	int rc = k_msgq_put(&indicator_msgq, &request, K_NO_WAIT);
	if (rc != 0) {
		LOG_WRN("WS2812 indicator queue full, dropping request kind %d", request.kind);
	}
}

/* -------------------------------------------------------------------------
Layer/manual indications
------------------------------------------------------------------------- */
static struct indicator_request make_layer_request(bool enabled) {
	return (struct indicator_request){
		.kind = enabled ? INDICATOR_KIND_LAYER_ON : INDICATOR_KIND_LAYER_OFF,
		.color = hex_to_rgb(enabled ? CONFIG_WS2812_WIDGET_LAYER_COLOR_ON
					    : CONFIG_WS2812_WIDGET_LAYER_COLOR_OFF),
		.fade_in_ms = CONFIG_WS2812_WIDGET_LAYER_FADE_IN_MS,
		.hold_ms = CONFIG_WS2812_WIDGET_LAYER_HOLD_MS,
		.fade_out_ms = CONFIG_WS2812_WIDGET_LAYER_FADE_OUT_MS,
		.gap_ms = CONFIG_WS2812_WIDGET_LAYER_BLINK_PAUSE_MS,
		.repeat_count = CONFIG_WS2812_WIDGET_LAYER_REPEAT_COUNT,
	};
}

static struct indicator_request make_manual_layer_request(void) {
	return (struct indicator_request){
		.kind = INDICATOR_KIND_MANUAL_LAYER,
		.color = hex_to_rgb(CONFIG_WS2812_WIDGET_LAYER_COLOR_MANUAL),
		.fade_in_ms = CONFIG_WS2812_WIDGET_LAYER_FADE_IN_MS,
		.hold_ms = CONFIG_WS2812_WIDGET_LAYER_HOLD_MS,
		.fade_out_ms = CONFIG_WS2812_WIDGET_LAYER_FADE_OUT_MS,
		.gap_ms = CONFIG_WS2812_WIDGET_LAYER_BLINK_PAUSE_MS,
		.repeat_count = CONFIG_WS2812_WIDGET_LAYER_REPEAT_COUNT,
	};
}

static __maybe_unused struct indicator_request make_manual_layer_request_with_color(uint32_t color_hex) {
	struct indicator_request request = make_manual_layer_request();
	request.color = hex_to_rgb(color_hex);
	return request;
}

#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE) && WS2812_HAS_LAYER_EVENTS
static struct k_work_delayable layer_indicator_work;
static bool pending_layer_state;
static bool pending_layer_valid;
static uint8_t pending_layer;
static uint32_t pending_layer_event_ms;
static uint32_t silent_return_layer_mask;
static uint32_t manual_layer_suppress_until_ms;
#endif

static void indicate_manual_layer_with_color(uint32_t color_hex) {
#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE)
	last_layer_indication_ms = k_uptime_get();

#if WS2812_HAS_LAYER_EVENTS
	/*
	 * This is the manual confirmation used by reset_l0_green_flash and
	 * reset_kp_mode_green_flash.
	 *
	 * Cancel a pending automatic layer ON/OFF indication and suppress any
	 * near-simultaneous delayed one. This makes the four-key reset to layer 0
	 * or layer 1 show only the manual flash.
	 */
	manual_layer_suppress_until_ms = k_uptime_get_32() + RESET_MANUAL_SUPPRESS_MS;
	pending_layer_valid = false;
	k_work_cancel_delayable(&layer_indicator_work);
#endif

	enqueue_indicator(make_manual_layer_request_with_color(color_hex), false);
#endif
}

void ws2812_indicate_layer(void) {
	indicate_manual_layer_with_color(CONFIG_WS2812_WIDGET_LAYER_COLOR_MANUAL);
}

void ws2812_indicate_layer_orange(void) {
	indicate_manual_layer_with_color(WS2812_WIDGET_LAYER_COLOR_MANUAL_ORANGE);
}

void ws2812_apply_layer_sync(bool enabled) {
#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE)
	last_layer_indication_ms = k_uptime_get();
	enqueue_indicator(make_layer_request(enabled), false);
#else
	ARG_UNUSED(enabled);
#endif
}

#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE) && WS2812_HAS_LAYER_EVENTS
