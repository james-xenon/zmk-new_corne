static bool acquire_widget_strip_locked(void) {
	if (widget_owns_strip) {
		return true;
	}
	int rc = zmk_rgb_underglow_overlay_suspend();
	if (rc != 0) {
		LOG_WRN("WS2812 acquire failed: %d", rc);
		return false;
	}
	widget_owns_strip = true;
	return true;
}

static int release_widget_strip_locked(void) {
	if (!widget_owns_strip) {
		return 0;
	}
	/* overlay_resume releases logical ownership even if rail switching fails. */
	widget_owns_strip = false;
	int rc = zmk_rgb_underglow_overlay_resume();
	if (rc != 0) {
		/* The shared manager has bounded OFF retries. Mark the widget for
         * reconciliation on the next real input, not a periodic wake. */
		atomic_set(&idle_reconcile_pending, 1);
		LOG_WRN("WS2812 release failed: %d", rc);
	}
	return rc;
}

/* -------------------------------------------------------------------------
Persistent/static state
------------------------------------------------------------------------- */
static bool persistent_slot_active(const struct persistent_layer_config *slot) {
    return slot->configured && slot->layer < 32U &&
           (atomic_get(&pending_persistent_layers) & BIT(slot->layer)) != 0;
}

static bool any_persistent_layer_active(void) {
	for (int i = 0; i < MAX_PERSISTENT_LAYERS; i++) {
		if (persistent_slot_active(&persistent_layers[i])) {
			return true;
		}
	}
	return false;
}

static bool static_lighting_needed(void) {
	if (persistent_layer_cyan_enabled && any_persistent_layer_active()) {
		return true;
	}

#if WS2812_HALF_IS_LEFT
	if (caps_lock_active) {
		return true;
	}
#endif

	return false;
}

static int redraw_static_lighting_locked(void) {
	buffer_fill((struct led_rgb){0, 0, 0});

	/* Persistent cyan layer color is independently switchable. */
	if (persistent_layer_cyan_enabled) {
		for (int i = 0; i < MAX_PERSISTENT_LAYERS; i++) {
			if (persistent_slot_active(&persistent_layers[i])) {
				buffer_range(persistent_layers[i].color,
					     persistent_layers[i].start_pixel,
					     persistent_layers[i].num_pixels);
			}
		}
	}

	/* Caps has higher static priority than persistent color on R/T. */
#if WS2812_HALF_IS_LEFT
	if (caps_lock_active) {
		buffer_range(hex_to_rgb(CAPS_INDICATOR_COLOR),
			     CAPS_INDICATOR_START, CAPS_INDICATOR_COUNT);
	}
#endif

	return flush_pixels();
}

static int sync_static_lighting_locked(void) {
    if (corne_activity_sleep_transition()) {
        return 0;
    }
	if (!initialized || !device_is_ready(led_strip) || display_is_idle()) {
		return 0;
	}

	if (static_lighting_needed()) {
        /* Host HID / layer snapshots may update state in IDLE, but must
         * not start a fresh LED lease until real activity resumes. */
        if (!widget_owns_strip && (!atomic_get(&activity_active) ||
            zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE)) {
            return 0;
        }
		if (!acquire_widget_strip_locked()) {
			atomic_set(&idle_reconcile_pending, 1);
			return -EIO;
		}
        int rc = redraw_static_lighting_locked();
        if (rc < 0) {
            (void)release_widget_strip_locked();
            atomic_set(&idle_reconcile_pending, 1);
            return rc;
        }
        return 0;
	}
	return release_widget_strip_locked();
}

