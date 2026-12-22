#!/usr/bin/env python3
"""Actual V14 function bodies with host hardware/API mocks, not target tests."""
from test_v12_host import P, run_c


def between(src, start, end):
    a = src.index(start)
    return src[a:src.index(end, a)]


def rail_test():
    s = (P/'ext_power_generic.c').read_text()
    run_c(r'''
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <assert.h>
#define CONFIG_PM_DEVICE 1
#define ARG_UNUSED(x) ((void)(x))
#define LOG_ERR(...) ((void)0)
#define GPIO_OUTPUT_INACTIVE 0
struct device {void *data; const void *config;};
struct gpio_dt_spec {int pin;};
struct k_spinlock {int unused;};
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *l){return 0;}
static void k_spin_unlock(struct k_spinlock *l,int k){}
static int64_t fake_ms;
static int64_t k_uptime_get(void){return fake_ms;}
static struct {uint32_t DIR,OUT;} regs;
#define NRF_P0 (&regs)
static bool transitioning=false;
bool corne_activity_sleep_transition(void){return transitioning;}
static int writes_on,writes_off,fail_gpio,ignore_gpio;
static int gpio_pin_set_dt(const struct gpio_dt_spec *g,int v){
    if(v) writes_on++; else writes_off++;
    if(fail_gpio) return -EIO;
    if(!ignore_gpio) {if(v) regs.OUT|=1u<<g->pin; else regs.OUT&=~(1u<<g->pin);}
    return 0;
}
static int gpio_pin_configure_dt(const struct gpio_dt_spec *g,int flags){regs.DIR|=1u<<g->pin; return gpio_pin_set_dt(g,0);}
enum pm_device_action {PM_DEVICE_ACTION_SUSPEND,PM_DEVICE_ACTION_RESUME,OTHER};
''' + between(s,'struct ext_power_generic_config {','BUILD_ASSERT(') + r'''
int main(void){
    const struct gpio_dt_spec pin={13};
    const struct ext_power_generic_config cfg={&pin,1};
    struct ext_power_generic_data d={0}; struct device dev={&d,&cfg};
    regs.OUT=1u<<13;
    assert(ext_power_generic_init(&dev)==0); assert(writes_on==0); assert(ext_power_generic_get(&dev)==0);
    assert(ext_power_generic_enable(&dev)==-EPERM); assert(ext_power_generic_disable(&dev)==-EPERM);
    assert(corne_ext_power_set_rgb(&dev,true)==0); assert(ext_power_generic_get(&dev)==1);
    assert(corne_ext_power_generation(&dev)==1);
    fake_ms=2500;
    assert(ext_power_generic_pm_action(&dev,PM_DEVICE_ACTION_SUSPEND)==0);
    assert(ext_power_generic_get(&dev)==0); assert(corne_ext_power_set_rgb(&dev,true)==-EBUSY);
    assert(d.rail_total_ms==2500);fake_ms=10000;
    assert(ext_power_generic_pm_action(&dev,PM_DEVICE_ACTION_RESUME)==0); assert(writes_on==1);
    transitioning=true; assert(corne_ext_power_set_rgb(&dev,true)==-EBUSY); transitioning=false;
    assert(corne_ext_power_set_rgb(&dev,true)==0);
    ignore_gpio=1; assert(corne_ext_power_set_rgb(&dev,false)==-EIO); ignore_gpio=0;
    fail_gpio=1; assert(corne_ext_power_set_rgb(&dev,false)==-EIO); fail_gpio=0;
    assert(corne_ext_power_set_rgb(&dev,false)==0);
    assert(d.rail_total_ms==2500);
    regs.DIR=0; assert(ext_power_generic_get(&dev)==-EIO);
    return 0;
}
''','V14 rail: boot OFF, raw API blocked, suspend/resume OFF, GPIO errors, generation')


