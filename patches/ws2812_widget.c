/*
WS2812 indicator widget for ZMK v0.3.x.
Based on the old working widget.
Persistent cyan layers:
layer 2 = Russian SYMB       -> right half, cyan
layer 3 = Russian NUMB       -> left half,  cyan
layer 7 = English SYMB       -> right half, cyan
layer 8 = English NUMB       -> left half,  cyan only when latched (tog);
                              a plain momentary hold stays dark
Automatic white/red toggle layers:
layer 1  = KP_MODE
layer 13 = NAV2
layer 16 = GAMING1
layer 19 = SPEEDTYPE
Layer 20 LEFTHAND is intentionally NOT in automatic trigger mask,
because the keymap already flashes it explicitly using:
&ws2812_lsync 1
&ws2812_lsync 0
Manual reset flashes:
&ws2812_wdg 0 is used by reset_l0_green_flash.
&ws2812_wdg 9 is used by reset_kp_mode_green_flash and produces orange manual flash.
It produces the manual flash and suppresses automatic layer
ON/OFF flashes inside the suppression window.
*/
/* CORNE_WS2812_POWER_V8
 * ZMK_WS2812_IDLE_EXT_POWER_PATCH_V5
 * Corne-specific replacement for pinned widget a8674a9. The RGB36 renderer
 * arbitrates EXT_POWER; no saved historical rail/RGB state is restored.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#if defined(CONFIG_SOC_NRF52840)
#include <hal/nrf_power.h>
#endif
#include <zmk/activity.h>
bool corne_activity_sleep_transition(void);
#include <zmk/behavior.h>
#include <zmk/behavior_queue.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/central.h>
#endif
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/position_state_changed.h>
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
#include <zmk/events/split_peripheral_status_changed.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/battery.h>
#include <zmk/events/battery_state_changed.h>
/* Local snapshot; -1 means no valid ADC measurement, 0 is genuine empty. */
int corne_battery_read_percent(void);
#endif
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
#include <zmk/rgb_underglow.h>
#if IS_ENABLED(CONFIG_WS2812_WIDGET_USE_RGB_UNDERGLOW_OVERLAY_API)
/* Implemented by the RGB underglow patch used by this keyboard.
These calls pause/resume rendering without changing the persisted RGB on/off state. */
int zmk_rgb_underglow_overlay_suspend(void);
int zmk_rgb_underglow_overlay_resume(void);
int zmk_rgb_underglow_widget_set_idle(bool off);
int corne_rgb_widget_write(struct led_rgb *frame, size_t count);
#endif
#endif
#if IS_ENABLED(CONFIG_ZMK_EXT_POWER)
#include <drivers/ext_power.h>
#endif
/* -------------------------------------------------------------------------
Half detection
------------------------------------------------------------------------- */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT)
#define WS2812_HALF_IS_LEFT 1
#define WS2812_HALF_IS_RIGHT 1
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define WS2812_HALF_IS_LEFT 1
#define WS2812_HALF_IS_RIGHT 0
#else
#define WS2812_HALF_IS_LEFT 0
#define WS2812_HALF_IS_RIGHT 1
#endif
/* Layer events exist on central only. Peripheral receives persistent state via
ws2812_lsync (GLOBAL locality). */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define WS2812_HAS_LAYER_EVENTS 1
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>
#else
#define WS2812_HAS_LAYER_EVENTS 0
#endif
/* Real host HID indicators are needed only where the Caps LEDs physically are. */
#if WS2812_HALF_IS_LEFT && IS_ENABLED(CONFIG_ZMK_HID_INDICATORS)
#include <zmk/events/hid_indicators_changed.h>
#include <zmk/hid_indicators.h>
#endif
#include <zmk_ws2812_widget/widget.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

void ws2812_indicate_layer_orange(void);

/* -------------------------------------------------------------------------
Local USB VBUS detection
Do not use ZMK USB state here. In split keyboards only the central half
owns the USB stack. The nRF52840 hardware VBUS detector works independently
on each half and reports whether the local USB VBUS pin is powered.
------------------------------------------------------------------------- */
static bool ws2812_usb_vbus_present(void) {
#if defined(CONFIG_SOC_NRF52840)
	return (NRF_POWER->USBREGSTATUS & 0x01U) != 0U;
#else
	return false;
#endif
}

#define WS2812_STRIP_NODE DT_CHOSEN(zmk_ws2812_widget)
#if !DT_NODE_EXISTS(WS2812_STRIP_NODE)
#error "WS2812 widget chosen node zmk,ws2812-widget not found"
#endif
#define WS2812_NUM_PIXELS DT_PROP(WS2812_STRIP_NODE, chain_length)

