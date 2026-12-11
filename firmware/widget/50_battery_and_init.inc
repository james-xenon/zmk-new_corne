static int battery_band_for_percent(int pct, int previous) {
	int target;
	if (pct <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL) {
		target = 0;
	} else if (pct <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_LOW) {
		target = 1;
	} else if (pct < CONFIG_WS2812_WIDGET_BATTERY_LEVEL_HIGH) {
		target = 2;
	} else if (pct < CONFIG_WS2812_WIDGET_BATTERY_LEVEL_FULL) {
		target = 3;
	} else {
		target = 4;
	}
	if (previous < 0 || previous >= target) {
		return target;
	}
	const int enter[] = {
		0,
		CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL + 1,
		CONFIG_WS2812_WIDGET_BATTERY_LEVEL_LOW + 1,
		CONFIG_WS2812_WIDGET_BATTERY_LEVEL_HIGH,
		CONFIG_WS2812_WIDGET_BATTERY_LEVEL_FULL,
	};
	while (previous < target) {
		int threshold = enter[previous + 1] + 2;
		if (pct < MIN(threshold, 100)) {
			break;
		}
		++previous;
	}
	return previous;
}

static struct led_rgb get_battery_status_color(int battery_level) {
	const uint32_t colors[] = {
		CONFIG_WS2812_WIDGET_BATTERY_COLOR_CRITICAL,
		CONFIG_WS2812_WIDGET_BATTERY_COLOR_LOW,
		CONFIG_WS2812_WIDGET_BATTERY_COLOR_MEDIUM,
		CONFIG_WS2812_WIDGET_BATTERY_COLOR_HIGH,
		CONFIG_WS2812_WIDGET_BATTERY_COLOR_FULL,
	};
	int band = battery_band_for_percent(battery_level, atomic_get(&battery_color_band));
	return hex_to_rgb(colors[band]);
}

static struct indicator_request make_battery_request(struct led_rgb color,
						     uint8_t repeat_count,
						     enum indicator_kind kind) {
	return (struct indicator_request){
		.kind = kind,
		.color = color,
		.fade_in_ms = CONFIG_WS2812_WIDGET_BATTERY_FADE_IN_MS,
		.hold_ms = CONFIG_WS2812_WIDGET_BATTERY_HOLD_MS,
		.fade_out_ms = CONFIG_WS2812_WIDGET_BATTERY_FADE_OUT_MS,
		.gap_ms = CONFIG_WS2812_WIDGET_BATTERY_BLINK_PAUSE_MS,
		.repeat_count = repeat_count,
	};
}

void ws2812_indicate_battery(void) {
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
	int battery_level = corne_battery_read_percent();
	int retry = 0;

	/* Preserve the existing boot-only bounded wait, but never wait at 0%. */
	while (battery_level < 0 && retry++ < 10) {
		k_sleep(K_MSEC(100));
		battery_level = corne_battery_read_percent();
	}
	if (battery_level < 0) {
		return;
	}

	enqueue_indicator(make_battery_request(
			      get_battery_status_color(battery_level),
			      CONFIG_WS2812_WIDGET_BATTERY_BLINK_REPEAT,
			      INDICATOR_KIND_BATTERY_MANUAL),
			  false);
#endif
}

static void battery_reminder_work_cb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(battery_reminder_work, battery_reminder_work_cb);

static bool battery_reminder_needed(void) {
#if IS_ENABLED(CONFIG_WS2812_WIDGET_BATTERY_REMINDER) && IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
	if (!indication_allowed(true) || ws2812_usb_vbus_present()) {
		return false;
	}
	int battery_level = corne_battery_read_percent();
	if (battery_level < 0) {
		return false;
	}
#if IS_ENABLED(CONFIG_WS2812_WIDGET_BATTERY_REMINDER_ONLY_CRITICAL)
	return battery_level <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL;
#else
	return true;
#endif
#else
	return false;
#endif
}

static void refresh_battery_reminder(void) {
	if (battery_reminder_needed()) {
		/* Do not push the existing deadline back on every event. */
		k_work_schedule(&battery_reminder_work,
		                K_MSEC(CONFIG_WS2812_WIDGET_BATTERY_REMINDER_INTERVAL_MS));
	} else {
		k_work_cancel_delayable(&battery_reminder_work);
	}
}

