static bool layer_is_automatic_toggle_layer(uint8_t layer) {
	if (layer >= 32) {
		return false;
	}

	return (WS2812_AUTOMATIC_TOGGLE_LAYER_MASK & BIT(layer)) != 0;
}

static bool layer_is_silent_transition_pair(uint8_t parent_layer, uint8_t target_layer) {
	if (parent_layer == SPEEDTYPE_LAYER) {
		return target_layer == SYMB_ENG_NOLIGHT_LAYER ||
		       target_layer == NUMB_ENG_NOLIGHT_LAYER;
	}

	if (parent_layer == GAMING1_LAYER) {
		return target_layer == NUMB_NOLIGHT_LAYER;
	}

	return false;
}

static bool layer_should_trigger(uint8_t layer) {
	if (layer == zmk_keymap_layer_default()) {
		return false;
	}

	/*
	 * Use the explicit local whitelist instead of Kconfig trigger masks.
	 *
	 * This is required because the new keymap shifted layer numbers:
	 *   old layer 6  NAV2      -> new layer 13
	 *   old layer 7  GAMING1   -> new layer 16
	 *   old layer 11 SPEEDTYPE -> new layer 19
	 *   new layer 1  KP_MODE   -> Android mode
	 *
	 * Cyan persistent layers 2, 3, 7, 8 must not produce white/red flashes.
	 */
	return layer_is_automatic_toggle_layer(layer);
}

static bool suppress_window_active(void) {
	uint32_t now = k_uptime_get_32();
	return (int32_t)(manual_layer_suppress_until_ms - now) > 0;
}

static void layer_indicator_work_cb(struct k_work *work) {
	ARG_UNUSED(work);

	if (!pending_layer_valid) {
		return;
	}

	bool state = pending_layer_state;
	pending_layer_valid = false;

	/*
	 * Manual reset confirmation wins over automatic layer ON/OFF flashes.
	 *
	 * Old widget suppressed only OFF. New keymap can reset directly to layer 1,
	 * which is an automatic toggle layer, so ON must also be suppressed inside
	 * the manual reset window.
	 */
	if (suppress_window_active()) {
		return;
	}

	struct zmk_behavior_binding binding = {
		.behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(ws2812_lsync)),
		.param1 = state ? 1 : 0,
		.param2 = 0,
	};

	struct zmk_behavior_binding_event event = {
		.position = 0,
		.timestamp = k_uptime_get(),
	};

	/* Use the old ZMK behavior queue path. It is the mechanism that behaved
	 * predictably in the old widget. ws2812_lsync does its work on press and
	 * ignores release, but keeping press+release matches the old split sync. */
	zmk_behavior_queue_add(&event, binding, true, 0);
	zmk_behavior_queue_add(&event, binding, false, 10);
}

static int layer_listener_cb(const zmk_event_t *eh) {
	const struct zmk_layer_state_changed *ev = as_zmk_layer_state_changed(eh);

	if (!initialized || ev == NULL) {
		return 0;
	}

	/*
	 * The service hold macros turn an automatic parent layer OFF and then
	 * immediately activate their lower target layer. Catch the target-layer
	 * ON event before the delayed red OFF indication fires.
	 *
	 * Remember the parent until key release, then suppress its matching white
	 * ON indication too. The short pairing window prevents an unrelated layer
	 * activation from being treated as part of the service transition.
	 */
	if (ev->state && pending_layer_valid && !pending_layer_state &&
	    layer_is_automatic_toggle_layer(pending_layer) &&
	    layer_is_silent_transition_pair(pending_layer, ev->layer) &&
	    (uint32_t)(k_uptime_get_32() - pending_layer_event_ms) <=
		WS2812_SILENT_TRANSITION_PAIR_WINDOW_MS) {
		silent_return_layer_mask |= BIT(pending_layer);
		pending_layer_valid = false;
		k_work_cancel_delayable(&layer_indicator_work);
		return 0;
	}

	if (!layer_should_trigger(ev->layer)) {
		return 0;
	}

	/* Returning from a recognized temporary transition restores internal
	 * keymap state; it is not a real user-visible layer toggle. */
	if (ev->state && ev->layer < 32 &&
	    (silent_return_layer_mask & BIT(ev->layer)) != 0U) {
		silent_return_layer_mask &= ~BIT(ev->layer);
		pending_layer_valid = false;
		k_work_cancel_delayable(&layer_indicator_work);
		return 0;
	}

	pending_layer = ev->layer;
	pending_layer_state = ev->state;
	pending_layer_valid = true;
	pending_layer_event_ms = k_uptime_get_32();

	uint32_t delay_ms = CONFIG_WS2812_WIDGET_LAYER_DEBOUNCE_MS;

	if (!ev->state) {
		delay_ms = MAX(delay_ms, AUTO_LAYER_OFF_MIN_DELAY_MS);
	} else {
		delay_ms = MAX(delay_ms, AUTO_LAYER_ON_MIN_DELAY_MS);
	}

	k_work_reschedule(&layer_indicator_work, K_MSEC(delay_ms));
	return 0;
}

