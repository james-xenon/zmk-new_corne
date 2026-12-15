#!/usr/bin/env python3
"""V33 raw patterns, target completion, and read-only peer page."""
from pathlib import Path
import tempfile,subprocess,unittest,sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v28_2 import patch_widget
from install_v21_extended import extend_widget
from install_v22 import flash_widget

class DiagnosticTests(unittest.TestCase):
 def test_actual_worker(self):
  harness=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#define BIT(n) (1u<<(n))
#define IS_ENABLED(x) (x)
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL ROLE
#define WS2812_NUM_PIXELS 21
#define CORNE_INDICATOR_MAX_AGE_MS 5000u
#define INDICATOR_KIND_LED_PATTERN 10
#define K_FOREVER 0
#define K_NO_WAIT 0
struct indicator_request{
 unsigned kind,diag_palette,diag_mode,diag_token,repeat_count;
 uint32_t diag_mask,queued_ms,display_epoch;
};
struct led_rgb{uint8_t r,g,b;};
struct k_spinlock {int unused;};
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *k){(void)k;return 0;}
static void k_spin_unlock(struct k_spinlock *k,int v){(void)k;(void)v;}
static uint32_t now=100;
static int ws2812_lighting_mutex,animation_abort,animation_abort_sem,display_epoch=7,indicator_msgq,idle_reconcile_pending;
static bool allowed=true,idle,manager_idle,owned,fail_lease,fail_wake,fail_frame,abort_hold;
static int queue_rc,frames,holds,gaps,wakes,blanks,releases,restores;
static size_t counts[4];
static struct led_rgb seen[4][21],pixels[21];
static struct indicator_request pending;
static uint32_t k_uptime_get_32(void){return now;}
static int atomic_get(int *x){return *x;}
static void atomic_set(int *x,int v){*x=v;}
static void k_sem_reset(int *s){*s=0;}
static void k_mutex_lock(int*m,int wait){(void)wait;assert(!*m);*m=1;}
static void ws2812_lighting_unlock(void){assert(ws2812_lighting_mutex);ws2812_lighting_mutex=0;}
static bool corne_led_test_allowed(void){return allowed;}
static bool animation_should_abort(void){return animation_abort!=0;}
static bool display_is_idle(void){return idle;}
static bool acquire_widget_strip_locked(void){if(fail_lease)return false;owned=true;return true;}
static int zmk_rgb_underglow_widget_set_idle(bool off){
 if(off){blanks++;manager_idle=true;return 0;}wakes++;manager_idle=false;return fail_wake?-EIO:0;
}
static void buffer_fill(struct led_rgb c){for(unsigned i=0;i<21;i++)pixels[i]=c;}
static struct led_rgb hex_to_rgb(uint32_t v){return (struct led_rgb){v>>16,v>>8,v};}
static int corne_rgb_widget_write(struct led_rgb *v,size_t n){
 assert(owned&&!manager_idle&&allowed);assert(frames<4);counts[frames]=n;memcpy(seen[frames++],v,n*sizeof(*v));
 return fail_frame?-EIO:0;
}
static bool animation_sleep(unsigned ms){if(ms==5){gaps++;return false;}assert(ms==1000);holds++;return abort_hold;}
static int release_widget_strip_locked(void){releases++;owned=false;return 0;}
static int sync_static_lighting_locked(void){restores++;owned=false;return 0;}
static int k_msgq_put(int*q,const struct indicator_request*r,int wait){(void)q;(void)wait;pending=*r;return queue_rc;}
#if ROLE
struct zmk_behavior_binding{const char *behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event{int position;int64_t timestamp;};
#define DEVICE_DT_NAME(x) "lsync"
#define DT_NODELABEL(x) 0
static int64_t k_uptime_get(void){return now;}
static uint32_t remote_param,remote_mask;
static int zmk_split_central_invoke_behavior(int source,struct zmk_behavior_binding*b,struct zmk_behavior_binding_event e,bool pressed){
 (void)source;(void)e;assert(pressed);remote_param=b->param1;remote_mask=b->param2;return 0;
}
#endif
#include "diag_patterns.inc"
static void reset(void){
 memset(&diag_status,0,sizeof(diag_status));memset(seen,0,sizeof(seen));
 allowed=true;idle=manager_idle=owned=fail_lease=fail_wake=fail_frame=abort_hold=false;
 display_epoch=7;now=100;queue_rc=frames=holds=gaps=wakes=blanks=releases=restores=0;
}
static void check(unsigned mode,uint32_t mask,unsigned palette){
 uint32_t param=corne_diag_pack(palette,mode,101);int32_t st[4];
 assert(!corne_diag_submit(param,mask));corne_diag_status(st);assert(st[0]==101&&st[1]==1&&(uint32_t)st[3]==mask);
 assert(corne_diag_submit(param,mask)==-EBUSY);
 execute_diag_request(&pending);corne_diag_status(st);assert(st[0]==101&&st[1]==3&&!st[2]);
 assert(holds==1&&frames==(mode==0?1:mode==1?3:2));
 assert(gaps==(mode==0?0:mode==1?2:1));
 if(mode){assert(counts[0]==21);for(int i=0;i<21;i++)assert(!seen[0][i].r&&!seen[0][i].g&&!seen[0][i].b);}
 for(int j=mode?1:0;j<frames;j++){
  assert(counts[j]==(mode==2?7u:21u));
  for(unsigned i=0;i<counts[j];i++){
   uint32_t c=mask&BIT(i)?corne_diag_rgb(palette,i):0;
   assert(seen[j][i].r==(uint8_t)(c>>16)&&seen[j][i].g==(uint8_t)(c>>8)&&seen[j][i].b==(uint8_t)c);
  }
 }
 assert(!owned&&manager_idle==idle&&wakes==idle&&blanks==idle&&releases==idle&&restores==!idle);
}
int main(void){
 for(unsigned mode=0;mode<3;mode++)for(unsigned a=0;a<(mode==2?7u:21u);a++)for(int off=0;off<2;off++){
  reset();idle=manager_idle=off;check(mode,BIT(a),0);
 }
 for(unsigned palette=0;palette<5;palette++){
  reset();check(0,CORNE_DIAG_MASK,palette);
 }
 reset();check(1,0,0);
 unsigned p,m,t;
 assert(corne_diag_unpack(corne_diag_pack(4,2,65535),127,&p,&m,&t)&&p==4&&m==2&&t==65535);
 assert(!corne_diag_unpack(corne_diag_pack(0,2,1),128,&p,&m,&t));
 assert(!corne_diag_unpack(corne_diag_pack(5,0,1),1,&p,&m,&t));
 assert(!corne_diag_unpack(corne_diag_pack(0,0,0),1,&p,&m,&t));
 assert(!corne_diag_unpack(corne_diag_pack(0,0,1)|0x20,1,&p,&m,&t));
 int32_t st[4];uint32_t param=corne_diag_pack(0,0,3);
 reset();allowed=false;assert(corne_diag_submit(param,1)==-EBUSY);corne_diag_status(st);assert(st[1]==4&&st[2]==-EBUSY);
 reset();queue_rc=-ENOMSG;assert(corne_diag_submit(param,1)==-ENOMSG);corne_diag_status(st);assert(st[1]==4);
 reset();assert(!corne_diag_submit(param,1));now+=5001;corne_diag_status(st);assert(st[1]==4&&st[2]==-ETIMEDOUT);execute_diag_request(&pending);assert(!frames);
 reset();assert(!corne_diag_submit(param,1));display_epoch++;execute_diag_request(&pending);corne_diag_status(st);assert(st[1]==4&&!frames);
 reset();idle=manager_idle=true;fail_frame=true;assert(!corne_diag_submit(param,1));execute_diag_request(&pending);corne_diag_status(st);assert(st[1]==4&&st[2]==-EIO&&manager_idle&&!owned);
 reset();abort_hold=true;assert(!corne_diag_submit(param,1));execute_diag_request(&pending);corne_diag_status(st);assert(st[1]==4&&st[2]==-ECANCELED);
#if ROLE
 reset();assert(!corne_diag_send(1,0x100000,4,1,65535));
 assert(remote_mask==0x100000&&corne_diag_unpack(remote_param,remote_mask,&p,&m,&t)&&p==4&&m==1&&t==65535);
#endif
 return 0;
}
"""
  with tempfile.TemporaryDirectory() as d:
   p=Path(d)
   (p/'corne_diag_patterns.h').write_bytes((ROOT/'dya/v33/diag_patterns.h').read_bytes())
   (p/'diag_patterns.inc').write_bytes((ROOT/'dya/v33/diag_patterns.inc').read_bytes())
   (p/'diag.c').write_text(harness)
   for role in (0,1):
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-DROLE='+str(role),str(p/'diag.c'),'-o',str(p/'diag')],check=True)
    subprocess.run([str(p/'diag')],check=True)
 def test_composition_and_status_page(self):
  for role in ('left','right'):
   w=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),role)
   self.assertIn('#include "corne_diag_patterns.inc"',w)
   self.assertIn('execute_diag_request(request);return;',w)
  rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
  self.assertIn('case 63:',rpc);self.assertIn('case 64:',rpc)
  self.assertIn('q.op==60||q.op==63||q.op==66;',rpc)
  self.assertIn('(page>=146u&&page<=218u)||',(ROOT/'dya/v21/v22/message_wire.h').read_text())
  self.assertIn('else if(page==146u)corne_diag_status(v);',(ROOT/'dya/v21/extended/peer.c').read_text())
if __name__=='__main__':unittest.main()
