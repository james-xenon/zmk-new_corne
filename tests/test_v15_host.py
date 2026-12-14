#!/usr/bin/env python3
"""Compile V15 persistence and running-indicator bodies with host API mocks.
These tests do not replace target compilation or physical current tests."""
from test_v12_host import P, run_c
from test_v14_host import between


def rgb_persistence_test():
    s=(P/'rgb_underglow.c').read_text()
    run_c(r'''
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#define IS_ENABLED(x) (x)
#define CONFIG_SETTINGS 1
#define K_FOREVER 0
#define ARG_UNUSED(x) ((void)(x))
#define LOG_WRN(...) ((void)0)
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
#define UNDERGLOW_EFFECT_NUMBER 37
#define UNDERGLOW_EFFECT_SOLID 0
struct zmk_led_hsb {uint16_t h;uint8_t s,b;};
''' + between(s,'struct rgb_underglow_state {','static const struct device *led_strip;') + r'''
static struct rgb_underglow_state state,saved_rgb_preference,disk;
static int rgb_rail_mutex,locks,writes,fail_save,cancels,short_read;
#define K_MUTEX_DEFINE(n) static int n
static int *held_save_lock;
struct k_work {int unused;};struct k_work_delayable {int unused;};
typedef int (*settings_read_cb)(void *,void *,size_t);
static void k_mutex_lock(int *m,int t){(void)t;assert(!*m);*m=1;locks++;if(m!=&rgb_rail_mutex)held_save_lock=m;}
static void k_mutex_unlock(int *m){assert(*m&&locks>0);*m=0;locks--;if(m==held_save_lock)held_save_lock=NULL;}
static int k_work_cancel_delayable(struct k_work_delayable *w){cancels++;return 0;}
static int rgb_reconcile_locked(void){assert(locks==1);return 0;}
static int settings_name_steq(const char *a,const char *b,const char **next){*next=NULL;return strcmp(a,b)==0;}
static int settings_save_one(const char *key,const void *p,size_t n){
 assert(locks==1&&held_save_lock&&*held_save_lock&&!rgb_rail_mutex&&strcmp(key,"rgb/underglow/state")==0&&n==sizeof(disk));
 writes++;if(fail_save)return -EIO;memcpy(&disk,p,n);return 0;
}
static int read_disk(void *arg,void *out,size_t n){memcpy(out,&disk,n);return short_read?(int)n-1:(int)n;}
''' + between(s,'static int rgb_settings_set','static int zmk_rgb_underglow_init') .replace('\n#endif\n\n/* CORNE_RGB_PERSIST_V15','\n\n/* CORNE_RGB_PERSIST_V15',1) + r'''
int main(void){
 state=(struct rgb_underglow_state){.on=false,.color={160,100,50},.animation_speed=1,.current_effect=3};
 saved_rgb_preference=state;
 assert(corne_rgb_flush_settings()==0&&writes==0&&cancels==1);
 state.animation_step=1234;assert(corne_rgb_flush_settings()==0&&writes==0);
 state.on=true;state.color.b=80;state.current_effect=15;state.animation_speed=3;
 assert(corne_rgb_flush_settings()==0&&writes==1&&disk.on&&disk.color.b==80&&disk.current_effect==15&&disk.animation_speed==3&&disk.animation_step==0);
 assert(state.animation_step==1234);zmk_rgb_underglow_save_state_work(NULL);assert(writes==1);
 state.on=false;fail_save=1;assert(corne_rgb_flush_settings()==-EIO&&writes==2&&disk.on&&saved_rgb_preference.on);
 fail_save=0;assert(corne_rgb_flush_settings()==0&&writes==3&&!disk.on&&!saved_rgb_preference.on);
 memset(&state,0,sizeof(state));memset(&saved_rgb_preference,0,sizeof(saved_rgb_preference));
 assert(rgb_settings_set("state",sizeof(disk),read_disk,NULL)==0);
 assert(!state.on&&state.color.b==80&&state.animation_speed==3&&state.current_effect==15);
 assert(corne_rgb_flush_settings()==0&&writes==3);
 disk.on=true;short_read=1;assert(rgb_settings_set("state",sizeof(disk),read_disk,NULL)==-EIO&&!state.on);
 assert(rgb_settings_set("state",sizeof(disk)-1,read_disk,NULL)==-EINVAL);
 short_read=0;disk.current_effect=255;assert(rgb_settings_set("state",sizeof(disk),read_disk,NULL)==0&&state.current_effect==0);
 assert(corne_rgb_flush_settings()==0&&writes==4&&disk.current_effect==0);
 assert(!locks);return 0;
}
''','V15 RGB persistence: no unchanged writes, phase ignored, early flush, failure retry, reload, short read')


