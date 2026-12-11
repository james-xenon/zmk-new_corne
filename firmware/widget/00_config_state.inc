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