/* -------------------------------------------------------------------------
Widget brightness
This brightness is independent from normal ZMK RGB underglow brightness.
It applies only to colors physically written by this widget: Caps Lock,
persistent layers, layer/manual flashes, battery and connectivity.
The value is adjustable from the keymap through &ws2812_wdg 6/7/8 and is
persisted in Zephyr settings when CONFIG_SETTINGS is enabled.
------------------------------------------------------------------------- */
#define WS2812_WIDGET_BRIGHTNESS_DEFAULT 50U
#define WS2812_WIDGET_BRIGHTNESS_MIN 10U
#define WS2812_WIDGET_BRIGHTNESS_MAX 100U
#define WS2812_WIDGET_BRIGHTNESS_STEP 10U

BUILD_ASSERT(WS2812_WIDGET_BRIGHTNESS_MIN <= WS2812_WIDGET_BRIGHTNESS_DEFAULT,
	     "WS2812 widget default brightness is below the minimum");
BUILD_ASSERT(WS2812_WIDGET_BRIGHTNESS_DEFAULT <= WS2812_WIDGET_BRIGHTNESS_MAX,
	     "WS2812 widget default brightness is above the maximum");
BUILD_ASSERT(WS2812_WIDGET_BRIGHTNESS_MAX <= 100U,
	     "WS2812 widget brightness maximum must not exceed 100 percent");
BUILD_ASSERT(CONFIG_WS2812_WIDGET_FADE_STEP_MS > 0,
	     "CONFIG_WS2812_WIDGET_FADE_STEP_MS must be greater than zero");
BUILD_ASSERT(WS2812_NUM_PIXELS > 0 && WS2812_NUM_PIXELS <= 255,
	     "chain-length must be the number of LEDs on THIS half (1..255)");

/* -------------------------------------------------------------------------
Persistent layer configuration
Old working logic preserved:
layer 2 -> right half cyan
layer 3 -> left half cyan
English persistent layers:
layer 7 -> English symbols persistent, cyan on both halves
layer 8 -> English numbers persistent, left half cyan only when latched
------------------------------------------------------------------------- */
#define KP_MODE_LAYER                 1
#define SYMB_LAYER                    2
#define NUMB_LAYER                    3
#define NUMB_NOLIGHT_LAYER            4
#define SYMB_ENG_LAYER                7
#define NUMB_ENG_NOLIGHT_LAYER        8
#define SYMB_ENG_NOLIGHT_LAYER        9
#define NAV2_LAYER                    13
#define GAMING1_LAYER                 16
#define SPEEDTYPE_LAYER               19

#define PERSISTENT_LAYER_LEFT         NUMB_LAYER
#define PERSISTENT_LAYER_RIGHT        SYMB_LAYER
#define PERSISTENT_LAYER_LEFT_ENG     NUMB_ENG_NOLIGHT_LAYER
#define PERSISTENT_LAYER_RIGHT_ENG    SYMB_ENG_LAYER
#define PERSISTENT_LAYER_COLOR        0x00FFFF

/* CORNE_RIGHT_LAYER_SNAPSHOT_V9: two actual right cyan layer IDs. */
#define CORNE_RIGHT_LAYER_MASK (BIT(PERSISTENT_LAYER_RIGHT) | BIT(PERSISTENT_LAYER_RIGHT_ENG))
#define CORNE_SNAPSHOT_TAG 0xC9000000U
#define CORNE_SNAPSHOT_RGB_VALID BIT(9)
#define CORNE_SNAPSHOT_RGB_ON BIT(8)
#define CORNE_SNAPSHOT_SEQUENCE_MASK 0x3FFFU

/*
Automatic white/red layer-change flashes.
Only these layers produce normal ON/OFF flashes:
1  KP_MODE
13 NAV2
16 GAMING1
19 SPEEDTYPE
Cyan persistent layers 2, 3, 7, 8 do NOT flash. They only hold static color.
LEFTHAND layer 20 is not here because keymap explicitly calls
&ws2812_lsync 1/0 for it.
*/
#define WS2812_AUTOMATIC_TOGGLE_LAYER_MASK                                             \
	(BIT(KP_MODE_LAYER) |                                                             \
	 BIT(NAV2_LAYER) |                                                                \
	 BIT(GAMING1_LAYER) |                                                             \
	 BIT(SPEEDTYPE_LAYER))

