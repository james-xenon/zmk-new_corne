#!/usr/bin/env python3
"""Manual LED diagnostics in ACTIVE, IDLE, and display timeout."""
from pathlib import Path
import sys, tempfile, subprocess, unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v28_2 import patch_widget
from install_v21_extended import extend_widget
from install_v22 import flash_widget

class ManualLedTest(unittest.TestCase):
 def test_real_worker_and_admission(self):
  for role in ('left','right'):
   src=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),role)
   worker=src[src.index('static bool corne_led_test_allowed(void) {'):src.index('static void execute_indicator_request(',src.index('static bool corne_led_test_allowed(void) {'))]
   admission=src[src.index('int corne_led_test_request(unsigned pixel){'):src.index('#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)',src.index('int corne_led_test_request(unsigned pixel){'))]
   harness=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stddef.h>
#define WS2812_NUM_PIXELS 21
#define CORNE_INDICATOR_MAX_AGE_MS 5000U
#define ZMK_ACTIVITY_ACTIVE 0
#define ZMK_ACTIVITY_IDLE 1
#define ZMK_ACTIVITY_SLEEP 2
#define INDICATOR_KIND_LED_TEST 9
#define K_FOREVER 0
#define K_NO_WAIT 0
#define LOG_WRN(...) ((void)0)
struct led_rgb{uint8_t r,g,b;};
struct indicator_request{int kind;unsigned test_pixel,repeat_count;uint32_t queued_ms,display_epoch;};
static bool initialized=true,ready=true,transition,idle,manager_idle,owned,fail_lease,fail_wake,fail_frame,sleep_on_wake;
static int state,display_epoch=7,animation_abort,animation_abort_sem,ws2812_lighting_mutex,indicator_msgq,idle_reconcile_pending;
static uint32_t now=100;
static const void*led_strip;
static int frames,holds,wakes,blanks,restores,releases,queued,expected;
static int queue_rc;
static struct indicator_request pending;
static struct led_rgb pixels[21];
static bool device_is_ready(const void *p){(void)p;return ready;}
static bool corne_activity_sleep_transition(void){return transition;}
static int zmk_activity_get_state(void){return state;}
static uint32_t k_uptime_get_32(void){return now;}
static int atomic_get(int *x){return *x;}
static void atomic_set(int *x,int n){*x=n;}
static void k_sem_reset(int *s){*s=0;}
static void k_mutex_lock(int *m,int unused){(void)unused;assert(!*m);*m=1;}
static void ws2812_lighting_unlock(void){assert(ws2812_lighting_mutex);ws2812_lighting_mutex=0;}
static bool display_is_idle(void){return idle;}
static bool acquire_widget_strip_locked(void){assert(ws2812_lighting_mutex);if(fail_lease)return false;owned=true;return true;}
static int zmk_rgb_underglow_widget_set_idle(bool off){
 assert(ws2812_lighting_mutex);
 if(off){blanks++;manager_idle=true;return 0;}
 wakes++;assert(owned);manager_idle=false;
 if(sleep_on_wake){state=ZMK_ACTIVITY_SLEEP;transition=true;}
 return fail_wake?-EIO:0;
}
static bool animation_should_abort(void){return animation_abort||transition||state==ZMK_ACTIVITY_SLEEP;}
static void buffer_fill(struct led_rgb c){for(unsigned i=0;i<21;i++)pixels[i]=c;}
static int corne_rgb_widget_write(struct led_rgb *frame,size_t count){
 assert(owned&&!manager_idle&&!transition&&state!=ZMK_ACTIVITY_SLEEP);
 assert(count==21);
 for(int i=0;i<21;i++)assert(frame[i].r==(i==expected?48:0)&&frame[i].g==frame[i].r&&frame[i].b==frame[i].r);
 frames++;return fail_frame?-EIO:0;
}
static bool animation_sleep(unsigned ms){assert(ms==700);holds++;return false;}
static int release_widget_strip_locked(void){assert(ws2812_lighting_mutex);owned=false;releases++;return 0;}
static int sync_static_lighting_locked(void){assert(ws2812_lighting_mutex);restores++;owned=false;return 0;}
static int k_msgq_put(int *q,const struct indicator_request *r,int wait){(void)q;assert(wait==K_NO_WAIT);pending=*r;queued++;return queue_rc;}
"""
   main=r"""
static void reset(void){
 initialized=ready=true;transition=idle=manager_idle=owned=fail_lease=fail_wake=fail_frame=sleep_on_wake=false;
 state=ZMK_ACTIVITY_ACTIVE;display_epoch=7;animation_abort=0;now=100;queue_rc=0;
 frames=holds=wakes=blanks=restores=releases=queued=0;idle_reconcile_pending=0;
}
static void request(unsigned address){
 expected=(int)address;assert(corne_led_test_request(address)==0);
 execute_led_test_request(&pending);
 assert(ws2812_lighting_mutex==0);
}
int main(void){
 /* Every independent address, with ordinary RGB both allowed and blanked. */
 for(int activity=0;activity<=1;activity++)for(int off=0;off<=1;off++)for(unsigned a=0;a<21;a++){
  reset();state=activity;idle=manager_idle=off;
  request(a);assert(frames==1&&holds==1);
  assert(wakes==off&&blanks==off&&restores==!off&&releases==off);
  assert(idle==off&&manager_idle==off&&!owned&&state==activity);
 }
 reset();state=ZMK_ACTIVITY_SLEEP;assert(corne_led_test_request(0)==-EBUSY&&!queued);
 reset();transition=true;assert(corne_led_test_request(0)==-EBUSY&&!queued);
 reset();ready=false;assert(corne_led_test_request(0)==-EAGAIN&&!queued);
 reset();assert(corne_led_test_request(21)==-ERANGE&&!queued);
 reset();queue_rc=-ENOMSG;assert(corne_led_test_request(0)==-ENOMSG);
 reset();assert(!corne_led_test_request(0));display_epoch++;execute_led_test_request(&pending);assert(!frames&&!wakes);
 reset();assert(!corne_led_test_request(0));now+=5001;execute_led_test_request(&pending);assert(!frames&&!wakes);
 reset();idle=manager_idle=true;fail_lease=true;request(0);assert(!frames&&!wakes&&!owned);
 reset();idle=manager_idle=true;fail_wake=true;request(0);assert(!frames&&wakes==1&&blanks==1&&releases==1&&manager_idle&&!owned);
 reset();idle=manager_idle=true;fail_frame=true;request(20);assert(frames==1&&!holds&&blanks==1&&manager_idle&&!owned);
 reset();idle=manager_idle=true;sleep_on_wake=true;request(0);assert(!frames&&!holds&&blanks==1&&manager_idle&&!owned);
 return 0;
}
"""
   with tempfile.TemporaryDirectory() as d:
    p=Path(d);(p/'diag.c').write_text(harness+worker+admission+main)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(p/'diag.c'),'-o',str(p/'diag')],check=True)
    subprocess.run([str(p/'diag')],check=True)
 def test_rpc_and_existing_sleep_guard(self):
  rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
  self.assertIn('q.op==59||q.op==62||q.op==60||q.op==63||q.op==66;\n    enum zmk_activity_state',rpc)
  self.assertIn('corne_activity_sleep_transition()))',rpc)
  rgb=(ROOT/'patches/rgb_underglow.c').read_text()
  self.assertIn('!corne_activity_sleep_transition()',rgb)
  self.assertIn('rc = led_strip_update_rgb(led_strip, frame, count);',rgb)
if __name__=='__main__':unittest.main()
