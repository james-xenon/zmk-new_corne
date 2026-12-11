/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 *
 * Eyelash Corne smooth RGB36 extension:
 * - existing effect IDs 0..15 are preserved for saved-settings compatibility
 * - effects 16..36 add new ambient, motion, particle, and themed animations
 * - all rendered frames pass through a common temporal smoothing layer
 * - RGB_EFF/RGB_EFR use a separate logical cycle order without renumbering IDs
 * - rgb_underglow_state layout is intentionally unchanged for settings compatibility
 */

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <errno.h>
#include <zephyr/pm/device.h>

#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/logging/log.h>

#include <zephyr/drivers/led_strip.h>
#include <drivers/ext_power.h>

#include <zmk/rgb_underglow.h>
#include <zmk/activity.h>
bool corne_activity_sleep_transition(void);
#include <zmk/usb.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/workqueue.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if !DT_HAS_CHOSEN(zmk_underglow)

#error "A zmk,underglow chosen node must be declared"

#endif

#define STRIP_CHOSEN DT_CHOSEN(zmk_underglow)
#define STRIP_NUM_PIXELS DT_PROP(STRIP_CHOSEN, chain_length)
#define HUE_MAX 360
#define SAT_MAX 100
#define BRT_MAX 100

/* Eyelash Corne wiring used by this configuration:
 * 21 physical LEDs = 3 rows x 7 logical column positions.
 * Pixel indices 0/7/14 are logical column 0, 1/8/15 are column 1, etc.
 * The original effects 0..3 intentionally do NOT use this mapping.
 */
#define EYELASH_LOGICAL_COLUMNS 7

BUILD_ASSERT(CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN <= CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX,
             "ERROR: RGB underglow maximum brightness is less than minimum brightness");
BUILD_ASSERT((STRIP_NUM_PIXELS % EYELASH_LOGICAL_COLUMNS) == 0,
             "RGB16 effects expect the Eyelash LED count to be divisible by 7");

enum rgb_underglow_effect {
    /* Existing IDs 0..15 stay stable for saved-settings compatibility. */
    UNDERGLOW_EFFECT_SOLID = 0,
    UNDERGLOW_EFFECT_BREATHE,
    UNDERGLOW_EFFECT_SPECTRUM,
    UNDERGLOW_EFFECT_SWIRL,
    UNDERGLOW_EFFECT_COLUMN_RAINBOW,
    UNDERGLOW_EFFECT_RAINBOW_WAVE,
    UNDERGLOW_EFFECT_SCANNER,
    UNDERGLOW_EFFECT_CENTER_OUT,
    UNDERGLOW_EFFECT_METEOR,
    UNDERGLOW_EFFECT_PULSE_WAVE,
    UNDERGLOW_EFFECT_ALTERNATING,
    UNDERGLOW_EFFECT_MOVING_GRADIENT,
    UNDERGLOW_EFFECT_AURORA,
    UNDERGLOW_EFFECT_SPARKLE,
    UNDERGLOW_EFFECT_FIRE,
    UNDERGLOW_EFFECT_MATRIX,

    /* New smooth Eyelash effects. */
    UNDERGLOW_EFFECT_PASTEL_FLOW,
    UNDERGLOW_EFFECT_OCEAN,
    UNDERGLOW_EFFECT_SUNSET,
    UNDERGLOW_EFFECT_LAVA,
    UNDERGLOW_EFFECT_FOREST,
    UNDERGLOW_EFFECT_PLASMA,
    UNDERGLOW_EFFECT_COMET,
    UNDERGLOW_EFFECT_DUAL_COMET,
    UNDERGLOW_EFFECT_DUAL_SCANNER,
    UNDERGLOW_EFFECT_EDGE_IN,
    UNDERGLOW_EFFECT_CENTER_GLOW,
    UNDERGLOW_EFFECT_RIPPLE,
    UNDERGLOW_EFFECT_TWINKLE,
    UNDERGLOW_EFFECT_FIREFLIES,
    UNDERGLOW_EFFECT_CANDLE,
    UNDERGLOW_EFFECT_EMBERS,
    UNDERGLOW_EFFECT_SOFT_RAIN,
    UNDERGLOW_EFFECT_GALAXY,
    UNDERGLOW_EFFECT_SHIMMER,
    UNDERGLOW_EFFECT_NORTHERN_LIGHTS,
    UNDERGLOW_EFFECT_COLUMN_PULSE,
    UNDERGLOW_EFFECT_NUMBER
};

