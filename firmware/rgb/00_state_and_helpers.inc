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

/* V34: hardware test confirms six independently visible addresses.
 * Keep the 21-slot transfer capacity for the raw developer diagnostic. */
#define EYELASH_LOGICAL_COLUMNS 6
BUILD_ASSERT(CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN <= CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX,
             "Invalid RGB brightness range");
BUILD_ASSERT(STRIP_NUM_PIXELS >= EYELASH_LOGICAL_COLUMNS,"Need six LED addresses");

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
    UNDERGLOW_EFFECT_CHECKER_SWITCH,
    UNDERGLOW_EFFECT_STEP_CHASE,
    UNDERGLOW_EFFECT_SIGNAL_PAIRS,
    UNDERGLOW_EFFECT_NUMBER
};

/*
 * Cycling order is intentionally independent from the numeric IDs above.
 * This keeps old saved effect IDs valid while making RGB_EFF/RGB_EFR feel
 * logically grouped: base/color -> ambient -> motion -> particles/themes.
 */
static const uint8_t eyelash_effect_cycle_order[] = {0,4,10,26,1,2,16,12,17,18,20,21,33,35,3,5,6,7,8,9,11,22,23,24,25,27,32,36,13,14,19,28,29,30,31,34,15,37,38,39};

struct rgb_underglow_state {
    struct zmk_led_hsb color;
    uint8_t animation_speed;
    uint8_t current_effect;
    uint16_t animation_step;
    bool on;
};

static const struct device *led_strip;

static struct led_rgb pixels[STRIP_NUM_PIXELS];

/* Target frame, independent LED brightness ramp, then wire RGB. Rise/fall are
 * selected independently for each effect; the persisted RGB state is unchanged. */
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

