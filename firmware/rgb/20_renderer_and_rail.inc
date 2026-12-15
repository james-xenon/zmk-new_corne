static void zmk_rgb_underglow_tick(struct k_work *work) {
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    /* A timer callback may already have queued this work when RGB was turned
     * off or the widget took ownership. Recheck here, not only in the timer. */
    if (!manager_started || !state.on || overlay_suspended || display_idle ||
        corne_activity_sleep_transition() || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP ||
        !renderer_running || ext_power_get(ext_power) <= 0 || !corne_strip_bus_active()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return;
    }
    switch (state.current_effect) {
    case UNDERGLOW_EFFECT_SOLID:
        zmk_rgb_underglow_effect_solid();
        break;
    case UNDERGLOW_EFFECT_BREATHE:
        zmk_rgb_underglow_effect_breathe();
        break;
    case UNDERGLOW_EFFECT_SPECTRUM:
        zmk_rgb_underglow_effect_spectrum();
        break;
    case UNDERGLOW_EFFECT_SWIRL:
        zmk_rgb_underglow_effect_swirl();
        break;
    case UNDERGLOW_EFFECT_COLUMN_RAINBOW:
        zmk_rgb_underglow_effect_column_rainbow();
        break;
    case UNDERGLOW_EFFECT_RAINBOW_WAVE:
        zmk_rgb_underglow_effect_rainbow_wave();
        break;
    case UNDERGLOW_EFFECT_SCANNER:
        zmk_rgb_underglow_effect_scanner();
        break;
    case UNDERGLOW_EFFECT_CENTER_OUT:
        zmk_rgb_underglow_effect_center_out();
        break;
    case UNDERGLOW_EFFECT_METEOR:
        zmk_rgb_underglow_effect_meteor();
        break;
    case UNDERGLOW_EFFECT_PULSE_WAVE:
        zmk_rgb_underglow_effect_pulse_wave();
        break;
    case UNDERGLOW_EFFECT_ALTERNATING:
        zmk_rgb_underglow_effect_alternating();
        break;
    case UNDERGLOW_EFFECT_MOVING_GRADIENT:
        zmk_rgb_underglow_effect_moving_gradient();
        break;
    case UNDERGLOW_EFFECT_AURORA:
        zmk_rgb_underglow_effect_aurora();
        break;
    case UNDERGLOW_EFFECT_SPARKLE:
        zmk_rgb_underglow_effect_sparkle();
        break;
    case UNDERGLOW_EFFECT_FIRE:
        zmk_rgb_underglow_effect_fire();
        break;
    case UNDERGLOW_EFFECT_MATRIX:
        zmk_rgb_underglow_effect_matrix();
        break;
    case UNDERGLOW_EFFECT_PASTEL_FLOW:
        zmk_rgb_underglow_effect_pastel_flow();
        break;
    case UNDERGLOW_EFFECT_OCEAN:
        zmk_rgb_underglow_effect_ocean();
        break;
    case UNDERGLOW_EFFECT_SUNSET:
        zmk_rgb_underglow_effect_sunset();
        break;
    case UNDERGLOW_EFFECT_LAVA:
        zmk_rgb_underglow_effect_lava();
        break;
    case UNDERGLOW_EFFECT_FOREST:
        zmk_rgb_underglow_effect_forest();
        break;
    case UNDERGLOW_EFFECT_PLASMA:
        zmk_rgb_underglow_effect_plasma();
        break;
    case UNDERGLOW_EFFECT_COMET:
        zmk_rgb_underglow_effect_comet();
        break;
    case UNDERGLOW_EFFECT_DUAL_COMET:
        zmk_rgb_underglow_effect_dual_comet();
        break;
    case UNDERGLOW_EFFECT_DUAL_SCANNER:
        zmk_rgb_underglow_effect_dual_scanner();
        break;
    case UNDERGLOW_EFFECT_EDGE_IN:
        zmk_rgb_underglow_effect_edge_in();
        break;
    case UNDERGLOW_EFFECT_CENTER_GLOW:
        zmk_rgb_underglow_effect_center_glow();
        break;
    case UNDERGLOW_EFFECT_RIPPLE:
        zmk_rgb_underglow_effect_ripple();
        break;
    case UNDERGLOW_EFFECT_TWINKLE:
        zmk_rgb_underglow_effect_twinkle();
        break;
    case UNDERGLOW_EFFECT_FIREFLIES:
        zmk_rgb_underglow_effect_fireflies();
        break;
    case UNDERGLOW_EFFECT_CANDLE:
        zmk_rgb_underglow_effect_candle();
        break;
    case UNDERGLOW_EFFECT_EMBERS:
        zmk_rgb_underglow_effect_embers();
        break;
    case UNDERGLOW_EFFECT_SOFT_RAIN:
        zmk_rgb_underglow_effect_soft_rain();
        break;
    case UNDERGLOW_EFFECT_GALAXY:
        zmk_rgb_underglow_effect_galaxy();
        break;
    case UNDERGLOW_EFFECT_SHIMMER:
        zmk_rgb_underglow_effect_shimmer();
        break;
    case UNDERGLOW_EFFECT_NORTHERN_LIGHTS:
        zmk_rgb_underglow_effect_northern_lights();
        break;
    case UNDERGLOW_EFFECT_COLUMN_PULSE:
        zmk_rgb_underglow_effect_column_pulse();
        break;
    default:
        zmk_rgb_underglow_effect_solid();
        break;
    }

    /* All effects write the seven representative colors. Copy the same
     * target to the other two addresses in each column before smoothing. */
    for (int i=EYELASH_LOGICAL_COLUMNS;i<STRIP_NUM_PIXELS;i++)
        pixels[i]=pixels[eyelash_logical_column(i)];
    int err = eyelash_flush_smoothed_frame();
    if (err < 0) {
        LOG_ERR("Failed to update the RGB strip (%d)", err);
    }
    /* Keep the original fade to black, then release the rail completely.
     * A black frame is sent by reconcile if needed, even after SPI error. */
    if (rgb_brightness_is_zero() && rgb_smoothed_is_black()) {
        err = rgb_reconcile_locked();
        if (err != 0) {
            LOG_WRN("RGB zero-brightness power reconciliation failed: %d", err);
        }
    }
    k_mutex_unlock(&rgb_rail_mutex);
}

