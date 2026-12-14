static void buffer_fill(struct led_rgb color) {
	for (int i = 0; i < WS2812_NUM_PIXELS; i++) {
		pixels[i] = color;
	}
}

static void buffer_range(struct led_rgb color, uint8_t start, uint8_t count) {
	uint16_t end = MIN((uint16_t)start + count, WS2812_NUM_PIXELS);
	if (start >= WS2812_NUM_PIXELS) {
		return;
	}
	for (uint16_t i = start; i < end; i++) {
		pixels[i] = color;
	}
}

static int flush_pixels(void) {
    if (corne_activity_sleep_transition()) {
        return 0;
    }
	if (!widget_owns_strip || display_is_idle()) {
		return 0;
	}
	/* Keep pixels[] at full logical color and apply brightness only at output.
	 * This makes brightness changes lossless and immediately reversible. */
	const uint8_t brightness = (uint8_t)atomic_get(&widget_brightness_percent);
	for (int i = 0; i < WS2812_NUM_PIXELS; i++) {
		output_pixels[i].r =
			(uint8_t)(((uint16_t)pixels[i].r * brightness) / 100U);
		output_pixels[i].g =
			(uint8_t)(((uint16_t)pixels[i].g * brightness) / 100U);
		output_pixels[i].b =
			(uint8_t)(((uint16_t)pixels[i].b * brightness) / 100U);
	}
	return corne_rgb_widget_write(output_pixels, WS2812_NUM_PIXELS);
}

static int set_all_pixels(struct led_rgb color) {
	buffer_fill(color);
	return flush_pixels();
}

/* Forward declarations used by brightness control. */
static bool static_lighting_needed(void);
static int redraw_static_lighting_locked(void);
static int sync_static_lighting_locked(void);

/* -------------------------------------------------------------------------
Non-blocking access to the LED strip
------------------------------------------------------------------------- */
static void ws2812_abort_animation(void) {
	atomic_set(&animation_abort, 1);
	k_sem_give(&animation_abort_sem);
}

/* Release the lighting mutex and apply any static-state change that another
 * thread could not apply because we were holding the mutex. Every owner of
 * ws2812_lighting_mutex must unlock through this function. */
static void ws2812_lighting_unlock(void) {
	k_mutex_unlock(&ws2812_lighting_mutex);

	while (atomic_get(&static_sync_pending) != 0) {
		if (k_mutex_lock(&ws2812_lighting_mutex, K_NO_WAIT) != 0) {
			/* Someone else owns the strip now; they flush on their unlock. */
			return;
		}
		if (atomic_cas(&static_sync_pending, 1, 0)) {
			sync_static_lighting_locked();
		}
		k_mutex_unlock(&ws2812_lighting_mutex);
	}
}

/* Re-sync persistent/Caps lighting WITHOUT ever waiting for a running blink.
 * Strip idle: applied immediately.
 * Strip busy: the pending flag is picked up when the owner unlocks, and the
 * blink is cut short (if requested) so the new state shows up at once. */
static void ws2812_request_static_sync(bool interrupt_animation) {
	atomic_set(&static_sync_pending, 1);

	if (k_mutex_lock(&ws2812_lighting_mutex, K_NO_WAIT) == 0) {
		if (atomic_cas(&static_sync_pending, 1, 0)) {
			sync_static_lighting_locked();
		}
		ws2812_lighting_unlock();
		return;
	}

	if (interrupt_animation) {
		ws2812_abort_animation();
	}
}

/* Take the mutex; if a blink is running, cut it short instead of sitting
 * behind it (the animation thread notices within one frame). */
static void ws2812_lock_interrupting(void) {
	if (k_mutex_lock(&ws2812_lighting_mutex, K_NO_WAIT) == 0) {
		return;
	}
	ws2812_abort_animation();
	k_mutex_lock(&ws2812_lighting_mutex, K_FOREVER);
}

/* -------------------------------------------------------------------------
Widget brightness control + persistence
------------------------------------------------------------------------- */
static uint8_t clamp_widget_brightness(uint8_t percent) {
	return CLAMP(percent, WS2812_WIDGET_BRIGHTNESS_MIN, WS2812_WIDGET_BRIGHTNESS_MAX);
}

#if IS_ENABLED(CONFIG_SETTINGS)
/* CORNE_WIDGET_PERSIST_V15: brightness is a one-byte setting on disk,
 * independent of the atomic RAM representation. No writes when unchanged. */
K_MUTEX_DEFINE(widget_settings_mutex);
static int save_widget_brightness(void) {
    k_mutex_lock(&widget_settings_mutex, K_FOREVER);
    uint8_t value = (uint8_t)atomic_get(&widget_brightness_percent);
    int rc = 0;
    if (value != saved_widget_brightness) {
        rc = settings_save_one("ws2812_widget/brightness", &value, sizeof(value));
        if (rc == 0) {
            saved_widget_brightness = value;
        }
    }
    k_mutex_unlock(&widget_settings_mutex);
    return rc;
}

