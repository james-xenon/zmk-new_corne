static int rgb_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;
    int rc;

    if (settings_name_steq(name, "state", &next) && !next) {
        if (len != sizeof(state)) {
            return -EINVAL;
        }

        k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
        struct rgb_underglow_state loaded;
        rc = read_cb(cb_arg, &loaded, sizeof(loaded));
        if (rc == (int)sizeof(loaded)) {
            state = loaded;
            saved_rgb_preference = loaded;
            /* Keep settings robust across experiments/downgrades/corruption. */
            if (state.current_effect >= UNDERGLOW_EFFECT_NUMBER) {
                state.current_effect = UNDERGLOW_EFFECT_SOLID;
                state.animation_step = 0;
            }
            rc = rgb_reconcile_locked();
        } else if (rc >= 0) {
            rc = -EIO;
        }
        k_mutex_unlock(&rgb_rail_mutex);
        return rc;
    }

    return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(rgb_underglow, "rgb/underglow", NULL, rgb_settings_set, NULL, NULL);

static struct k_work_delayable underglow_save_work;

static bool rgb_preferences_equal(const struct rgb_underglow_state *a,
                                  const struct rgb_underglow_state *b) {
    return a->on == b->on && a->color.h == b->color.h &&
           a->color.s == b->color.s && a->color.b == b->color.b &&
           a->animation_speed == b->animation_speed &&
           a->current_effect == b->current_effect;
}

/* Called in thread context, before PM suspends flash. Both the debounced
 * worker and the sleep worker run on the system queue. The RGB mutex
 * serializes the settings snapshot against concurrent RGB mutations. */
/* Serialize flash saves, but release the renderer mutex before NVS.
 * A later change is saved by its own scheduled/explicit flush. */
K_MUTEX_DEFINE(rgb_settings_mutex);
static int rgb_save_preferences(void) {
    k_mutex_lock(&rgb_settings_mutex, K_FOREVER);
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    struct rgb_underglow_state snapshot = state;
    bool changed = !rgb_preferences_equal(&snapshot, &saved_rgb_preference);
    k_mutex_unlock(&rgb_rail_mutex);
    int rc = 0;
    if (changed) {
        snapshot.animation_step = 0;
        rc = settings_save_one("rgb/underglow/state", &snapshot, sizeof(snapshot));
        if (rc == 0) {
            saved_rgb_preference = snapshot;
        }
    }
    k_mutex_unlock(&rgb_settings_mutex);
    return rc;
}

static void zmk_rgb_underglow_save_state_work(struct k_work *_work) {
    ARG_UNUSED(_work);
    int rc = rgb_save_preferences();
    if (rc != 0) {
        LOG_WRN("RGB preference save failed: %d", rc);
    }
}
#endif

/* CORNE_RGB_PERSIST_V15: never wait for another system-queue work item
 * from the sleep worker. Save the current changed preference synchronously. */
int corne_rgb_flush_settings(void);
int corne_rgb_flush_settings(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    (void)k_work_cancel_delayable(&underglow_save_work);
    return rgb_save_preferences();
#else
    return 0;
#endif
}

static int zmk_rgb_underglow_init(void) {
    led_strip = DEVICE_DT_GET(STRIP_CHOSEN);
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (!device_is_ready(ext_power)) {
        LOG_ERR("External power device \"%s\" is not ready", ext_power->name);
        return -ENODEV;
    }
#endif
    state = (struct rgb_underglow_state){
        color : {
            h : CONFIG_ZMK_RGB_UNDERGLOW_HUE_START,
            s : CONFIG_ZMK_RGB_UNDERGLOW_SAT_START,
            b : CONFIG_ZMK_RGB_UNDERGLOW_BRT_START,
        },
        animation_speed : CONFIG_ZMK_RGB_UNDERGLOW_SPD_START,
        current_effect : CONFIG_ZMK_RGB_UNDERGLOW_EFF_START,
        animation_step : 0,
        on : IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_ON_START)
    };
#if IS_ENABLED(CONFIG_SETTINGS)
    k_work_init_delayable(&underglow_save_work, zmk_rgb_underglow_save_state_work);
#endif
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
    state.on = zmk_usb_is_powered();
#endif

#if IS_ENABLED(CONFIG_SETTINGS)
    saved_rgb_preference = state;
#endif

    /* The dedicated rail starts OFF in the driver. Suspend the unused
     * SPIM3 immediately; the widget starts the demand manager after settings.
     * If this fails, the first reconcile retries before any frame. */
    int rc = corne_strip_bus_pm(PM_DEVICE_ACTION_SUSPEND);
    if (rc != 0) {
        LOG_WRN("Corne initial SPI suspend failed: %d", rc);
    }
    return 0;
}

int zmk_rgb_underglow_save_state(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    int ret = k_work_reschedule(&underglow_save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));
    return MIN(ret, 0);
#else
    return 0;