/*
 * Cycling order is intentionally independent from the numeric IDs above.
 * This keeps old saved effect IDs valid while making RGB_EFF/RGB_EFR feel
 * logically grouped: base/color -> ambient -> motion -> particles/themes.
 */
static const uint8_t eyelash_effect_cycle_order[] = {
    UNDERGLOW_EFFECT_BREATHE,
    UNDERGLOW_EFFECT_SPECTRUM,
    UNDERGLOW_EFFECT_SWIRL,
    UNDERGLOW_EFFECT_RAINBOW_WAVE,
    UNDERGLOW_EFFECT_MOVING_GRADIENT,
    UNDERGLOW_EFFECT_PASTEL_FLOW,
    UNDERGLOW_EFFECT_AURORA,
    UNDERGLOW_EFFECT_OCEAN,
    UNDERGLOW_EFFECT_SUNSET,
    UNDERGLOW_EFFECT_FOREST,
    UNDERGLOW_EFFECT_LAVA,
    UNDERGLOW_EFFECT_PLASMA,
    UNDERGLOW_EFFECT_PULSE_WAVE,
    UNDERGLOW_EFFECT_SHIMMER,
    UNDERGLOW_EFFECT_COLUMN_PULSE,
    UNDERGLOW_EFFECT_SCANNER,
    UNDERGLOW_EFFECT_DUAL_SCANNER,
    UNDERGLOW_EFFECT_CENTER_OUT,
    UNDERGLOW_EFFECT_CENTER_GLOW,
    UNDERGLOW_EFFECT_EDGE_IN,
    UNDERGLOW_EFFECT_RIPPLE,
    UNDERGLOW_EFFECT_METEOR,
    UNDERGLOW_EFFECT_COMET,
    UNDERGLOW_EFFECT_DUAL_COMET,
    UNDERGLOW_EFFECT_ALTERNATING,
    UNDERGLOW_EFFECT_MATRIX,
    UNDERGLOW_EFFECT_SOFT_RAIN,
    UNDERGLOW_EFFECT_SPARKLE,
    UNDERGLOW_EFFECT_TWINKLE,
    UNDERGLOW_EFFECT_FIREFLIES,
    UNDERGLOW_EFFECT_FIRE,
    UNDERGLOW_EFFECT_CANDLE,
    UNDERGLOW_EFFECT_EMBERS,
    UNDERGLOW_EFFECT_GALAXY,
    UNDERGLOW_EFFECT_NORTHERN_LIGHTS,
    UNDERGLOW_EFFECT_SOLID,
    UNDERGLOW_EFFECT_COLUMN_RAINBOW,
};

struct rgb_underglow_state {
    struct zmk_led_hsb color;
    uint8_t animation_speed;
    uint8_t current_effect;
    uint16_t animation_step;
    bool on;
};

static const struct device *led_strip;

static struct led_rgb pixels[STRIP_NUM_PIXELS];

/*
 * The effect functions render into pixels[] (target frame). The strip itself
 * is driven from smoothed_pixels[]. This single temporal low-pass layer makes
 * every effect transition gradual, including effect changes and deterministic
 * random effects, without changing the persisted rgb_underglow_state layout.
 *
 * 4 = softer/slower transitions, 3 = faster, 5 = very soft.
 */
#define EYELASH_RGB_SMOOTH_DIVISOR 4
static struct led_rgb smoothed_pixels[STRIP_NUM_PIXELS];
static bool smoothed_pixels_initialized;
/* CORNE_RGB_BLACK_IDLE_V3: only cache successful normal-renderer frames.
 * The widget and power transitions invalidate the cache. */
static struct led_rgb last_normal_frame[STRIP_NUM_PIXELS];
static bool normal_frame_valid;
static uint32_t last_normal_generation;
static int64_t last_normal_frame_ms;
#define CORNE_RGB_REFRESH_MS 1000