def brightness_test():
    s=(P/'ws2812_widget.c').read_text()
    run_c(r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#define IS_ENABLED(x) (x)
#define CONFIG_SETTINGS 1
#define CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE 10000
#define WS2812_WIDGET_BRIGHTNESS_MIN 10
#define WS2812_WIDGET_BRIGHTNESS_MAX 100
#define WS2812_WIDGET_BRIGHTNESS_DEFAULT 50
#define WS2812_WIDGET_BRIGHTNESS_STEP 10
#define CLAMP(x,a,b) ((x)<(a)?(a):((x)>(b)?(b):(x)))
#define K_MSEC(x) (x)
#define ARG_UNUSED(x) ((void)(x))
#define LOG_WRN(...) ((void)0)
#define LOG_INF(...) ((void)0)
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
struct k_work {int unused;};
#define K_WORK_DELAYABLE_DEFINE(n,h) static int n
#define K_MUTEX_DEFINE(n) static int n
#define K_FOREVER 0
static void k_mutex_lock(int *m,int t){(void)t;assert(!*m);*m=1;}
static void k_mutex_unlock(int *m){assert(*m);*m=0;}
static int widget_brightness_percent=50;static uint8_t saved_widget_brightness=50,disk=50;
static int writes,cancels,schedules,fail_save,transition,irq_depth,redraws,short_read;
static int atomic_get(int *a){return *a;}
static int atomic_set(int *a,int v){int old=*a;*a=v;return old;}
static unsigned int irq_lock(void){assert(!irq_depth);irq_depth=1;return 0;}
static void irq_unlock(unsigned int k){assert(irq_depth);irq_depth=0;}
static bool corne_activity_sleep_transition(void){return transition;}
static void ws2812_request_static_sync(bool abort){assert(!irq_depth);redraws++;}
static int k_work_cancel_delayable(int *w){cancels++;return 0;}
static int k_work_reschedule(int *w,int t){assert(t==10000);schedules++;return 1;}
typedef int (*settings_read_cb)(void *,void *,size_t);
static int settings_save_one(const char *key,const void *p,size_t n){
 assert(!irq_depth&&strcmp(key,"ws2812_widget/brightness")==0&&n==1);
 writes++;if(fail_save)return -EIO;memcpy(&disk,p,n);return 0;
}
static int read_disk(void *arg,void *out,size_t n){memcpy(out,&disk,n);return short_read?0:(int)n;}
''' + between(s,'static uint8_t clamp_widget_brightness','/* -------------------------------------------------------------------------\nNormal underglow') + r'''
int main(void){
 assert(corne_widget_flush_settings()==0&&!writes);
 ws2812_set_widget_brightness(50);assert(!schedules&&!redraws);
 ws2812_set_widget_brightness(80);assert(schedules==1&&redraws==1&&ws2812_get_widget_brightness()==80&&!writes);
 transition=1;ws2812_set_widget_brightness(20);assert(ws2812_get_widget_brightness()==80);
 assert(corne_widget_flush_settings()==0&&disk==80&&writes==1);
 save_widget_brightness_work_handler(NULL);assert(writes==1);
 transition=0;ws2812_set_widget_brightness(90);fail_save=1;
 assert(corne_widget_flush_settings()==-EIO&&disk==80&&saved_widget_brightness==80);
 fail_save=0;assert(corne_widget_flush_settings()==0&&disk==90&&writes==3);
 widget_brightness_percent=50;saved_widget_brightness=50;
 assert(ws2812_widget_settings_set("brightness",1,read_disk,NULL)==0&&ws2812_get_widget_brightness()==90);
 assert(corne_widget_flush_settings()==0&&writes==3);
 disk=10;short_read=1;assert(ws2812_widget_settings_set("brightness",1,read_disk,NULL)==-EIO&&ws2812_get_widget_brightness()==90);
 assert(ws2812_widget_settings_set("brightness",4,read_disk,NULL)==-EINVAL);
 short_read=0;disk=0;assert(ws2812_widget_settings_set("brightness",1,read_disk,NULL)==0&&ws2812_get_widget_brightness()==10);
 assert(corne_widget_flush_settings()==0&&disk==10);
 int previous_schedules=schedules;int previous_writes=writes;
 corne_widget_set_brightness_deferred(70);
 assert(ws2812_get_widget_brightness()==70&&schedules==previous_schedules&&writes==previous_writes);
 assert(corne_widget_flush_settings()==0&&disk==70&&writes==previous_writes+1);
 return 0;
}
''','V15 brightness: unchanged writes skipped, sleep gate, retry, byte-compatible reload')


def critical_test():
    s=(P/'ws2812_widget.c').read_text()
    run_c(r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <assert.h>
#include <errno.h>
#define IS_ENABLED(x) (x)
#define CONFIG_ZMK_BATTERY_REPORTING 1
#define CONFIG_WS2812_WIDGET_AUTO_DISABLE_AFTER_INACTIVITY 1
#define CONFIG_WS2812_WIDGET_INACTIVITY_DISABLE_MS 900000
#define CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL 15
#define CONFIG_WS2812_WIDGET_FADE_STEP_MS 10
#define CORNE_INDICATOR_MAX_AGE_MS 5000
#define ZMK_ACTIVITY_ACTIVE 0
#define ZMK_ACTIVITY_IDLE 1
#define ZMK_ACTIVITY_SLEEP 2
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define K_MSEC(x) (x)
#define K_FOREVER 0
static bool initialized=true,widget_enabled=true,idle,transition,usb,rail,normal_rgb,static_owner;
typedef int atomic_val_t;
static int activity_active=1,display_epoch=1,activity=ZMK_ACTIVITY_ACTIVE,pct=10;
static int animation_abort,animation_abort_sem,ws2812_lighting_mutex,static_sync_pending;
static int locks,ons,offs,red_frames,black_frames,waits,syncs;
static uint32_t now,cancel_at,deadline_miss,elapsed;
static int cancel_kind;
static int atomic_get(int *a){return *a;}
static int atomic_set(int *a,int v){int old=*a;*a=v;return old;}
static bool atomic_cas(int *a,int from,int to){if(*a!=from)return false;*a=to;return true;}
static bool display_is_idle(void){return idle;}
static uint32_t display_elapsed_ms(void){return elapsed;}
static bool corne_activity_sleep_transition(void){return transition;}
static int zmk_activity_get_state(void){return activity;}
static bool ws2812_usb_vbus_present(void){return usb;}
static int corne_battery_read_percent(void){return pct;}
static uint32_t k_uptime_get_32(void){return now;}
static void advance(uint32_t ms){now+=ms;if(cancel_at&&now>=cancel_at){
 if(cancel_kind==1)usb=true;else if(cancel_kind==2)pct=16;else if(cancel_kind==3)activity=ZMK_ACTIVITY_IDLE;else if(cancel_kind==4)transition=true;else animation_abort=1;
 deadline_miss=now-cancel_at;cancel_at=0;
}}
static int k_sem_take(int *sem,uint32_t ms){waits++;advance(ms);return -EAGAIN;}
static void k_sem_reset(int *sem){}
static void k_mutex_lock(int *m,int t){assert(!locks);locks++;}
static void ws2812_lighting_unlock(void){assert(locks);locks--;}
struct led_rgb {uint8_t r,g,b;};
static struct led_rgb scale_rgb(struct led_rgb c,uint16_t a,uint16_t b){return (struct led_rgb){c.r*a/b,c.g*a/b,c.b*a/b};}
static bool acquire_widget_strip_locked(void){assert(locks);if(!rail){ons++;rail=true;advance(50);}return true;}
static int sync_static_lighting_locked(void){assert(locks);syncs++;if(!normal_rgb&&!static_owner&&rail){rail=false;offs++;}return 0;}
static int set_all_pixels(struct led_rgb c){assert(locks&&rail);if(c.r||c.g||c.b){red_frames++;}else black_frames++;return 0;}
''' + between(s,'enum indicator_kind {','\n#define MAX_PERSISTENT_LAYERS') + between(s,'static uint16_t fade_step_count','/* Desired blanking') + between(s,'static bool indicator_request_current','static void enqueue_indicator') + r'''
static void reset(void){
 idle=transition=usb=rail=normal_rgb=static_owner=false;activity=0;activity_active=1; pct=10;display_epoch=1;
 animation_abort=static_sync_pending=locks=ons=offs=red_frames=black_frames=waits=syncs=0;
 now=elapsed=cancel_at=deadline_miss=0;cancel_kind=1;critical_animation_running=false;
}
static struct indicator_request warning(void){return (struct indicator_request){.kind=INDICATOR_KIND_BATTERY_CRITICAL,.color={255,0,0},.fade_in_ms=250,.hold_ms=500,.fade_out_ms=250,.gap_ms=500,.repeat_count=3,.queued_ms=0,.display_epoch=1};}
int main(void){
 struct indicator_request r=warning();reset();usb=true;execute_indicator_request(&r);assert(!ons&&!red_frames&&!rail);
 reset();cancel_at=25;execute_indicator_request(&r);assert(ons==1&&offs==1&&!rail&&!red_frames); // during 50ms rail start
 reset();execute_indicator_request(&r);assert(ons==1&&offs==1&&!rail&&red_frames>100&&now>=4000&&!critical_animation_running);
 int full_frames=red_frames;
 uint32_t phases[]={105,400,850,1300,1900,2800}; // fade in, hold, fade out, gap, next repetitions
 for(unsigned i=0;i<sizeof(phases)/sizeof(phases[0]);i++){
  reset();cancel_at=phases[i];execute_indicator_request(&r);assert(usb&&!rail&&ons==1&&offs==1&&red_frames<full_frames&&black_frames>0);
  assert(deadline_miss<=20&&now<=phases[i]+20&&!critical_animation_running&&!locks);
 }
 for(int kind=2;kind<=5;kind++){reset();cancel_kind=kind;cancel_at=400;execute_indicator_request(&r);assert(!rail&&offs==1&&red_frames<full_frames&&deadline_miss<=20);}
 reset();normal_rgb=true;rail=true;cancel_at=400;execute_indicator_request(&r);assert(rail&&!ons&&!offs&&usb&&syncs==1);
 reset();static_owner=true;rail=true;cancel_at=400;execute_indicator_request(&r);assert(rail&&!ons&&!offs&&usb&&syncs==1);
 reset();r.kind=INDICATOR_KIND_MANUAL_LAYER;cancel_at=400;execute_indicator_request(&r);assert(usb&&red_frames==full_frames&&offs==1); // USB must not cancel ordinary flashes
 reset();r=warning();now=5001;execute_indicator_request(&r);assert(!ons&&!rail);
 return 0;
}
''','V15 running critical warning: startup, all phases, USB/SOC/idle/sleep/abort, RGB/static restore, ordinary flashes')


if __name__=='__main__':
    rgb_persistence_test();brightness_test();critical_test()