void ws2812_set_persistent_layer_color(uint8_t layer, uint32_t color_hex,
				       uint8_t start_pixel, uint8_t num_pixels) {
	int slot = -1;

	for (int i = 0; i < MAX_PERSISTENT_LAYERS; i++) {
		if (persistent_layers[i].configured && persistent_layers[i].layer == layer) {
			slot = i;
			break;
		}
		if (!persistent_layers[i].configured && slot < 0) {
			slot = i;
		}
	}

	if (slot < 0) {
		LOG_WRN("No free persistent layer slots");
		return;
	}

	if (start_pixel >= WS2812_NUM_PIXELS) {
		LOG_ERR("Persistent layer %d: start_pixel %d is outside this half (0..%d)",
			layer, start_pixel, WS2812_NUM_PIXELS - 1);
		return;
	}

	persistent_layers[slot].layer = layer;
	persistent_layers[slot].color = hex_to_rgb(color_hex);
	persistent_layers[slot].start_pixel = start_pixel;
	persistent_layers[slot].num_pixels = num_pixels;
	persistent_layers[slot].configured = true;

	LOG_INF("Persistent layer %d configured: color=0x%06X pixels=%d-%d",
		layer, color_hex, start_pixel,
		MIN((uint16_t)start_pixel + num_pixels, WS2812_NUM_PIXELS) - 1);
}

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
static atomic_t corne_right_last_layer_sequence;
static atomic_t corne_right_last_rgb_sequence;
/* CORNE_RGB_SNAPSHOT_V10: don't consume an RGB sequence before success. */
bool corne_right_rgb_snapshot_is_new(uint32_t value);
bool corne_right_rgb_snapshot_is_new(uint32_t value) {
    atomic_val_t old = atomic_get(&corne_right_last_rgb_sequence);
    uint32_t sequence = (value >> 10) & CORNE_SNAPSHOT_SEQUENCE_MASK;
    uint32_t delta = (sequence - ((uint32_t)old & CORNE_SNAPSHOT_SEQUENCE_MASK)) &
                     CORNE_SNAPSHOT_SEQUENCE_MASK;
    return old == 0 || (delta != 0 && delta < 0x2000U);
}
/* Discard delayed snapshots that arrive after a newer one. RGB-only and
 * layer-only freshness are tracked independently. A reconnect resets both. */
bool corne_right_accept_snapshot(uint32_t value, bool rgb);
bool corne_right_accept_snapshot(uint32_t value, bool rgb) {
    atomic_t *last = rgb ? &corne_right_last_rgb_sequence : &corne_right_last_layer_sequence;
    uint32_t sequence = (value >> 10) & CORNE_SNAPSHOT_SEQUENCE_MASK;
    for (;;) {
        atomic_val_t old = atomic_get(last);
        if (old != 0) {
            uint32_t delta = (sequence - ((uint32_t)old & CORNE_SNAPSHOT_SEQUENCE_MASK)) &
                             CORNE_SNAPSHOT_SEQUENCE_MASK;
            if (delta == 0 || delta >= 0x2000U) {
                return false;
            }
        }
        if (atomic_cas(last, old, (atomic_val_t)(sequence | BIT(14)))) {
            return true;
        }
    }
}

static void corne_right_static_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    ws2812_request_static_sync(true);
}
K_WORK_DEFINE(corne_right_static_work, corne_right_static_work_handler);

void corne_right_apply_layer_snapshot(uint32_t mask);
void corne_right_apply_layer_snapshot(uint32_t mask) {
    mask &= CORNE_RIGHT_LAYER_MASK;
    if ((uint32_t)atomic_set(&pending_persistent_layers, mask) != mask) {
        /* Do not wait for SPI or a flash in the Bluetooth receive thread. */
        k_work_submit(&corne_right_static_work);
    }
}