/* IMPORTANT: do not add fields here. This exact state layout is stored in settings. */
static struct rgb_underglow_state state;
#if IS_ENABLED(CONFIG_SETTINGS)
/* CORNE_RGB_PERSIST_V15: compare user preferences, not live animation phase. */
static struct rgb_underglow_state saved_rgb_preference;
#endif

/* ZMK_CORNE_RGB_RAIL_ARBITER_V5
 * state.on is the user's RGB preference (persisted as before).
 * overlay_suspended means the widget owns the strip (including static LEDs).
 * display_idle blanks both owners without altering the user's preference.
 * Only this module changes EXT_POWER. All normal RGB writes and rail changes
 * are serialized by rgb_rail_mutex; it never takes the widget mutex.
 */
static bool overlay_suspended;
static bool display_idle;
static bool manager_started;
static bool renderer_running;
K_MUTEX_DEFINE(rgb_rail_mutex);

BUILD_ASSERT(!IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE) &&
             !IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB),
             "Corne widget owns RGB idle/USB policy");
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER),
             "Corne RGB rail arbiter requires ZMK_RGB_UNDERGLOW_EXT_POWER");
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
static const struct device *const ext_power = DEVICE_DT_GET(DT_INST(0, zmk_ext_power_generic));
uint32_t corne_ext_power_generation(const struct device *dev);
int corne_ext_power_set_rgb(const struct device *dev, bool on);
#endif

static struct zmk_led_hsb hsb_scale_min_max(struct zmk_led_hsb hsb) {
    hsb.b = CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN +
            (CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX - CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN) * hsb.b / BRT_MAX;
    return hsb;
}
static struct zmk_led_hsb hsb_scale_zero_max(struct zmk_led_hsb hsb) {
    hsb.b = hsb.b * CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX / BRT_MAX;
    return hsb;
}

static struct led_rgb hsb_to_rgb(struct zmk_led_hsb hsb) {
    float r = 0, g = 0, b = 0;

    uint8_t i = hsb.h / 60;
    float v = hsb.b / ((float)BRT_MAX);
    float s = hsb.s / ((float)SAT_MAX);
    float f = hsb.h / ((float)HUE_MAX) * 6 - i;
    float p = v * (1 - s);
    float q = v * (1 - f * s);
    float t = v * (1 - (1 - f) * s);
    switch (i % 6) {
    case 0:
        r = v;
        g = t;
        b = p;
        break;
    case 1:
        r = q;
        g = v;
        b = p;
        break;
    case 2:
        r = p;
        g = v;
        b = t;
        break;
    case 3:
        r = p;
        g = q;
        b = v;
        break;
    case 4:
        r = t;
        g = p;
        b = v;
        break;
    case 5:
        r = v;
        g = p;
        b = q;
        break;
    }
    struct led_rgb rgb = {r : r * 255, g : g * 255, b : b * 255};

    return rgb;
}

/* --------------------------------------------------------------------------
 * Eyelash RGB helpers and globally-smoothed renderer.
 * -------------------------------------------------------------------------- */

static inline uint8_t eyelash_logical_column(int pixel_index) {
    return (uint8_t)(pixel_index % EYELASH_LOGICAL_COLUMNS);
}

static inline uint8_t eyelash_logical_row(int pixel_index) {
    return (uint8_t)(pixel_index / EYELASH_LOGICAL_COLUMNS);
}

static uint16_t eyelash_wrap_hue(int hue) {
    hue %= HUE_MAX;
    if (hue < 0) {
        hue += HUE_MAX;
    }
    return (uint16_t)hue;
}

static uint8_t eyelash_triangle_percent(uint16_t phase, uint16_t period) {
    if (period < 2) {
        return 100;
    }

    phase %= period;
    const uint16_t half = period / 2U;

    if (phase <= half) {
        return (uint8_t)((phase * 100U) / MAX(half, 1U));
    }

    return (uint8_t)(((period - phase) * 100U) / MAX(period - half, 1U));
}

static uint8_t eyelash_lerp_u8(uint8_t a, uint8_t b, uint8_t pct) {
    int value = (int)a + (((int)b - (int)a) * (int)pct) / 100;
    return (uint8_t)CLAMP(value, 0, 255);
}