#endif
}
int zmk_rgb_underglow_get_state(bool *on_off) {
    if (!led_strip)
        return -ENODEV;

    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    *on_off = state.on;
    k_mutex_unlock(&rgb_rail_mutex);
    return 0;
}

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
/* CORNE_RGB_PREFERENCE_V9: absolute, idempotent preference from the central.
 * No flash write or animation reset on an unchanged snapshot. */
int corne_right_rgb_preference(bool on);
int corne_right_rgb_preference(bool on) {
    if (!led_strip || corne_activity_sleep_transition()) {
        return -EBUSY;
    }
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    bool changed = state.on != on;
    if (changed) {
        state.on = on;
        if (on) {
            state.animation_step = 0;
        }
        corne_rgb_snapshot_save_pending = true;
    }
    int rc = (changed || corne_rgb_reconcile_dirty) ? rgb_reconcile_locked() : 0;
    int save_rc = 0;
    if (corne_rgb_snapshot_save_pending) {
        /* Existing debounce only; don't schedule a write for an unchanged
         * preference unless the preceding scheduling attempt failed. */
        save_rc = zmk_rgb_underglow_save_state();
        if (save_rc == 0) {
            corne_rgb_snapshot_save_pending = false;
        }
    }
    k_mutex_unlock(&rgb_rail_mutex);
    return rc != 0 ? rc : save_rc;
}
#endif
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
void corne_right_layers_resync(void);
#endif

int zmk_rgb_underglow_on(void) {
    if (!led_strip) {
        return -ENODEV;
    }
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    bool changed = !state.on;
#endif
    state.on = true;
    state.animation_step = 0;
    int rc = rgb_reconcile_locked();
    k_mutex_unlock(&rgb_rail_mutex);
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    if (changed) {
        corne_right_layers_resync();
    }
#endif
    int save_rc = zmk_rgb_underglow_save_state();
    return rc != 0 ? rc : save_rc;
}

int zmk_rgb_underglow_off(void) {
    if (!led_strip) {
        return -ENODEV;
    }
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.on = false;
    int rc = rgb_reconcile_locked();
    k_mutex_unlock(&rgb_rail_mutex);
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    corne_right_layers_resync();
#endif
    int save_rc = zmk_rgb_underglow_save_state();
    return rc != 0 ? rc : save_rc;
}

/* Acquire the strip for the widget, even if normal RGB is already OFF.
 * RGB ON/OFF while owned updates the preference, not the widget's rail. */
int zmk_rgb_underglow_overlay_suspend(void) {
    if (!led_strip) {
        return -ENODEV;
    }
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition() || zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    overlay_suspended = true;
    normal_frame_valid = false;
    int rc = rgb_reconcile_locked();
    if (rc != 0) {
        overlay_suspended = false;
        (void)rgb_reconcile_locked();
    } else {
        memset(smoothed_pixels, 0, sizeof(smoothed_pixels));
        memset(column_accumulator,0,sizeof(column_accumulator));
        smoothed_pixels_initialized = true;
    }
    k_mutex_unlock(&rgb_rail_mutex);
    return rc;
}

/* Release to the current normal RGB preference, never a saved snapshot. */
int zmk_rgb_underglow_overlay_resume(void) {
    if (!led_strip) {
        return -ENODEV;
    }
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    overlay_suspended = false;
    normal_frame_valid = false;
    int rc = rgb_reconcile_locked();
    k_mutex_unlock(&rgb_rail_mutex);
    return rc;
}

/* The widget is the single owner of the idle policy on both halves. */
int zmk_rgb_underglow_widget_set_idle(bool off) {
    if (!led_strip) {
        return -ENODEV;
    }
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    manager_started = true;
    display_idle = off;
    int rc = rgb_reconcile_locked();
    k_mutex_unlock(&rgb_rail_mutex);
    return rc;
}

int corne_rgb_adjust_smoothing(unsigned command);
int corne_rgb_adjust_smoothing(unsigned command) {
    k_mutex_lock(&rgb_rail_mutex,K_FOREVER);
    unsigned effect=state.current_effect;
    k_mutex_unlock(&rgb_rail_mutex);
    return corne_columns_queue_adjust(effect,command);
}
int zmk_rgb_underglow_calc_effect(int direction) {
    const int count = sizeof(eyelash_effect_cycle_order) / sizeof(eyelash_effect_cycle_order[0]);
    int current_index = 0;

    for (int i = 0; i < count; i++) {
        if (eyelash_effect_cycle_order[i] == state.current_effect) {
            current_index = i;
            break;
        }
    }

    int next = current_index + direction;
    while (next < 0) {
        next += count;
    }
    next %= count;

    return eyelash_effect_cycle_order[next];
}

int zmk_rgb_underglow_select_effect(int effect) {
    if (!led_strip)
        return -ENODEV;

    if (effect < 0 || effect >= UNDERGLOW_EFFECT_NUMBER) {
        return -EINVAL;
    }

    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.current_effect = effect;
    state.animation_step = 0;
    k_mutex_unlock(&rgb_rail_mutex);

    return zmk_rgb_underglow_save_state();
}
int zmk_rgb_underglow_cycle_effect(int direction) {
    return zmk_rgb_underglow_select_effect(zmk_rgb_underglow_calc_effect(direction));
}