K_WORK_DEFINE(underglow_tick_work, zmk_rgb_underglow_tick);

static void zmk_rgb_underglow_tick_handler(struct k_timer *timer) {
    /* The work handler rechecks ownership under the mutex. The timer itself
     * runs in interrupt context and must not acquire the mutex. */
    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &underglow_tick_work);
}

K_TIMER_DEFINE(underglow_tick, zmk_rgb_underglow_tick_handler, NULL);

/* Called with rgb_rail_mutex held. Keep the normal RGB renderer and the
 * widget mutually exclusive. Wait for rail stabilization only on OFF -> ON. */
/* CORNE_RGB_DEMAND_V14. RGB preference and an accepted widget owner are
 * the ONLY two sources of demand. Activity/USB/settings/PM alone are not. */
static bool rgb_display_allowed_locked(void) {
    return manager_started && !display_idle && zmk_activity_get_state() != ZMK_ACTIVITY_SLEEP &&
           !corne_activity_sleep_transition();
}

static void rgb_stop_renderer_locked(void) {
    if (renderer_running) {
        normal_frame_valid = false;
        renderer_running = false;
        k_timer_stop(&underglow_tick);
    }
}

/* Always attempt the rail OFF even when suspend or a black frame fails.
 * Do not write to an unpowered strip. An OFF retry never enables power. */