static uint8_t eyelash_peak_percent(uint16_t distance, uint16_t radius, uint8_t floor_pct) {
    if (radius == 0 || distance >= radius) {
        return floor_pct;
    }

    return floor_pct +
           (uint8_t)(((uint32_t)(100U - floor_pct) * (radius - distance)) / radius);
}

/* Small deterministic hash. Random-looking effects interpolate between
 * deterministic keyframes, so they are repeatable and never hard-flicker. */
static uint32_t eyelash_hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

/* brightness_percent is relative to the user's current RGB brightness. */
static struct led_rgb eyelash_effect_rgb(int hue, uint8_t saturation,
                                         uint8_t brightness_percent) {
    struct zmk_led_hsb hsb = state.color;

    saturation = MIN(saturation, SAT_MAX);
    brightness_percent = MIN(brightness_percent, 100U);

    hsb.h = eyelash_wrap_hue(hue);
    hsb.s = saturation;
    hsb.b = (uint8_t)(((uint16_t)state.color.b * brightness_percent) / 100U);

    return hsb_to_rgb(hsb_scale_zero_max(hsb));
}

/* Palette-relative hue controls: preserve the designed palette at HUE_START,
 * while HUI/HUD rotate every hue in the palette by the same amount. */
static int eyelash_palette_hue(int base_hue) {
    return eyelash_wrap_hue(base_hue + (int)state.color.h -
                            (int)CONFIG_ZMK_RGB_UNDERGLOW_HUE_START);
}

/* Let SAT controls desaturate a palette without destroying relative hue offsets. */
static uint8_t eyelash_palette_saturation(uint8_t designed_saturation) {
    return (uint8_t)(((uint16_t)MIN(designed_saturation, SAT_MAX) * state.color.s) / SAT_MAX);
}

static uint8_t eyelash_smooth_channel(uint8_t current, uint8_t target) {
    if (current == target) {
        return current;
    }

    int16_t delta = (int16_t)target - (int16_t)current;
    int16_t step = delta / EYELASH_RGB_SMOOTH_DIVISOR;

    if (step == 0) {
        step = (delta > 0) ? 1 : -1;
    }

    return (uint8_t)((int16_t)current + step);
}

/* Compare only on-wire color channels, not Zephyr's optional scratch byte. */
static bool eyelash_same_frame(const struct led_rgb *a, const struct led_rgb *b) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        if (a[i].r != b[i].r || a[i].g != b[i].g || a[i].b != b[i].b) {
            return false;
        }
    }
    return true;
}

static bool rgb_brightness_is_zero(void) {
    return CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN == 0 && state.color.b == 0;
}

static bool rgb_smoothed_is_black(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        if (smoothed_pixels[i].r || smoothed_pixels[i].g || smoothed_pixels[i].b) {
            return false;
        }
    }
    return true;
}

/* CORNE_SPIM3_STANDBY_V9 / CORNE_RGB_SHARED_POWER_V14. This bus is exclusively used by the 21 WS2812s.
 * Its pinned driver uninitializes nrfx and applies the sleep pinctrl state.
 * Resuming restores default pinctrl; the next transfer initializes nrfx.
 * Call only under rgb_rail_mutex after normal/widget frames have stopped. */
static const struct device *const corne_strip_bus = DEVICE_DT_GET(DT_BUS(STRIP_CHOSEN));
static int corne_strip_bus_pm(enum pm_device_action action) {
    int rc = pm_device_action_run(corne_strip_bus, action);
    return rc == -EALREADY ? 0 : rc;
}
static bool corne_strip_bus_active(void) {
    enum pm_device_state pm_state;
    return pm_device_state_get(corne_strip_bus, &pm_state) == 0 &&
           pm_state == PM_DEVICE_STATE_ACTIVE;
}
static int rgb_reconcile_locked(void);

/* CORNE_RGB_OFF_RETRY_V10: finite, error-only retries. All fields and the
 * reconciliation itself are serialized by rgb_rail_mutex. */