/*
 * Service hold behaviors temporarily hide a higher automatic layer and expose
 * a lower working layer. Those internal swaps must not produce the normal
 * white/red layer-toggle confirmation.
 *
 * Pair only the transitions that actually exist in the keymap:
 *   SPEEDTYPE -> SYMB_ENG_NOLIGHT_LAYER
 *   SPEEDTYPE -> NUMB_ENG_NOLIGHT_LAYER
 *   GAMING1   -> NUMB_NOLIGHT_LAYER
 *
 * Direct toggles of SPEEDTYPE/GAMING1 and all KP_MODE/NAV2 changes keep their
 * normal indications.
 */
#define WS2812_SILENT_TRANSITION_PAIR_WINDOW_MS 50U

#define WS2812_WIDGET_LAYER_COLOR_MANUAL_ORANGE 0xFF4500

/* The central only forwards persistent layers that are drawn on the other half. */
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#if WS2812_HALF_IS_LEFT
static const uint8_t __maybe_unused persistent_sync_layers[] = {
	PERSISTENT_LAYER_RIGHT,
	PERSISTENT_LAYER_RIGHT_ENG,
};
#else
static const uint8_t __maybe_unused persistent_sync_layers[] = {
	PERSISTENT_LAYER_LEFT,
	PERSISTENT_LAYER_LEFT_ENG,
};
#endif
#else
static const uint8_t __maybe_unused persistent_sync_layers[] = {
	PERSISTENT_LAYER_LEFT,
	PERSISTENT_LAYER_RIGHT,
	PERSISTENT_LAYER_LEFT_ENG,
	PERSISTENT_LAYER_RIGHT_ENG,
};
#endif

/* -------------------------------------------------------------------------
Layer 8 latched/momentary detection for the LEFT half.
Layer 8 is used in two ways:
latched by combo / &tog NUMB_ENG_NOLIGHT_LAYER
momentary by holding keys that switch to layer 8
Left half must glow cyan only in the latched case.
Current keymap momentary sources for layer 8:
position 13 - left outer key in row 2 on layer 7:
            &bspc_to_layer_ht NUMB_ENG_NOLIGHT_LAYER FSLH
position 27 - right outer key in row 2 on layer 7:
            &bspc_to_layer_ht NUMB_ENG_NOLIGHT_LAYER BSLH
position 46 - right thumb digits key on layers 1/7:
            &thumb_num_sym_fn NUMB_ENG_NOLIGHT_LAYER 0
------------------------------------------------------------------------- */
#if WS2812_HALF_IS_LEFT
static const uint8_t eng_numb_momentary_positions[] = {13, 27, 46};
static bool eng_numb_layer_on;
static bool eng_numb_momentary;
static volatile uint8_t eng_numb_momentary_key_count;

static bool eng_numb_is_momentary_position(uint8_t position) {
	for (size_t i = 0; i < ARRAY_SIZE(eng_numb_momentary_positions); i++) {
		if (eng_numb_momentary_positions[i] == position) {
			return true;
		}
	}
	return false;
}

static void update_eng_numb_cyan(void) {
	ws2812_set_persistent_layer_active(
		PERSISTENT_LAYER_LEFT_ENG,
		eng_numb_layer_on && !eng_numb_momentary);
}
#endif

/* -------------------------------------------------------------------------
Caps Lock indicator
Old working widget configuration preserved:
LEFT half LEDs 0..1
electric purple 0x8000FF
------------------------------------------------------------------------- */
#if WS2812_HALF_IS_LEFT
#define CAPS_INDICATOR_START 0
#define CAPS_INDICATOR_COUNT 2
#define CAPS_INDICATOR_COLOR 0x8000FF
#define HID_LED_CAPS_LOCK_BIT BIT(1)

static bool caps_lock_active;
#endif

/* Automatic layer-OFF indication is deliberately delayed slightly longer than
the keymap macro's 20 ms step. This gives reset_l0_green_flash time to call
&ws2812_wdg 0 and cancel/suppress the red OFF flash deterministically.
Automatic layer-ON indication is also delayed enough for reset_kp_mode_green_flash
to suppress the white ON flash when switching to layer 1 by the four-key combo.
*/
#define RESET_MANUAL_SUPPRESS_MS 250U
#define AUTO_LAYER_OFF_MIN_DELAY_MS 80U
#define AUTO_LAYER_ON_MIN_DELAY_MS 80U

