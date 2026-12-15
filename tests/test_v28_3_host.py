#!/usr/bin/env python3
"""V28.3 checks: extended routing, record migration, persistence failures and steady glow."""
from pathlib import Path
import subprocess,tempfile,unittest,sys
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21/v28'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v21_extended import extend_widget
from install_v22 import flash_widget
from install_v28_2 import patch_widget
STUB=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 1
#define CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE 0
#define IS_ENABLED(x) (x)
#define BIT(i) (1u<<(i))
#define ARG_UNUSED(x) (void)(x)
#define K_FOREVER 0
#define K_MUTEX_DEFINE(x) int x
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
#define DT_NODELABEL(x) 0
#define DEVICE_DT_NAME(x) "widget"
typedef ssize_t (*settings_read_cb)(void*,void*,size_t);
struct k_spinlock{int unused;};typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *l){(void)l;return 0;}
static void k_spin_unlock(struct k_spinlock *l,int k){(void)l;(void)k;}
static void k_mutex_lock(int *l,int t){(void)l;(void)t;}
static void k_mutex_unlock(int *l){(void)l;}
static int failure,writes;static unsigned char disk[256];static size_t disk_len;
static int settings_save_one(const char *key,const void *v,size_t n){(void)key;if(failure)return -EIO;assert(n<=sizeof(disk));memcpy(disk,v,n);disk_len=n;writes++;return 0;}
static ssize_t load_disk(void *arg,void *dst,size_t n){(void)arg;if(n!=disk_len)return -EINVAL;memcpy(dst,disk,n);return n;}
static bool corne_activity_sleep_transition(void){return false;}
typedef int32_t atomic_t;typedef int32_t atomic_val_t;
static atomic_val_t atomic_set(atomic_t *p,atomic_val_t v){atomic_val_t old=*p;*p=v;return old;}
static atomic_val_t atomic_get(atomic_t *p){return *p;}
struct k_work{void (*fn)(struct k_work*);};
#define K_WORK_DEFINE(name,fn) struct k_work name={fn}
static int k_work_submit(struct k_work *w){w->fn(w);return 0;}
static bool initialized=true;
static void corne_glow_schedule(void);
static atomic_t corne_glow_color;
static unsigned mask=1,base=0,sends,redraws,retries;static uint32_t last_color,last_param;
static uint32_t zmk_keymap_layer_state(void){return mask;}
static unsigned zmk_keymap_layer_default(void){return base;}
static void ws2812_request_static_sync(bool interrupt){(void)interrupt;redraws++;}
static void corne_right_layers_resync(void){retries++;}
struct zmk_behavior_binding{const char*behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event{int position;uint64_t timestamp;};
static uint64_t k_uptime_get(void){return 1;}
static int zmk_split_central_invoke_behavior(int i,struct zmk_behavior_binding *b,struct zmk_behavior_binding_event e,bool press){(void)i;(void)e;(void)press;sends++;last_color=b->param2;last_param=b->param1;return 0;}
'''
TEST=r'''
int main(void){
 for(unsigned route=0;route<=71;route++){
   assert(corne_layer_flash_value_valid(route));
   assert(corne_layer_flash_trigger(route,false)==(route>=2));
   if(route>=8)assert(corne_layer_flash_param(route,true)==0x100+route-1);
 }
 assert(!corne_layer_flash_value_valid(72));
 int32_t page[16];uint8_t old[32]={0};old[31]=0x72;memcpy(disk,old,32);disk_len=32;
 assert(!corne_layer_flash_load("map",32,load_disk,NULL));
 assert(!corne_layer_flash_page2(1,page)&&page[15]==0x0702);
 assert(!corne_layer_flash_set(31,71,8));assert(disk_len==64);
 assert(!corne_layer_flash_page2(1,page)&&page[15]==0x4708);
 assert(corne_layer_flash_page(1,page)==-ENOTSUP);
 failure=1;assert(corne_layer_flash_set(31,1,1)==-EIO);failure=0;
 assert(!corne_layer_flash_page2(1,page)&&page[15]==0x4708);
 assert(!corne_layer_flash_load("map2",64,load_disk,NULL));
 memcpy(disk,old,32);disk_len=32;assert(!corne_layer_flash_load("map",32,load_disk,NULL));
 assert(!corne_layer_flash_page2(1,page)&&page[15]==0x4708);
 assert(!corne_layer_flash_reset());assert(!corne_layer_flash_page2(1,page)&&page[15]==0);
 assert(!corne_layer_glow_page(0,page)&&page[0]==-1);
 corne_glow_schedule();assert(sends==0);
 assert(!corne_layer_glow_set(0,0x112233));assert(last_color==0x01112233&&redraws==1&&sends==1);
 assert(!corne_layer_glow_set(31,0x445566));assert(sends==1);
 mask|=BIT(31);corne_glow_schedule();assert(last_color==(0x01445566u|(31u<<25))&&sends==2);
 failure=1;assert(corne_layer_glow_set(31,0xabcdef)==-EIO);failure=0;
 assert(!corne_layer_glow_page(1,page)&&page[15]==0x445566);
 assert(!corne_layer_glow_set(31,-1));assert(last_color==0x01112233);
 assert(!corne_layer_glow_reset());assert(last_color==0&&atomic_get(&corne_glow_color)==0);
 assert((last_param&0xffff0000)==0x40000000u);
 assert(corne_layer_glow_set(32,0)==-ERANGE);
 assert(corne_layer_glow_set(0,0x1000000)==-ERANGE);
 return 0;
}
'''
class V28_3Tests(unittest.TestCase):
 def test_actual_route_and_glow_source(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'corne_layer_flash_map.h').write_text((SRC/'layer_flash_map.h').read_text());(p/'test.c').write_text(STUB+(SRC/'layer_flash.inc').read_text()+(SRC/'layer_glow.inc').read_text()+TEST)
   subprocess.run(['cc','-std=c11','-I',d,str(p/'test.c'),'-o',str(p/'test')],check=True);subprocess.run([str(p/'test')],check=True)
 def test_patch_and_transport_extension(self):
  s=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),'left')
  self.assertIn('corne_glow_resync();',s);self.assertIn('corne_glow_disconnect();',s)
  self.assertIn('corne_glow_schedule();',s);self.assertIn('#include "corne_layer_glow.inc"',s)
  wire=(ROOT/'dya/v21/v22/message_wire.h').read_text();self.assertIn('CORNE_MSG_FLASH_PAGE + CORNE_FLASH_PROFILES - 1u',wire)
  rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text();self.assertIn('q.op==53||q.op==55',rpc);self.assertIn('corne_layer_glow_reset();if(rc)goto end;',rpc)
if __name__=='__main__':unittest.main()