def demand_test(right):
    s=(P/'rgb_underglow.c').read_text()
    run_c(r'''
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
#define IS_ENABLED(x) (x)
#define CONFIG_SHIELD_EYELASH_CORNE_RIGHT ROLE
#define CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN 0
#define CONFIG_WS2812_WIDGET_EXT_POWER_STARTUP_DELAY_MS 20
#define DT_PROP_OR(a,b,c) 50
#define MAX(a,b) ((a)>(b)?(a):(b))
#define K_MSEC(x) (x)
#define K_FOREVER 0
#define K_NO_WAIT 0
#define LOG_WRN(...) ((void)0)
#define ARG_UNUSED(x) ((void)(x))
#define STRIP_NUM_PIXELS 21
#define DEVICE_DT_GET(x) (&bus)
#define ZMK_ACTIVITY_SLEEP 2
#define ZMK_ACTIVITY_ACTIVE 0
struct device {int unused;};
static struct device bus,strip,power;
static const struct device *led_strip=&strip,*ext_power=&power;
struct led_rgb {uint8_t r,g,b;};
static struct led_rgb pixels[21],smoothed_pixels[21];

static struct {bool on; unsigned current_effect; struct {int b;} color;} state;
static bool manager_started,display_idle,overlay_suspended,renderer_running,normal_frame_valid,smoothed_pixels_initialized;
static bool transition,rail,bus_active,transition_during_wait;
static int activity=ZMK_ACTIVITY_ACTIVE;
static int fail_on,fail_off,fail_suspend,fail_resume,fail_read,fail_frame;
static int ons,offs,writes,waits,resumes,suspends,sequence,last_on,last_wait,last_resume;
static int rgb_rail_mutex,underglow_tick;
struct k_work {int unused;};
#define K_WORK_DELAYABLE_DEFINE(n,h) static int n
static void k_mutex_lock(int *m,int t){}
static void k_mutex_unlock(int *m){}
static int k_work_cancel_delayable(int *w){return 0;}
static int k_work_reschedule(int *w,int t){return 0;}
static void k_timer_start(int *w,int a,int b){}
static void k_timer_stop(int *w){}
static bool corne_activity_sleep_transition(void){return transition;}
static int zmk_activity_get_state(void){return activity;}
enum pm_device_action {PM_DEVICE_ACTION_SUSPEND, PM_DEVICE_ACTION_RESUME};
enum pm_device_state {PM_DEVICE_STATE_ACTIVE,PM_DEVICE_STATE_SUSPENDED};
static int pm_device_action_run(const struct device *d,enum pm_device_action a){
 if(a==PM_DEVICE_ACTION_RESUME){resumes++;last_resume=++sequence;if(fail_resume)return -EIO;if(bus_active)return -EALREADY;bus_active=true;}
 else{suspends++;if(fail_suspend)return -EIO;if(!bus_active)return -EALREADY;bus_active=false;}return 0;
}
static int pm_device_state_get(const struct device *d,enum pm_device_state *s){*s=bus_active?PM_DEVICE_STATE_ACTIVE:PM_DEVICE_STATE_SUSPENDED;return 0;}
static int ext_power_get(const struct device *d){return fail_read?-EIO:rail;}
static int corne_ext_power_set_rgb(const struct device *d,bool on){
 if(on){ons++;last_on=++sequence;if(fail_on||transition)return -EIO;}
 else{offs++;if(fail_off)return -EIO;}
 rail=on;return 0;
}
static int led_strip_update_rgb(const struct device *d,struct led_rgb *p,size_t n){assert(rail&&bus_active);writes++;return fail_frame?-EIO:0;}
static void k_sleep(int ms){assert(ms==50);assert(rail);waits++;last_wait=++sequence;if(transition_during_wait)transition=true;}
#define BIT(i) (1u<<(i))
void corne_caps_rgb_changed(void){}
static void corne_render_columns(void){for(unsigned i=0;i<6;i++)pixels[i]=(struct led_rgb){10,20,30};}
static int corne_columns_get(unsigned key,int32_t *v){v[0]=v[1]=v[2]=0;return 0;}
''' .replace('ROLE',str(int(right))) + (P.parent/'dya/v34/column_engine.h').read_text().replace('#pragma once','') + "\nstatic struct corne_led_fade column_accumulator[6];\n" + between(s,'static bool rgb_brightness_is_zero','static int eyelash_flush_smoothed_frame')+between(s,'static bool rgb_display_allowed_locked','\n#if IS_ENABLED(CONFIG_SETTINGS)')+r'''
int main(void){
 assert(rgb_reconcile_locked()==0&&ons==0);
 manager_started=true;assert(rgb_reconcile_locked()==0&&!rail&&!bus_active&&ons==0);
 assert(corne_rgb_widget_write(pixels,21)==-EBUSY&&ons==0);
 for(int i=0;i<1000;i++){activity=ZMK_ACTIVITY_ACTIVE;assert(rgb_reconcile_locked()==0&&!rail&&!bus_active&&ons==0);activity=1;assert(rgb_reconcile_locked()==0&&!rail&&ons==0);display_idle=true;assert(rgb_reconcile_locked()==0&&!rail);display_idle=false;assert(rgb_reconcile_locked()==0&&!rail&&ons==0);}
 activity=ZMK_ACTIVITY_ACTIVE;
 state.on=true;state.color.b=0;assert(rgb_reconcile_locked()==0&&!rail);
 state.color.b=20;assert(rgb_reconcile_locked()==0&&rail&&bus_active&&renderer_running);
 assert(last_on<last_wait&&last_wait<last_resume&&waits==1);
 assert(rgb_reconcile_locked()==0&&ons==1&&waits==1);
 overlay_suspended=true;assert(rgb_reconcile_locked()==0&&rail&&ons==1&&!renderer_running);
 struct led_rgb frame[21]={{255,0,0},{0,255,0}};bool bg=false;
 assert(!corne_rgb_widget_caps_write(frame,21,3,&bg)&&bg);
 assert(frame[0].r==255&&frame[1].g==255&&frame[2].r==10&&frame[2].g==20&&frame[5].b==30);
 assert(frame[6].r==0&&ons==1&&!renderer_running);
 state.on=false;memset(frame,0,sizeof(frame));frame[0].r=255;
 assert(!corne_rgb_widget_caps_write(frame,21,1,&bg)&&!bg&&frame[0].r==255&&frame[2].r==0);
 state.on=true;

 overlay_suspended=false;assert(rgb_reconcile_locked()==0&&rail&&ons==1&&renderer_running);
 overlay_suspended=true;state.on=false;assert(rgb_reconcile_locked()==0&&rail&&ons==1);
 overlay_suspended=false;assert(rgb_reconcile_locked()==0&&!rail&&ons==1);
 state.on=true;assert(rgb_reconcile_locked()==0&&rail&&ons==2);
 state.on=false;assert(rgb_reconcile_locked()==0&&!rail&&!bus_active&&!renderer_running);
 overlay_suspended=true;assert(rgb_reconcile_locked()==0&&rail&&bus_active&&!renderer_running);
 assert(corne_rgb_widget_write(pixels,21)==0);
 display_idle=true;assert(rgb_reconcile_locked()==0&&!rail&&!bus_active);
 assert(corne_rgb_widget_write(pixels,21)==-EBUSY);
 display_idle=false;overlay_suspended=false;assert(rgb_reconcile_locked()==0&&!rail);
 transition_during_wait=true;state.on=true;assert(rgb_reconcile_locked()==-EBUSY&&!rail&&!bus_active);
 transition=false;transition_during_wait=false;fail_resume=1;assert(rgb_reconcile_locked()==-EIO&&!rail);fail_resume=0;
 assert(rgb_reconcile_locked()==0&&rail&&bus_active);
 fail_frame=1;state.on=false;assert(rgb_reconcile_locked()==0&&!rail&&!bus_active);fail_frame=0;
 state.on=true;assert(rgb_reconcile_locked()==0&&rail);
 fail_suspend=1;state.on=false;assert(rgb_reconcile_locked()==-EIO&&!rail);fail_suspend=0;
 int prev=ons;corne_off_retry_handler(NULL);assert(ons==prev&&!rail&&!bus_active);
 state.on=true;assert(rgb_reconcile_locked()==0&&rail);
 fail_off=1;state.on=false;assert(rgb_reconcile_locked()==-EIO&&rail&&corne_off_retry_remaining==3);
 fail_off=0;state.on=true;prev=ons;corne_off_retry_handler(NULL);assert(ons==prev);
 state.on=false;assert(rgb_reconcile_locked()==0&&!rail&&!bus_active);
 fail_read=1;state.on=true;assert(rgb_reconcile_locked()==-EIO&&!rail);fail_read=0;
 fail_on=1;assert(rgb_reconcile_locked()==-EIO&&!rail);fail_on=0;
 return 0;
}
''', 'V14 demand arbiter, OFF-only retry and failures: '+('right' if right else 'left'))