/* -------------------------------------------------------------------------
Types/state
------------------------------------------------------------------------- */
enum indicator_kind {
	INDICATOR_KIND_MANUAL_LAYER,
	INDICATOR_KIND_LAYER_ON,
	INDICATOR_KIND_LAYER_OFF,
	INDICATOR_KIND_BATTERY_MANUAL,
	INDICATOR_KIND_BATTERY_CRITICAL,
	INDICATOR_KIND_CONNECTIVITY,
};

struct indicator_request {
	enum indicator_kind kind;
	struct led_rgb color;
	uint16_t fade_in_ms;
	uint16_t hold_ms;
	uint16_t fade_out_ms;
	uint16_t gap_ms;
	uint8_t repeat_count;
	uint32_t queued_ms;
	atomic_val_t display_epoch;
};

#define MAX_PERSISTENT_LAYERS 6

struct persistent_layer_config {
	uint8_t layer;
	struct led_rgb color;
	uint8_t start_pixel;
	uint8_t num_pixels;
	bool configured;
};

static const struct device *const led_strip = DEVICE_DT_GET(WS2812_STRIP_NODE);
static struct led_rgb pixels[WS2812_NUM_PIXELS];
static struct led_rgb output_pixels[WS2812_NUM_PIXELS];
static struct persistent_layer_config persistent_layers[MAX_PERSISTENT_LAYERS];
/* The layer states keep updating while this is false; only their cyan rendering is hidden. */
static bool persistent_layer_cyan_enabled = true;
static atomic_t widget_brightness_percent = ATOMIC_INIT(WS2812_WIDGET_BRIGHTNESS_DEFAULT);
#if IS_ENABLED(CONFIG_SETTINGS)
static uint8_t saved_widget_brightness = WS2812_WIDGET_BRIGHTNESS_DEFAULT;
#endif
static bool initialized;
static bool widget_enabled = IS_ENABLED(CONFIG_WS2812_WIDGET_ENABLED_ON_START);
static atomic_t activity_active = ATOMIC_INIT(1);
/* CORNE_WIDGET_DEMAND_V14: common atomic idle clock and queue epoch. */
static atomic_t display_activity_ms;
static atomic_t display_epoch;
#define CORNE_INDICATOR_MAX_AGE_MS 5000U
static uint32_t display_elapsed_ms(void) {
    return k_uptime_get_32() - (uint32_t)atomic_get(&display_activity_ms);
}
static int64_t last_layer_indication_ms;

/* One local widget owner covers both transient and static indications.
 * The RGB manager remembers the CURRENT user RGB setting independently. */
static bool widget_owns_strip;
static atomic_t pending_persistent_layers = ATOMIC_INIT(0);

/* Serializes all direct writes to the LED strip and all state transitions that
acquire/release normal underglow rendering. */
K_MUTEX_DEFINE(ws2812_lighting_mutex);

/* IMPORTANT: the animation thread holds ws2812_lighting_mutex for the whole
blink. Everything that runs in ZMK's event/work context (key press listener,
layer listener, Caps listener, behaviors) must therefore NEVER wait on that
mutex, otherwise the whole keyboard stalls until the animation is over.
Such callers only record the new state and call ws2812_request_static_sync().
If the strip is busy, the running animation is aborted and the state is applied
by whoever releases the mutex (see ws2812_lighting_unlock()). */
static atomic_t static_sync_pending = ATOMIC_INIT(0);
static atomic_t animation_abort = ATOMIC_INIT(0);
K_SEM_DEFINE(animation_abort_sem, 0, 1);

static void idle_work_handler(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(idle_work, idle_work_handler);

static bool idle_timer_enabled = IS_ENABLED(CONFIG_WS2812_IDLE_TIMER);
static atomic_t idle_display_off = ATOMIC_INIT(0);
static atomic_t idle_reconcile_pending = ATOMIC_INIT(0);
static bool display_is_idle(void) { return atomic_get(&idle_display_off) != 0; }
static void refresh_battery_reminder(void);
static uint32_t idle_timeout_minutes = CONFIG_WS2812_IDLE_TIMEOUT_MINUTES;
static bool display_idle_due(void) {
    return idle_timer_enabled && display_elapsed_ms() >= idle_timeout_minutes * 60000U;
}

K_MSGQ_DEFINE(indicator_msgq, sizeof(struct indicator_request), 12, 4);

/* -------------------------------------------------------------------------
Pixel helpers
------------------------------------------------------------------------- */
static struct led_rgb hex_to_rgb(uint32_t hex_color) {
	return (struct led_rgb){
		.r = (hex_color >> 16) & 0xFF,
		.g = (hex_color >> 8) & 0xFF,
		.b = hex_color & 0xFF,
	};
}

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
