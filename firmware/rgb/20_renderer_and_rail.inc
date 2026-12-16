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
    corne_render_columns();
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
        memset(column_accumulator,0,sizeof(column_accumulator));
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
        k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(25));
    }
    corne_rgb_reconcile_dirty = false;
    if(overlay_suspended){
        extern void corne_caps_rgb_changed(void);
        corne_caps_rgb_changed();
    }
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

/* Caps-only composition: the widget still owns the rail and strip. The
 * RGB mutex protects the existing animation phase and smoothing buffers. */
int corne_rgb_widget_caps_write(struct led_rgb *frame,size_t count,uint32_t mask,bool *background);
int corne_rgb_widget_caps_write(struct led_rgb *frame,size_t count,uint32_t mask,bool *background) {
    k_mutex_lock(&rgb_rail_mutex,K_FOREVER);
    *background=false;
    int rc=-EBUSY;
    if(count==STRIP_NUM_PIXELS&&rgb_display_allowed_locked()&&overlay_suspended&&
       ext_power_get(ext_power)>0&&corne_strip_bus_active()){
        if(state.on&&!rgb_brightness_is_zero()&&(mask&63u)!=63u){
            corne_render_columns();
            eyelash_update_smoothed_frame();
            for(unsigned i=0;i<6;i++)if(!(mask&BIT(i)))frame[i]=smoothed_pixels[i];
            *background=true;
        }
        rc=led_strip_update_rgb(led_strip,frame,count);
    }
    k_mutex_unlock(&rgb_rail_mutex);
    return rc;
}

#if IS_ENABLED(CONFIG_SETTINGS)