static void battery_reminder_work_cb(struct k_work *work) {
	ARG_UNUSED(work);

#if IS_ENABLED(CONFIG_WS2812_WIDGET_BATTERY_REMINDER) && IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
	if (!battery_reminder_needed()) {
		return;
	}
	int64_t now = k_uptime_get();
	if (last_layer_indication_ms <= 0 ||
	    now - last_layer_indication_ms >= CONFIG_WS2812_WIDGET_BATTERY_COOLDOWN_AFTER_LAYER_MS) {
		enqueue_indicator(make_battery_request(
		                      hex_to_rgb(CONFIG_WS2812_WIDGET_BATTERY_REMINDER_COLOR),
		                      CONFIG_WS2812_WIDGET_BATTERY_REMINDER_REPEAT_COUNT,
		                      INDICATOR_KIND_BATTERY_CRITICAL),
		                  true);
	}
	if (battery_reminder_needed()) {
		k_work_reschedule(&battery_reminder_work,
		                  K_MSEC(CONFIG_WS2812_WIDGET_BATTERY_REMINDER_INTERVAL_MS));
	}
#endif
}

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
static int battery_listener_cb(const zmk_event_t *eh) {
	const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);

	if (ev == NULL) {
		return 0;
	}
	/* Track the band even before widget initialization. Only this listener
	 * writes it; manual flashes only read the current state. */
	atomic_set(&battery_color_band,
		   battery_band_for_percent(ev->state_of_charge, atomic_get(&battery_color_band)));
	if (!initialized) {
		return 0;
	}

	if (ev->state_of_charge <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL &&
	    !ws2812_usb_vbus_present() && indication_allowed(true)) {
		enqueue_indicator(make_battery_request(
				      hex_to_rgb(CONFIG_WS2812_WIDGET_BATTERY_COLOR_CRITICAL),
				      CONFIG_WS2812_WIDGET_BATTERY_CRITICAL_REPEAT_COUNT,
				      INDICATOR_KIND_BATTERY_CRITICAL),
				  true);
	}
	refresh_battery_reminder();

	return 0;
}

ZMK_LISTENER(ws2812_battery_listener, battery_listener_cb);
ZMK_SUBSCRIPTION(ws2812_battery_listener, zmk_battery_state_changed);
#endif
#else
void ws2812_indicate_battery(void) {}
static void refresh_battery_reminder(void) {}
#endif

/* CORNE_V4_LOCAL_BATTERY_ONLY: command 5 is retired. The pinned module
 * still references this symbol, so retain a no-op for compatibility.
 * No remote battery cache, separator, or animation is scheduled here. */
void ws2812_indicate_battery_both(void) {}

/* -------------------------------------------------------------------------
Connectivity manual indication
------------------------------------------------------------------------- */
void ws2812_indicate_connectivity(void) {
#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_CONNECTIVITY)
	struct indicator_request request = {
		.kind = INDICATOR_KIND_CONNECTIVITY,
		.color = hex_to_rgb(CONFIG_WS2812_WIDGET_CONN_COLOR_CONNECTED),
		.fade_in_ms = CONFIG_WS2812_WIDGET_PRE_FADE_MS,
		.hold_ms = CONFIG_WS2812_WIDGET_CONN_BLINK_MS,
		.fade_out_ms = CONFIG_WS2812_WIDGET_POST_FADE_MS,
		.gap_ms = CONFIG_WS2812_WIDGET_INTERVAL_MS,
		.repeat_count = 1,
	};

	enqueue_indicator(request, false);
#endif
}

/* -------------------------------------------------------------------------
Activity/sleep + split wake synchronization
------------------------------------------------------------------------- */
/* Every physical key press wakes and resets the timer on the half that sees it.
Peripheral key events are also reported to the central, so right-side keys
refresh both halves naturally. Central-originated keys are mirrored to the
peripheral with the lightweight activity heartbeat below. */
static int key_activity_listener_cb(const zmk_event_t *eh) {
	const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);