/* CORNE_RGB_IDEMPOTENT_V11 */
static bool corne_rgb_reconcile_dirty = true;
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
static bool corne_rgb_snapshot_save_pending;
#endif
static unsigned int corne_off_retry_remaining;
static bool corne_off_retry_running;
static void corne_off_retry_handler(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(corne_off_retry_work, corne_off_retry_handler);

static void corne_off_retry_clear_locked(void) {
    corne_off_retry_remaining = 0;
    if (!corne_off_retry_running) {
        (void)k_work_cancel_delayable(&corne_off_retry_work);
    }
}

static void corne_off_retry_failed_locked(void) {
    if (!corne_off_retry_running && corne_off_retry_remaining == 0 &&
        !corne_activity_sleep_transition() &&
        zmk_activity_get_state() != ZMK_ACTIVITY_SLEEP) {
        corne_off_retry_remaining = 3;
        (void)k_work_reschedule(&corne_off_retry_work, K_MSEC(250));
    }
}

static void corne_off_retry_handler(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&rgb_rail_mutex, K_FOREVER);
    if (corne_off_retry_remaining == 0 || corne_activity_sleep_transition() ||
        zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP) {
        corne_off_retry_remaining = 0;
        k_mutex_unlock(&rgb_rail_mutex);
        return;
    }
    corne_off_retry_remaining--;
    corne_off_retry_running = true;
    int rc = rgb_reconcile_locked();
    corne_off_retry_running = false;
    if (rc != 0 && corne_off_retry_remaining > 0) {
        (void)k_work_reschedule(&corne_off_retry_work, K_MSEC(500));
    }
    k_mutex_unlock(&rgb_rail_mutex);
}

static int eyelash_flush_smoothed_frame(void) {
    if (!smoothed_pixels_initialized) {
        for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
            smoothed_pixels[i] = (struct led_rgb){r : 0, g : 0, b : 0};
        }
        smoothed_pixels_initialized = true;
    }

    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        smoothed_pixels[i].r = eyelash_smooth_channel(smoothed_pixels[i].r, pixels[i].r);
        smoothed_pixels[i].g = eyelash_smooth_channel(smoothed_pixels[i].g, pixels[i].g);
        smoothed_pixels[i].b = eyelash_smooth_channel(smoothed_pixels[i].b, pixels[i].b);
    }

    uint32_t generation = corne_ext_power_generation(ext_power);
    int64_t now = k_uptime_get();
    if (normal_frame_valid && generation == last_normal_generation &&
        now - last_normal_frame_ms < CORNE_RGB_REFRESH_MS &&
        eyelash_same_frame(smoothed_pixels, last_normal_frame)) {
        return 0;
    }

    int rc = led_strip_update_rgb(led_strip, smoothed_pixels, STRIP_NUM_PIXELS);
    if (rc == 0 && generation == corne_ext_power_generation(ext_power)) {
        memcpy(last_normal_frame, smoothed_pixels, sizeof(last_normal_frame));
        /* After a physical power cycle, send at least two frames separated
         * by the normal tick before suppressing identical frames. */
        normal_frame_valid = generation == last_normal_generation;
        last_normal_generation = generation;
        last_normal_frame_ms = now;
    } else {
        normal_frame_valid = false;
    }
    return rc;
}

static uint8_t eyelash_interpolated_random_level(uint32_t seed, uint16_t step,
                                                  uint16_t keyframe_len,
                                                  uint8_t min_pct,
                                                  uint8_t max_pct) {
    const uint32_t frame = step / keyframe_len;
    const uint8_t frac = (uint8_t)(((step % keyframe_len) * 100U) / keyframe_len);

    const uint32_t r0 = eyelash_hash32(seed + frame * 0x9e3779b9U);
    const uint32_t r1 = eyelash_hash32(seed + (frame + 1U) * 0x9e3779b9U);

    const uint8_t span = max_pct - min_pct;
    const uint8_t a = min_pct + (uint8_t)(r0 % (span + 1U));
    const uint8_t b = min_pct + (uint8_t)(r1 % (span + 1U));

    return eyelash_lerp_u8(a, b, frac);
}

/* --------------------------------------------------------------------------
 * Existing effects 0..15. IDs are retained for settings compatibility.
 * Their visual updates are now passed through the common smooth renderer.
 * -------------------------------------------------------------------------- */

/* 0: Solid user color. */