int zmk_rgb_underglow_toggle(void) {
    bool on;
    int rc = zmk_rgb_underglow_get_state(&on);
    if (rc != 0) {
        return rc;
    }
    return on ? zmk_rgb_underglow_off() : zmk_rgb_underglow_on();
}

int zmk_rgb_underglow_set_hsb(struct zmk_led_hsb color) {
    if (color.h > HUE_MAX || color.s > SAT_MAX || color.b > BRT_MAX) {
        return -ENOTSUP;
    }

    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.color = color;
    int rc = rgb_reconcile_locked();
    k_mutex_unlock(&rgb_rail_mutex);
    int save_rc = zmk_rgb_underglow_save_state();
    return rc != 0 ? rc : save_rc;
}
struct zmk_led_hsb zmk_rgb_underglow_calc_hue(int direction) {
    struct zmk_led_hsb color = state.color;

    color.h += HUE_MAX + (direction * CONFIG_ZMK_RGB_UNDERGLOW_HUE_STEP);
    color.h %= HUE_MAX;

    return color;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_sat(int direction) {
    struct zmk_led_hsb color = state.color;
    int s = color.s + (direction * CONFIG_ZMK_RGB_UNDERGLOW_SAT_STEP);
    if (s < 0) {
        s = 0;
    } else if (s > SAT_MAX) {
        s = SAT_MAX;
    }
    color.s = s;

    return color;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_brt(int direction) {
    struct zmk_led_hsb color = state.color;

    int b = color.b + (direction * CONFIG_ZMK_RGB_UNDERGLOW_BRT_STEP);
    color.b = CLAMP(b, 0, BRT_MAX);

    return color;
}
int zmk_rgb_underglow_change_hue(int direction) {
    if (!led_strip)
        return -ENODEV;

    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.color = zmk_rgb_underglow_calc_hue(direction);
    k_mutex_unlock(&rgb_rail_mutex);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_sat(int direction) {
    if (!led_strip)
        return -ENODEV;

    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.color = zmk_rgb_underglow_calc_sat(direction);
    k_mutex_unlock(&rgb_rail_mutex);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_brt(int direction) {
    if (!led_strip)
        return -ENODEV;
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.color = zmk_rgb_underglow_calc_brt(direction);
    int rc = rgb_reconcile_locked();
    k_mutex_unlock(&rgb_rail_mutex);
    int save_rc = zmk_rgb_underglow_save_state();
    return rc != 0 ? rc : save_rc;
}

int zmk_rgb_underglow_change_spd(int direction) {
    if (!led_strip)
        return -ENODEV;

    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_activity_sleep_transition()) {
        k_mutex_unlock(&rgb_rail_mutex);
        return -EBUSY;
    }
    state.animation_speed = CLAMP((int)state.animation_speed + direction, 1, 5);
    k_mutex_unlock(&rgb_rail_mutex);
    return zmk_rgb_underglow_save_state();
}
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE) ||                                          \
    IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
struct rgb_underglow_sleep_state {
    bool is_awake;
    bool rgb_state_before_sleeping;
};

static int rgb_underglow_auto_state(bool target_wake_state) {
    static struct rgb_underglow_sleep_state sleep_state = {
        is_awake : true,
        rgb_state_before_sleeping : false
    };
    // wake up event while awake, or sleep event while sleeping -> no-op
    if (target_wake_state == sleep_state.is_awake) {
        return 0;
    }
    sleep_state.is_awake = target_wake_state;
    if (sleep_state.is_awake) {
        if (sleep_state.rgb_state_before_sleeping) {
            return zmk_rgb_underglow_on();
        } else {
            return zmk_rgb_underglow_off();
        }
    } else {
        sleep_state.rgb_state_before_sleeping = state.on;
        return zmk_rgb_underglow_off();
    }
}

static int rgb_underglow_event_listener(const zmk_event_t *eh) {
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE)
    if (as_zmk_activity_state_changed(eh)) {
        return rgb_underglow_auto_state(zmk_activity_get_state() == ZMK_ACTIVITY_ACTIVE);
    }
#endif
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
    if (as_zmk_usb_conn_state_changed(eh)) {
        return rgb_underglow_auto_state(zmk_usb_is_powered());
    }
#endif

    return -ENOTSUP;
}

ZMK_LISTENER(rgb_underglow, rgb_underglow_event_listener);
#endif // IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE) ||
       // IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE)
ZMK_SUBSCRIPTION(rgb_underglow, zmk_activity_state_changed);
#endif
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
ZMK_SUBSCRIPTION(rgb_underglow, zmk_usb_conn_state_changed);
#endif

SYS_INIT(zmk_rgb_underglow_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);