#if WS2812_HAS_LAYER_EVENTS && WS2812_HALF_IS_LEFT
	/*
	 * Track both press and release of keys that can momentary activate layer 8.
	 * If layer 8 turns on while at least one such key is physically down,
	 * treat it as a momentary hold, not as a latch.
	 */
	if (ev != NULL && eng_numb_is_momentary_position(ev->position)) {
		if (ev->state) {
			if (eng_numb_momentary_key_count < 255U) {
				eng_numb_momentary_key_count++;
			}
		} else if (eng_numb_momentary_key_count > 0U) {
			eng_numb_momentary_key_count--;
		}
	}
#endif

	if (ev == NULL || !ev->state) {
		return ZMK_EV_EVENT_BUBBLE;
	}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
	bool was_off = display_is_idle();
#endif

	ws2812_note_activity();

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
	/* Peripheral-originated keys already wake/reset that half locally.
	 * Central-originated keys carry an activity heartbeat and right layer
	 * snapshot; peripheral-originated keys need only the state snapshot.
	 * The existing 10 s cap prevents additional continuous split traffic. */
	{
		int64_t now = k_uptime_get();
		if (was_off || last_activity_sync_ms == 0 ||
		    now - last_activity_sync_ms >= WS2812_ACTIVITY_SYNC_INTERVAL_MS) {
			last_activity_sync_ms = now;
            if (ev->source == ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL) {
                forward_activity_to_all_halves();
            } else {
                /* CORNE_FULL_SNAPSHOT_V11: a right key is already local
                 * activity. Reconcile both layers and RGB preference without
                 * extending the peripheral's idle time a second time. */
                (void)corne_queue_layer_snapshot();
            }
		}
	}
#endif

	return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(ws2812_key_activity_listener, key_activity_listener_cb);
ZMK_SUBSCRIPTION(ws2812_key_activity_listener, zmk_position_state_changed);

/* ZMK activity-state changes cover non-key activity (e.g. pointing input) and
normal sleep/wake transitions. Each half still owns its local idle timer. */
static int activity_listener_cb(const zmk_event_t *eh) {
	const struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);

	if (ev == NULL || ev->state != zmk_activity_get_state()) {
		return ZMK_EV_EVENT_BUBBLE;
	}

	if (ev->state == ZMK_ACTIVITY_ACTIVE) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
		bool was_off = display_is_idle();
#endif

		atomic_set(&activity_active, 1);
		ws2812_note_activity();

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
		int64_t now = k_uptime_get();
		if (was_off || last_activity_sync_ms == 0 ||
		    now - last_activity_sync_ms >= WS2812_ACTIVITY_SYNC_INTERVAL_MS) {
			last_activity_sync_ms = now;
			forward_activity_to_all_halves();
		}
#endif

		if (initialized && device_is_ready(led_strip) && static_lighting_needed()) {
			ws2812_request_static_sync(false);
		}
	} else if (ev->state == ZMK_ACTIVITY_SLEEP) {
		atomic_set(&activity_active, 0);
        atomic_inc(&display_epoch);
        k_msgq_purge(&indicator_msgq);
        ws2812_abort_animation();
		/* Even if the display was blanked earlier, reconcile the GPIO again
		 * before system PM. This is not an additional timer or sensor read. */
		atomic_set(&idle_reconcile_pending, 1);
        /* CORNE_WIDGET_SLEEP_V13: both halves confirm the same OFF path. */
        int rc = ws2812_set_idle_display_local(true);
        if (rc != 0) {
            return rc;
        }
        k_work_cancel_delayable(&idle_work);
	} else if (ev->state == ZMK_ACTIVITY_IDLE) {
		atomic_set(&activity_active, 0);
	}
	refresh_battery_reminder();

	return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(ws2812_activity_listener, activity_listener_cb);
ZMK_SUBSCRIPTION(ws2812_activity_listener, zmk_activity_state_changed);

/* -------------------------------------------------------------------------
Worker threads/init
------------------------------------------------------------------------- */
static void indicator_process_thread(void *d0, void *d1, void *d2) {
	ARG_UNUSED(d0);
	ARG_UNUSED(d1);
	ARG_UNUSED(d2);

#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE) && WS2812_HAS_LAYER_EVENTS
	k_work_init_delayable(&layer_indicator_work, layer_indicator_work_cb);
#endif

	while (true) {
		struct indicator_request request;
		k_msgq_get(&indicator_msgq, &request, K_FOREVER);
		execute_indicator_request(&request);

		if (CONFIG_WS2812_WIDGET_INTERVAL_MS > 0) {
			k_sleep(K_MSEC(CONFIG_WS2812_WIDGET_INTERVAL_MS));
		}
	}
}