static void save_widget_brightness_work_handler(struct k_work *work) {
	ARG_UNUSED(work);
	int rc = save_widget_brightness();
	if (rc < 0) {
		LOG_WRN("Failed to save WS2812 widget brightness: %d", rc);
	}
}

K_WORK_DELAYABLE_DEFINE(widget_brightness_save_work, save_widget_brightness_work_handler);
#endif

int corne_widget_flush_settings(void);
int corne_widget_flush_settings(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    (void)k_work_cancel_delayable(&widget_brightness_save_work);
    return save_widget_brightness();
#else
    return 0;
#endif
}

static void schedule_widget_brightness_save(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
	k_work_reschedule(&widget_brightness_save_work,
			  K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));
#endif
}

static void set_widget_brightness(uint8_t percent, bool schedule_save) {
	uint8_t new_value = clamp_widget_brightness(percent);

    /* Atomic with the sleep transition on this single-core SoC. A setter
     * admitted before transition is included by the later sleep flush. */
    unsigned int key = irq_lock();
    if (corne_activity_sleep_transition()) {
        irq_unlock(key);
        return;
    }
    bool changed = atomic_set(&widget_brightness_percent, new_value) != new_value;
    irq_unlock(key);
    if (!changed) {
        return;
    }
	/* Never wait for a running blink: its following frames and its final
	 * static redraw already use the new brightness. */
	ws2812_request_static_sync(false);

	if (schedule_save) schedule_widget_brightness_save();
	LOG_INF("WS2812 widget brightness: %u%%", new_value);
}

void ws2812_set_widget_brightness(uint8_t percent) {
    set_widget_brightness(percent, true);
}
void corne_widget_set_brightness_deferred(uint8_t percent);
void corne_widget_set_brightness_deferred(uint8_t percent) {
    set_widget_brightness(percent, false);
}

void ws2812_change_widget_brightness(int8_t direction) {
	int value = atomic_get(&widget_brightness_percent);

	if (direction > 0) {
		value += WS2812_WIDGET_BRIGHTNESS_STEP;
	} else if (direction < 0) {
		value -= WS2812_WIDGET_BRIGHTNESS_STEP;
	} else {
		return;
	}

	value = CLAMP(value, WS2812_WIDGET_BRIGHTNESS_MIN, WS2812_WIDGET_BRIGHTNESS_MAX);
	ws2812_set_widget_brightness((uint8_t)value);
}

void ws2812_reset_widget_brightness(void) {
	ws2812_set_widget_brightness(WS2812_WIDGET_BRIGHTNESS_DEFAULT);
}

uint8_t ws2812_get_widget_brightness(void) {
	return (uint8_t)atomic_get(&widget_brightness_percent);
}

#if IS_ENABLED(CONFIG_SETTINGS)
static int ws2812_widget_settings_set(const char *name, size_t len,
				      settings_read_cb read_cb, void *cb_arg) {
	if (strcmp(name, "brightness") != 0) {
		return -ENOENT;
	}

	if (len != sizeof(uint8_t)) {
		return -EINVAL;
	}

	uint8_t saved = WS2812_WIDGET_BRIGHTNESS_DEFAULT;
	int rc = read_cb(cb_arg, &saved, sizeof(saved));
	if (rc < 0) {
		return rc;
	}

    if (rc != (int)sizeof(saved)) {
        return -EIO;
    }
    saved_widget_brightness = saved;
    uint8_t value = clamp_widget_brightness(saved);
    atomic_set(&widget_brightness_percent, value);
    LOG_INF("Loaded WS2812 widget brightness: %u%%", value);
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(ws2812_widget_brightness,
			       "ws2812_widget",
			       NULL,
			       ws2812_widget_settings_set,
			       NULL,
			       NULL);
#endif

/* -------------------------------------------------------------------------
Normal underglow/ext-power helpers
------------------------------------------------------------------------- */
/* This build deliberately requires the patched RGB manager. It owns the
 * rail and serializes renderer transitions with its own short-lived mutex.
 * The widget mutex remains held across flashes; the RGB manager never takes it. */
BUILD_ASSERT(IS_ENABLED(CONFIG_WS2812_WIDGET_USE_RGB_UNDERGLOW_OVERLAY_API),
	     "Corne WS2812 power manager requires the RGB overlay API");
BUILD_ASSERT(IS_ENABLED(CONFIG_WS2812_WIDGET_USE_EXT_POWER),
	     "Corne WS2812 power manager requires EXT_POWER");