static int rgb_power_off_locked(int powered) {
    rgb_stop_renderer_locked();
    normal_frame_valid = false;
    memset(pixels, 0, sizeof(pixels));
    memset(smoothed_pixels, 0, sizeof(smoothed_pixels));
    smoothed_pixels_initialized = true;
    if (powered > 0 && corne_strip_bus_active()) {
        int rc = led_strip_update_rgb(led_strip, smoothed_pixels, STRIP_NUM_PIXELS);
        if (rc < 0) {
            LOG_WRN("WS2812 black frame failed: %d", rc);
        }
    }
    int bus_rc = corne_strip_bus_pm(PM_DEVICE_ACTION_SUSPEND);
    int rail_rc = corne_ext_power_set_rgb(ext_power, false);
    int rc = rail_rc != 0 ? rail_rc : bus_rc;
    if (rc != 0) {
        corne_off_retry_failed_locked();
    } else {
        corne_off_retry_clear_locked();
    }
    return rc;
}

static int rgb_reconcile_locked(void) {
    corne_rgb_reconcile_dirty = true;
    if (!manager_started) {
        return 0;
    }
    const bool fading_to_black = renderer_running && !rgb_smoothed_is_black();
    const bool allow_display = rgb_display_allowed_locked();
    const bool need_renderer = allow_display && state.on && !overlay_suspended &&
                               (!rgb_brightness_is_zero() || fading_to_black);
    const bool need_power = allow_display && (need_renderer || overlay_suspended);
    if (need_power || corne_activity_sleep_transition()) {
        corne_off_retry_clear_locked();
    }
    /* A scheduled OFF-only error retry cannot start an ON transition. */
    if (need_power && corne_off_retry_running) {
        return 0;
    }
    if (!need_renderer) {
        rgb_stop_renderer_locked();
    }
    int powered = ext_power_get(ext_power);
    if (!need_power) {
        int rc = rgb_power_off_locked(powered);
        if (rc == 0) {
            corne_rgb_reconcile_dirty = false;
        }
        return rc;
    }
    if (powered < 0) {
        (void)rgb_power_off_locked(powered);
        return powered;
    }
    if (!powered) {
        normal_frame_valid = false;
        /* Rail first, then SPI: no signal drive into unpowered WS2812s.
         * Keep the larger of the board and widget startup delays. */
        int rc = corne_ext_power_set_rgb(ext_power, true);
        if (rc != 0) {
            (void)rgb_power_off_locked(ext_power_get(ext_power));
            return rc;
        }
        k_sleep(K_MSEC(MAX(CONFIG_WS2812_WIDGET_EXT_POWER_STARTUP_DELAY_MS,
                           DT_PROP_OR(DT_INST(0, zmk_ext_power_generic), init_delay_ms, 0))));
        if (!rgb_display_allowed_locked()) {
            (void)rgb_power_off_locked(ext_power_get(ext_power));
            return -EBUSY;
        }
    }
    int rc = corne_strip_bus_pm(PM_DEVICE_ACTION_RESUME);
    if (rc != 0 || !corne_strip_bus_active()) {
        (void)rgb_power_off_locked(ext_power_get(ext_power));
        return rc != 0 ? rc : -EIO;
    }
    if (need_renderer && !renderer_running) {
        renderer_running = true;
        k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(50));
    }
    corne_rgb_reconcile_dirty = false;
    return 0;
}

/* Widget frame writes use the SAME mutex as rail transitions. The caller
 * holds the widget mutex; this module never acquires it in reverse order.
 * A stray frame is not a power request. */
int corne_rgb_widget_write(struct led_rgb *frame, size_t count);
int corne_rgb_widget_write(struct led_rgb *frame, size_t count) {
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    int rc = -EBUSY;
    if (rgb_display_allowed_locked() && overlay_suspended &&
        ext_power_get(ext_power) > 0 && corne_strip_bus_active()) {
        rc = led_strip_update_rgb(led_strip, frame, count);
    }
    k_mutex_unlock(&rgb_rail_mutex);
    return rc;
}

#if IS_ENABLED(CONFIG_SETTINGS)
