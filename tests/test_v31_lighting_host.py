#!/usr/bin/env python3
"""V31: actual Caps source tested with a small Zephyr API stand-in."""
from pathlib import Path
import tempfile, subprocess, unittest, sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v28_2 import patch_widget
from install_v21_extended import extend_widget
from install_v22 import flash_widget

class ColumnLightingTests(unittest.TestCase):
 def test_caps_both_roles(self):
  harness=r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
#include <sys/types.h>
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL ROLE
#define IS_ENABLED(x) (x)
#define BIT(n) (1u<<(n))
#define ARG_UNUSED(x) (void)(x)
#define WS2812_NUM_PIXELS 21
#define ZMK_ACTIVITY_ACTIVE 0
#define ZMK_ACTIVITY_SLEEP 2
#define K_MSEC(x) (x)
#define K_FOREVER 0
struct led_rgb {uint8_t r,g,b;};
struct k_spinlock {int dummy;};
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *l){(void)l;return 0;}
static void k_spin_unlock(struct k_spinlock*l,int k){(void)l;(void)k;}
typedef int atomic_val_t;
typedef int atomic_t;
static int atomic_get(atomic_t *a){return *a;}
static int atomic_set(atomic_t *a,int v){int old=*a;*a=v;return old;}
static bool atomic_cas(atomic_t *a,int old,int v){if(*a!=old)return false;*a=v;return true;}
#define K_MUTEX_DEFINE(x) int x
static void k_mutex_lock(int*m,int timeout){(void)timeout;assert(!*m);*m=1;}
static void k_mutex_unlock(int*m){assert(*m);*m=0;}
struct k_work{void(*handler)(struct k_work*);};
#define K_WORK_DEFINE(n,f) struct k_work n={f}
#define K_WORK_DELAYABLE_DEFINE(n,f) struct k_work n={f}
static int scheduled,redraws;
static int k_work_reschedule(struct k_work*w,int ms){(void)w;assert(ms==80);scheduled++;return 0;}
static int k_work_submit(struct k_work*w){w->handler(w);return 0;}
static bool initialized=true,idle,transition,caps_lock_active;
static atomic_t activity_active=1;
static int activity;
static uint32_t clock_ms;
static uint8_t caps_render_mask,caps_render_brightness;
static struct led_rgb pixels[WS2812_NUM_PIXELS];
static bool display_is_idle(void){return idle;}
static bool corne_activity_sleep_transition(void){return transition;}
static int zmk_activity_get_state(void){return activity;}
static uint32_t k_uptime_get_32(void){return clock_ms;}
static int64_t k_uptime_get(void){return clock_ms;}
static struct led_rgb hex_to_rgb(uint32_t c){return (struct led_rgb){c>>16,c>>8,c};}
static void ws2812_request_static_sync(bool interrupt){(void)interrupt;redraws++;}
typedef ssize_t (*settings_read_cb)(void *,void *,size_t);
#define SETTINGS_STATIC_HANDLER_DEFINE(a,b,c,d,e,f) static void *a=(void*)d
static int disk_writes,fail_write,send_count;
static uint8_t disk[8];static uint32_t last_param,last_color;
static int settings_save_one(const char *key,const void *data,size_t n){
 assert(!strcmp(key,"corne_caps/profile")&&n==8);disk_writes++;
 if(fail_write)return -EIO;
 memcpy(disk,data,n);return 0;
}
struct zmk_behavior_binding{const char *behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event{uint32_t position;int64_t timestamp;};
#define DEVICE_DT_NAME(x) "lsync"
#define DT_NODELABEL(x) 0
static int zmk_split_central_invoke_behavior(int source,struct zmk_behavior_binding*b,struct zmk_behavior_binding_event e,bool pressed){
 (void)source;(void)e;assert(pressed);last_param=b->param1;last_color=b->param2;send_count++;return 0;
}
void corne_right_layers_resync(void){}
#include "caps_columns.inc"
int main(void){
 struct corne_caps_config d=corne_caps_defaults();
 assert(sizeof(d)==8&&corne_caps_valid(d)&&d.left==3&&d.right==0);
 assert(corne_caps_level(0,4,0)==100);
 assert(corne_caps_level(1,0,0)==15&&corne_caps_level(1,0,800)==100);
 assert(corne_caps_level(2,0,499)==100&&corne_caps_level(2,0,500)==0);
 assert(corne_caps_level(3,0,0)==100&&corne_caps_level(3,1,0)<100);
 assert(corne_caps_newer(0,4095)&&!corne_caps_newer(4095,0));
 assert(corne_caps_wire_valid(corne_caps_wire(127,100,3,4095),0xffffff));
 assert(!corne_caps_wire_valid(corne_caps_wire(1,101,0,1),0xffffff));
#if ROLE
 int32_t v[]={5,64,0x123456,70,1},out[5];
 assert(!corne_caps_get(out)&&out[0]==3&&out[2]==0x8000ff);
 caps_lock_active=true;
 assert(!corne_caps_set(v)&&disk_writes==1);
 assert(!corne_caps_set(v)&&disk_writes==1);
 assert(!corne_caps_get(out)&&!memcmp(v,out,sizeof(v)));
 assert(corne_caps_visible());
 clock_ms=800;corne_caps_draw();
 assert(caps_render_mask==5&&caps_render_brightness==70&&scheduled==1);
 for(int i=0;i<21;i++)assert(pixels[i].r==((i%7==0||i%7==2)?0x12:0));
 corne_caps_resync();
 assert(send_count==1&&(last_param&127)==64&&last_color==0x123456);
 fail_write=1;v[2]=0xabcdef;assert(corne_caps_set(v)==-EIO);
 assert(!corne_caps_get(out)&&out[2]==0x123456);fail_write=0;
 transition=true;assert(corne_caps_set(v)==-EBUSY);
 assert(!corne_caps_reset());assert(!corne_caps_get(out)&&out[0]==3&&out[1]==0);
#else
 corne_caps_receive(corne_caps_wire(64,70,3,4095),0x123456);
 assert(corne_caps_visible()&&redraws==1);
 corne_caps_draw();assert(caps_render_mask==64&&scheduled==1);
 corne_caps_receive(corne_caps_wire(1,70,0,4094),0xffffff);
 assert(caps_view.mask==64);
 corne_caps_receive(corne_caps_wire(0,70,0,0),0x123456);
 assert(!corne_caps_visible());corne_caps_disconnect();
 assert(!atomic_get(&caps_rx_seq));
 corne_caps_receive(corne_caps_wire(3,70,1,1),0xabcdef);
 assert(corne_caps_visible());
#endif
 int before=redraws;idle=true;caps_animation_work_fn(NULL);assert(redraws==before);
 idle=false;activity=ZMK_ACTIVITY_SLEEP;caps_animation_work_fn(NULL);assert(redraws==before);
 return 0;
}
"""
  with tempfile.TemporaryDirectory() as d:
   p=Path(d)
   (p/'corne_caps_columns.h').write_bytes((ROOT/'dya/v31/caps_columns.h').read_bytes())
   (p/'caps_columns.inc').write_bytes((ROOT/'dya/v31/caps_columns.inc').read_bytes())
   (p/'check.c').write_text(harness)
   for role in (0,1):
    subprocess.run(['cc','-std=c11','-DROLE='+str(role),str(p/'check.c'),'-o',str(p/'check')],check=True)
    subprocess.run([str(p/'check')],check=True)
 def test_real_renderer_and_composed_widget(self):
  effects=(ROOT/'firmware/rgb/10_effects.inc').read_text()
  self.assertIn('corne_column_color_mode(state.current_effect',effects)
  self.assertNotIn('i < STRIP_NUM_PIXELS',effects)
  rgb=(ROOT/'firmware/rgb/20_renderer_and_rail.inc').read_text()
  self.assertIn('corne_render_columns();',rgb)
  self.assertIn('pixels[i]=(struct led_rgb){0,0,0};',effects)
  for role in ('left','right'):
   s=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),role)
   self.assertIn('#include "corne_caps_columns.inc"',s)
   self.assertIn('pixels[request->test_pixel]=(struct led_rgb){.r=48,.g=48,.b=48};',s)
   self.assertIn('animation_sleep(700u)',s)
   self.assertIn('corne_caps_draw();',s)
  rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
  for op in (58,59,60):self.assertIn(f'case {op}:',rpc)
  self.assertIn('rc=corne_caps_reset();if(rc)goto end;',rpc)
if __name__=='__main__':unittest.main()