K_THREAD_DEFINE(ws2812_indicator_process_tid, 1536, indicator_process_thread,
		NULL, NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0, 100);

static void indicator_init_thread(void *d0, void *d1, void *d2) {
	ARG_UNUSED(d0);
	ARG_UNUSED(d1);
	ARG_UNUSED(d2);

	if (!device_is_ready(led_strip)) {
		LOG_ERR("WS2812 LED strip device is not ready");
		return;
	}

	/* Configure half-local persistent layer ownership before initialized=true,
	 * so an early GLOBAL lsync update has a valid target slot.
	 *
	 * Left half:
	 *   layer 3 = Russian NUMB, cyan
	 *   layer 7 = English SYMB, cyan
	 *   layer 8 = English NUMB, cyan only when latched
	 *
	 * Right half:
	 *   layer 2 = Russian SYMB, cyan
	 *   layer 7 = English SYMB, cyan
	 */
#if WS2812_HALF_IS_LEFT
	ws2812_set_persistent_layer_color(PERSISTENT_LAYER_LEFT,
					  PERSISTENT_LAYER_COLOR,
					  0, WS2812_NUM_PIXELS);
	ws2812_set_persistent_layer_color(PERSISTENT_LAYER_LEFT_ENG,
					  PERSISTENT_LAYER_COLOR,
					  0, WS2812_NUM_PIXELS);

#if WS2812_HAS_LAYER_EVENTS
	update_eng_numb_cyan();
#endif
#endif

#if WS2812_HALF_IS_RIGHT
	ws2812_set_persistent_layer_color(PERSISTENT_LAYER_RIGHT,
					  PERSISTENT_LAYER_COLOR,
					  0, WS2812_NUM_PIXELS);
	ws2812_set_persistent_layer_color(PERSISTENT_LAYER_RIGHT_ENG,
					  PERSISTENT_LAYER_COLOR,
					  0, WS2812_NUM_PIXELS);
#endif

#if WS2812_HALF_IS_LEFT && IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
	/* Read current host state as well as listening for future changes. This
	 * covers cases where the host report arrived before our init thread. */
	caps_lock_active =
		(zmk_hid_indicators_get_current_profile() & HID_LED_CAPS_LOCK_BIT) != 0;
#endif

	initialized = true;

	ws2812_idle_timer_init();
	ws2812_idle_timer_reset();
	ws2812_note_activity();

	k_mutex_lock(&ws2812_lighting_mutex, K_FOREVER);

	/* ZMK loads settings before this delayed, low-priority init thread.
	 * Reconcile the real rail against the loaded RGB and static state. */
	if (static_lighting_needed()) {
		(void)acquire_widget_strip_locked();
	}
	int rc = zmk_rgb_underglow_widget_set_idle(false);
	atomic_set(&idle_reconcile_pending, rc != 0);
	if (rc == 0) {
		sync_static_lighting_locked();
	} else {
		(void)release_widget_strip_locked();
		LOG_WRN("WS2812 startup power reconcile failed: %d", rc);
	}

	ws2812_lighting_unlock();

	LOG_INF("WS2812 indicator initialized with %d pixels (half: %s, Caps host-state: %s)",
		WS2812_NUM_PIXELS,
		WS2812_HALF_IS_LEFT ? "left/central" : "right/peripheral",
#if WS2812_HALF_IS_LEFT && IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
		caps_lock_active ? "ON" : "OFF"
#else
		"n/a"
#endif
	);

#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_BATTERY)
#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_BATTERY_ON_START)
	ws2812_indicate_battery();
#endif

#if IS_ENABLED(CONFIG_WS2812_WIDGET_BATTERY_REMINDER)
	refresh_battery_reminder();
#endif
#endif
}

K_THREAD_DEFINE(ws2812_indicator_init_tid, 1024, indicator_init_thread,
		NULL, NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0, 200);