#define CORNE_COLUMN_COUNT 6u
#define CORNE_COLUMN_EFFECTS 40u
static inline int cc_divi(int a,int b){return a / b;}
static inline int cc_absint(int a){return a<0?-a:a;}
static inline int cc_maxint(int a,int b){return a>b?a:b;}
static inline int cc_clamp(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static inline int cc_modint(int a,int b){return ((a%b)+b)%b;}
static inline int cc_triangle(int p){p=cc_modint(p,65536); return cc_divi((p<32768?p:65536-p)*1000,32768);}
static inline int cc_ease(int x){x=cc_clamp(x,0,1000); return cc_divi(x*x*(3000-2*x),1000000);}
static inline int cc_wave(int p){return cc_ease(cc_triangle(p));}
static inline int cc_peak(int x,int center,int width){return cc_ease(cc_clamp(1000-cc_divi(cc_absint(x-center)*1000,width),0,1000));}
static inline int cc_hashint(int n,int c,int seed){int x=cc_modint(n*173+c*337+seed*911,8191); return cc_modint(x*x+193*x+17,1001);}
static inline int cc_noise(int p,int c,int seed){p=cc_modint(p,65536); int n=cc_divi(p,8192); int f=cc_ease(cc_divi((p%8192)*1000,8192)); int a=cc_hashint(n,c,seed); int b=cc_hashint((n+1)%8,c,seed); return cc_divi(a*(1000-f)+b*f,1000);}
static inline int cc_trail(int c,int p,int offset,int width){int d=cc_modint(p+offset-c*10923,65536); return d>=width?0:cc_ease(1000-cc_divi(d*1000,width));}
static inline int cc_hsv(int h,int s,int b){h=cc_modint(h,360); s=cc_clamp(s,0,100); b=cc_clamp(b,0,100); int v=cc_divi(b*255+50,100); int chroma=cc_divi(v*s+50,100); int x=cc_divi(chroma*(60-cc_absint(h%120-60))+30,60); int m=v-chroma; int r=0; int g=0; int blue=0; int sector=cc_divi(h,60); if(sector==0){r=chroma;g=x;}else if(sector==1){r=x;g=chroma;}else if(sector==2){g=chroma;blue=x;}else if(sector==3){g=x;blue=chroma;}else if(sector==4){r=x;blue=chroma;}else{r=chroma;blue=x;} return ((r+m)<<16)|((g+m)<<8)|(blue+m);}
static inline int cc_paint(int h,int s,int b,int level){int rgb=cc_hsv(h,s,100); int scale=cc_clamp(b,0,100)*cc_clamp(level,0,1000);
 return (cc_divi(((rgb>>16)&255)*scale+50000,100000)<<16)|
        (cc_divi(((rgb>>8)&255)*scale+50000,100000)<<8)|
        cc_divi((rgb&255)*scale+50000,100000);}
static inline int cc_gate_paint(int h,int s,int b,int level,int threshold,int hard){return cc_paint(h,s,b,hard?(level>=threshold?1000:0):level);}
static inline uint32_t corne_column_color_mode(unsigned effect,int h,int s,int b,int p,int c,int hard){
 switch(effect){
 case 0: return cc_hsv(h,s,b);
 case 1: return cc_gate_paint(h,s,b,80+cc_divi(920*cc_wave(p),1000),540,hard);
 case 2: return cc_hsv(h+cc_divi(360*p,65536),s,b);
 case 3: return cc_hsv(h+60*c+cc_divi(360*p,65536),s,b);
 case 4: return cc_hsv(h+60*c,s,b);
 case 5: return cc_gate_paint(h+cc_divi(360*p,65536)+c*45,s,b,250+cc_divi(750*cc_wave(p-c*10923),1000),625,hard);
 case 6: return cc_gate_paint(h,s,b,100+cc_divi(900*cc_peak(c*1000,cc_divi(5000*cc_triangle(p),1000),1700),1000),550,hard);
 case 7: return cc_gate_paint(h,s,b,70+cc_divi(930*cc_peak(cc_absint(2*c-5)*500,cc_divi(6000*p,65536)-1750,1450),1000),535,hard);
 case 8: return cc_gate_paint(h,s,b,cc_divi(1000*cc_trail(c,p,4000,28000),1000),500,hard);
 case 9: return cc_gate_paint(h,s,b,100+cc_divi(900*cc_wave(p-c*10923),1000),550,hard);
 case 10: return cc_hsv(h+120*(c%2),s,b);
 case 11: return cc_hsv(h+cc_divi(120*cc_wave(p+c*6500),1000)-60,s,b);
 case 12: return cc_gate_paint(h+cc_divi(130*cc_wave(p+c*8100),1000)-65,s,b,220+cc_divi(780*cc_wave(p*2-c*5900),1000),610,hard);
 case 13: return cc_gate_paint(h+cc_divi(50*cc_noise(p,c,41),1000),cc_divi(s*80,100),b,140+cc_divi(860*cc_peak(cc_noise(p,c,43),1000,200),1000),570,hard);
 case 14: return cc_gate_paint(h-160+cc_divi(48*cc_noise(p,c,47),1000),s,b,400+cc_divi(600*cc_noise(p,c,49),1000),700,hard);
 case 15: return cc_gate_paint(h+120*(c%2),s,b,cc_hashint(cc_divi(p,8192),c,97)%3==0?1000:0,500,hard);
 case 16: return cc_gate_paint(h+cc_divi(80*cc_wave(p+c*7000),1000),cc_divi(s*45,100),b,620+cc_divi(380*cc_wave(p*2+c*3800),1000),810,hard);
 case 17: return cc_gate_paint(h+195+cc_divi(45*cc_wave(p+c*4900),1000)-160,s,b,180+cc_divi(820*cc_wave(p-c*7200),1000),590,hard);
 case 18: return cc_gate_paint(h-160+cc_divi(65*c,5)+cc_divi(28*cc_wave(p),1000),s,b,700+cc_divi(300*cc_wave(p+c*2500),1000),850,hard);
 case 19: return cc_gate_paint(h-160+cc_divi(25*cc_wave(p+c*9000),1000),s,b,180+cc_divi(820*cc_wave(p-c*6000)*cc_wave(p+c*4000),1000000),380,hard);
 case 20: return cc_gate_paint(h-160+90+cc_divi(55*cc_noise(p,c,13),1000),s,b,210+cc_divi(790*cc_noise(p,c,19),1000),605,hard);
 case 21: return cc_gate_paint(h+cc_divi(160*cc_wave(p*2+c*8500),1000),s,b,cc_divi(cc_wave(p+c*11000)+cc_wave(p*3-c*6000),2),500,hard);
 case 22: return cc_gate_paint(h+cc_divi(75*cc_trail(c,p,0,44000),1000),s,b,cc_trail(c,p,0,44000),500,hard);
 case 23: return cc_gate_paint(h+cc_divi(160*cc_trail(5-c,p,15000,18000),1000),s,b,cc_maxint(cc_trail(c,p,0,18000),cc_trail(5-c,p,15000,18000)),500,hard);
 case 24: return cc_gate_paint(h+90*(c>=3?1:0),s,b,80+cc_divi(920*cc_peak((c%3)*1000,cc_divi(2000*cc_triangle(p),1000),900),1000),540,hard);
 case 25: return cc_gate_paint(h,s,b,80+cc_divi(920*cc_peak((5-cc_absint(2*c-5))*500,cc_divi(6000*p,65536)-1750,1300),1000),540,hard);
 case 26: return cc_paint(h,s,b,1000-140*cc_absint(2*c-5));
 case 27: return cc_gate_paint(h+cc_divi(50*cc_wave(p*2-cc_absint(2*c-5)*7200),1000),s,b,cc_divi(cc_wave(p*2-cc_absint(2*c-5)*7200)*cc_wave(p),1000),250,hard);
 case 28: return cc_gate_paint(h+20*c,cc_divi(s*60,100),b,80+cc_divi(920*cc_wave(p*2+c*c*7300)*cc_wave(p+c*13300),1000000),310,hard);
 case 29: return cc_gate_paint(h-160+65+cc_divi(35*cc_wave(p+c*9200),1000),s,b,60+cc_divi(940*cc_peak(c*1000,cc_divi(5000*cc_wave(p),1000),1050)*cc_wave(p*3),1000000),280,hard);
 case 30: return cc_gate_paint(h-160+25+cc_divi(13*cc_noise(p,0,67),1000),s,b,620+cc_divi(380*cc_noise(p,0,69),1000),810,hard);
 case 31: return cc_gate_paint(h-160+cc_divi(24*cc_noise(p,c,73),1000),s,b,90+cc_divi(910*cc_noise(p,c,79)*cc_noise(p,c,83),1000000),320,hard);
 case 32: return cc_gate_paint(h-160+190+cc_divi(25*cc_noise(p,c,37),1000),s,b,80+cc_divi(920*cc_peak(c*1000,cc_divi(8200*p,65536)-1600,1300)*cc_noise(p,c,39),1000000),300,hard);
 case 33: return cc_gate_paint(h+85+cc_divi(110*cc_wave(p+c*9200),1000),s,b,180+cc_divi(600*cc_wave(p-c*7300)+220*cc_noise(p,c,71),1000),590,hard);
 case 34: return cc_gate_paint(h+cc_divi(35*cc_wave(p+c*6100),1000),cc_divi(s*35,100),b,450+cc_divi(550*cc_peak(cc_wave(p*3-c*9700),1000,350),1000),725,hard);
 case 35: return cc_gate_paint(h-160+100+cc_divi(100*cc_wave(p*3-c*12000),1000),s,b,100+cc_divi(900*cc_wave(p+c*10500)*cc_wave(p*2+c*2100),1000000),325,hard);
 case 36: return cc_gate_paint(h,s,b,cc_divi(cc_wave(p-c*10923)*cc_wave(p-c*10923),1000),350,hard);
 case 37: return cc_paint(h+180*((c+cc_divi(p,16384))%2),s,b,1000);
 case 38: return cc_gate_paint(h,s,b,c==cc_divi(p*6,65536)?1000:0,500,hard);
 case 39: return cc_gate_paint(h+120*cc_divi(c,2),s,b,cc_divi(c,2)==cc_divi(p*3,65536)?1000:0,500,hard);
 default: return cc_hsv(h,s,b);
 }
}
static inline uint32_t corne_column_color(unsigned effect,int h,int s,int b,int p,int c){return corne_column_color_mode(effect,h,s,b,p,c,0);}
static inline uint16_t corne_column_slew(uint16_t current,unsigned target,unsigned rise,unsigned fall){
 int desired=(int)target*256;int d=desired-current;
 unsigned ms=d>=0?rise:fall;
 if(!ms)return desired;
 int step=(255*256*25+ms-1)/ms;
 if(d>step)d=step;else if(d< -step)d= -step;
 return current+d;
}

/* V35: each address follows its own target. A proportional step makes
 * rise/fall duration meaningful even at low RGB brightness. The parameter
 * is the approximate settling time (95%), not a full-scale 255 ramp.
 * No float, heap or blocking; a 25 ms frame is the minimum transition. */
static inline uint16_t corne_column_envelope(uint16_t current,unsigned target,unsigned rise,unsigned fall){
 int desired=(int)target*256,delta=desired-(int)current;
 unsigned ms=delta>=0?rise:fall;
 unsigned distance=delta>=0?(unsigned)delta:(unsigned)-delta;
 if(ms<=25u||distance<=128u)return (uint16_t)desired;
 unsigned step=(distance*75u+ms+49u)/(ms+50u);
 if(step>=distance)return (uint16_t)desired;
 return (uint16_t)((int)current+(delta>=0?(int)step:-(int)step));
}
/* V39: independent brightness envelope, not RGB channel interpolation.
 * The source waveform supplies on/off targets. Color is retained while
 * fading out; a hue change at equal brightness never restarts the ramp.
 * One tick = 25 ms. Duration is rounded up to the next rendered frame. */
struct corne_led_fade {
 uint16_t level,start,target,elapsed,duration;
 uint8_t r,g,b,peak;
};
static inline uint32_t corne_led_fade_tick(struct corne_led_fade *f,uint32_t rgb,unsigned rise,unsigned fall){
 unsigned r=(rgb>>16)&255u,g=(rgb>>8)&255u,b=rgb&255u;
 unsigned peak=r>g?r:g; if(b>peak)peak=b;
 unsigned desired=peak*256u;
 if(peak){f->r=r;f->g=g;f->b=b;f->peak=peak;}
 unsigned ms=desired>=f->level?rise:fall;
 if(desired!=f->target||(f->level!=desired&&ms!=f->duration)){
  f->start=f->level;f->target=desired;f->elapsed=0;f->duration=ms;
 }
 if(!ms||f->level==desired){f->level=desired;}
 else{
  unsigned elapsed=f->elapsed+25u;
  if(elapsed>=f->duration){f->level=desired;f->elapsed=f->duration;}
  else{f->elapsed=elapsed;f->level=(uint16_t)((int32_t)f->start+((int32_t)f->target-(int32_t)f->start)*(int32_t)elapsed/(int32_t)f->duration);}
 }
 if(!f->peak||!f->level)return 0;
 unsigned denom=(unsigned)f->peak*256u;
 return ((uint32_t)cc_clamp((f->r*(uint32_t)f->level+denom/2u)/denom,0,255)<<16)|
        ((uint32_t)cc_clamp((f->g*(uint32_t)f->level+denom/2u)/denom,0,255)<<8)|
        (uint32_t)cc_clamp((f->b*(uint32_t)f->level+denom/2u)/denom,0,255);
}
static inline unsigned corne_column_phase_step(unsigned speed){
 static const uint16_t steps[]={96,160,256,416,640};
 return steps[speed>=1&&speed<=5?speed-1:2];
}

#include "corne_columns.h"
static struct corne_led_fade column_accumulator[6];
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

static void eyelash_update_smoothed_frame(void) {
    if (!smoothed_pixels_initialized) {
        for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
            smoothed_pixels[i] = (struct led_rgb){r : 0, g : 0, b : 0};
        }
        smoothed_pixels_initialized = true;
    }

    int32_t fade[3];corne_columns_get(state.current_effect,fade);
    for(unsigned i=0;i<6;i++){
        uint32_t target=((uint32_t)pixels[i].r<<16)|((uint32_t)pixels[i].g<<8)|pixels[i].b;
        uint32_t rgb=corne_led_fade_tick(&column_accumulator[i],target,fade[0],fade[1]);
        smoothed_pixels[i]=(struct led_rgb){.r=rgb>>16,.g=rgb>>8,.b=rgb};
    }
    for(unsigned i=6;i<STRIP_NUM_PIXELS;i++)smoothed_pixels[i]=(struct led_rgb){0,0,0};

}
static int eyelash_flush_smoothed_frame(void) {
    eyelash_update_smoothed_frame();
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