def widget_test():
    s=(P/'ws2812_widget.c').read_text()
    run_c(r'''
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#define IS_ENABLED(x) (x)
#define CONFIG_WS2812_WIDGET_AUTO_DISABLE_AFTER_INACTIVITY 1
#define CONFIG_WS2812_WIDGET_INACTIVITY_DISABLE_MS 900000
#define CONFIG_ZMK_BATTERY_REPORTING 1
#define CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL 10
#define CORNE_INDICATOR_MAX_AGE_MS 5000
#define ZMK_ACTIVITY_ACTIVE 0
#define ZMK_ACTIVITY_IDLE 1
#define ZMK_ACTIVITY_SLEEP 2
#define K_NO_WAIT 0
#define LOG_WRN(...) ((void)0)
static bool initialized=true,widget_enabled=true,idle=false,transition=false,usb=false;
static int activity_active=1,display_epoch=1,activity=0,pct=8,notes,puts;
static uint32_t now=10000,elapsed=1000;
static int atomic_get(int *a){return *a;}
static bool display_is_idle(void){return idle;}
static uint32_t display_elapsed_ms(void){return elapsed;}
static bool corne_activity_sleep_transition(void){return transition;}
static int zmk_activity_get_state(void){return activity;}
static bool ws2812_usb_vbus_present(void){return usb;}
static int corne_battery_read_percent(void){return pct;}
static uint32_t k_uptime_get_32(void){return now;}
static void ws2812_note_activity(void){notes++;}
enum {INDICATOR_KIND_LAYER_ON,INDICATOR_KIND_MANUAL_LAYER,INDICATOR_KIND_BATTERY_MANUAL,INDICATOR_KIND_CONNECTIVITY,INDICATOR_KIND_BATTERY_CRITICAL};
struct indicator_request {int kind;uint32_t queued_ms;int display_epoch;};
static int indicator_msgq;
static struct indicator_request queued;
static int k_msgq_put(int *q,struct indicator_request *r,int timeout){puts++;queued=*r;return 0;}
''' + between(s,'static bool periodic_indication_allowed','/* Desired blanking')+between(s,'static bool critical_warning_allowed','static bool animation_should_abort')+between(s,'static bool indicator_request_current','static void execute_indicator_request')+between(s,'static void enqueue_indicator','/* -------------------------------------------------------------------------')+r'''
int main(void){
 struct indicator_request r={.kind=INDICATOR_KIND_LAYER_ON};
 enqueue_indicator(r,false);assert(puts==1&&notes==0&&indicator_request_current(&queued));
 now+=5001;assert(!indicator_request_current(&queued));
 enqueue_indicator(r,false);display_epoch++;assert(!indicator_request_current(&queued));
 idle=true;enqueue_indicator(r,false);assert(puts==2&&notes==0);idle=false;
 r.kind=INDICATOR_KIND_MANUAL_LAYER;enqueue_indicator(r,false);assert(notes==1&&puts==3);
 activity=ZMK_ACTIVITY_IDLE;enqueue_indicator(r,false);assert(notes==1);
 activity=ZMK_ACTIVITY_ACTIVE;transition=true;int old=puts;enqueue_indicator(r,false);assert(puts==old);transition=false;
 r.kind=INDICATOR_KIND_BATTERY_CRITICAL;enqueue_indicator(r,true);assert(indicator_request_current(&queued));
 usb=true;assert(!indicator_request_current(&queued));usb=false;pct=11;assert(!indicator_request_current(&queued));
 pct=8;elapsed=900001;assert(!indicator_request_current(&queued));
 return 0;
}
''','V14 widget: freshness, epoch, no automatic activity, idle/sleep/USB guards')


if __name__=='__main__':
    rail_test()
    demand_test(False)
    demand_test(True)
    widget_test()