static int corne_right_connection_listener(const zmk_event_t *eh) {
    const struct zmk_split_peripheral_status_changed *ev =
        as_zmk_split_peripheral_status_changed(eh);
    if (ev && !ev->connected) {
        /* Central owns the layer state. An orphaned cyan layer is not valid. */
        atomic_set(&corne_right_last_layer_sequence, 0);
        atomic_set(&corne_right_last_rgb_sequence, 0);
        corne_right_apply_layer_snapshot(0);
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(corne_right_connection, corne_right_connection_listener);
ZMK_SUBSCRIPTION(corne_right_connection, zmk_split_peripheral_status_changed);
#endif

void ws2812_set_persistent_layer_active(uint8_t layer, bool active) {
    if (layer >= 32U) {
        return;
    }
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    if (!(CORNE_RIGHT_LAYER_MASK & BIT(layer))) {
        return;
    }
#endif
    atomic_val_t old = active ? atomic_or(&pending_persistent_layers, BIT(layer)) :
                                atomic_and(&pending_persistent_layers, ~BIT(layer));
    if (((old & BIT(layer)) != 0) == active) {
        return;
    }
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    /* Bluetooth receive path must not wait for SPI. */
    k_work_submit(&corne_right_static_work);
#else
    if (initialized) {
        for (int i = 0; i < MAX_PERSISTENT_LAYERS; i++) {
            if (persistent_layers[i].configured && persistent_layers[i].layer == layer) {
                ws2812_request_static_sync(true);
                break;
            }
        }
    }
#endif
}

void ws2812_toggle_persistent_layer_cyan(void) {
	persistent_layer_cyan_enabled = !persistent_layer_cyan_enabled;

	/* Re-render the persistent layer color without interrupting a transient
	 * flash. If the strip is busy, the new state is applied after that flash. */
	ws2812_request_static_sync(false);

	LOG_INF("Persistent cyan layer indication: %s",
		persistent_layer_cyan_enabled ? "enabled" : "disabled");
}

/* -------------------------------------------------------------------------
Caps Lock: REAL host state
------------------------------------------------------------------------- */
#if WS2812_HALF_IS_LEFT && IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
static int hid_caps_listener_cb(const zmk_event_t *eh) {
	const struct zmk_hid_indicators_changed *ev = as_zmk_hid_indicators_changed(eh);
	if (ev == NULL) {
		return 0;
	}

	bool new_caps_state = (ev->indicators & HID_LED_CAPS_LOCK_BIT) != 0;

	if (!initialized || !device_is_ready(led_strip)) {
		caps_lock_active = new_caps_state;
		return 0;
	}

	/* Record the state and request a re-sync without waiting for a running
	blink. If a blink is in progress it is aborted and Caps takes ownership
	of the strip as soon as the animation thread unwinds. */
	if (new_caps_state != caps_lock_active) {
		caps_lock_active = new_caps_state;
		ws2812_request_static_sync(true);
	}

	LOG_DBG("Host Caps Lock state: %s", new_caps_state ? "ON" : "OFF");
	return 0;
}

ZMK_LISTENER(ws2812_hid_caps_listener, hid_caps_listener_cb);
ZMK_SUBSCRIPTION(ws2812_hid_caps_listener, zmk_hid_indicators_changed);
#endif

/* -------------------------------------------------------------------------
Fade/transient helpers
------------------------------------------------------------------------- */
static struct led_rgb scale_rgb(struct led_rgb color, uint16_t numerator, uint16_t denominator) {
	if (denominator == 0) {
		return color;
	}

	return (struct led_rgb){
		.r = (uint8_t)(((uint16_t)color.r * numerator) / denominator),
		.g = (uint8_t)(((uint16_t)color.g * numerator) / denominator),
		.b = (uint8_t)(((uint16_t)color.b * numerator) / denominator),
	};
}

static uint16_t fade_step_count(uint16_t duration_ms) {
	if (duration_ms == 0) {
		return 0;
	}
	return MAX(1, duration_ms / CONFIG_WS2812_WIDGET_FADE_STEP_MS);
}

/* CORNE_CRITICAL_CANCEL_V15: only the indicator thread sets this flag,
 * while holding the widget mutex. It is never a new power request. */
static bool critical_animation_running;
static bool indication_allowed(bool periodic);