ZMK_LISTENER(ws2812_layer_listener, layer_listener_cb);
ZMK_SUBSCRIPTION(ws2812_layer_listener, zmk_layer_state_changed);
#endif

/* -------------------------------------------------------------------------
Persistent layers: central listens locally and forwards state globally
------------------------------------------------------------------------- */
#if WS2812_HAS_LAYER_EVENTS
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#if !DT_NODE_EXISTS(DT_NODELABEL(ws2812_lsync))
#error "ws2812_lsync behavior node not found: add #include <behaviors/ws2812_layer_sync.dtsi> to the keymap"
#endif

static bool layer_needs_peripheral_sync(uint8_t layer) {
	for (size_t i = 0; i < ARRAY_SIZE(persistent_sync_layers); i++) {
		if (persistent_sync_layers[i] == layer) {
			return true;
		}
	}
	return false;
}

static void forward_persistent_layer(uint8_t layer, bool state) {
    ARG_UNUSED(layer);
    ARG_UNUSED(state);
    int rc = corne_queue_layer_snapshot();
    if (rc != 0) {
        LOG_WRN("Corne layer snapshot queue failed: %d", rc);
    }
    corne_right_layers_resync();
}
#endif

static int persistent_layer_listener_cb(const zmk_event_t *eh) {
	const struct zmk_layer_state_changed *ev = as_zmk_layer_state_changed(eh);

	if (ev == NULL) {
		return 0;
	}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
	if (layer_needs_peripheral_sync(ev->layer)) {
		forward_persistent_layer(ev->layer, ev->state);
	}
#endif

#if WS2812_HALF_IS_LEFT
	/*
	 * Layer 8 on the left half is cyan only when latched.
	 *
	 * If layer 8 became active while one of the momentary keys was held,
	 * mark it as momentary and keep the left half dark.
	 */
	if (ev->layer == PERSISTENT_LAYER_LEFT_ENG) {
		eng_numb_layer_on = ev->state;

		if (ev->state) {
			eng_numb_momentary = (eng_numb_momentary_key_count > 0U);
		} else {
			eng_numb_momentary = false;
		}

		update_eng_numb_cyan();
		return 0;
	}
#endif

	/* Local side update. If this layer belongs only to the opposite half,
	 * ws2812_set_persistent_layer_active() simply finds no local slot. */
	ws2812_set_persistent_layer_active(ev->layer, ev->state);
	return 0;
}

ZMK_LISTENER(ws2812_persistent_layer_listener, persistent_layer_listener_cb);
ZMK_SUBSCRIPTION(ws2812_persistent_layer_listener, zmk_layer_state_changed);
#endif

/* -------------------------------------------------------------------------
Battery
------------------------------------------------------------------------- */
#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_BATTERY)
/* CORNE_BATTERY_COLOR_HYSTERESIS_V5
 * Apply all existing boundaries when falling. Require +2 percentage points
 * beyond a boundary before returning to the higher color. Critical red is
 * never delayed on the way down; automatic warnings still use the original
 * percentage threshold. */
static atomic_t battery_color_band = ATOMIC_INIT(-1);
