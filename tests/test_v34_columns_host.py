#!/usr/bin/env python3
"""V34 actual six-column kernel, record storage, and widget composition."""
from pathlib import Path
import subprocess,tempfile,unittest,sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v28_2 import patch_widget
from install_v21_extended import extend_widget
from install_v22 import flash_widget
class SixColumns(unittest.TestCase):
 def test_kernel_and_settings(self):
  harness=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
#include <sys/types.h>
#include <errno.h>
#include <stdio.h>
#include "column_engine.h"
struct k_spinlock{int unused;};
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *s){(void)s;return 0;}
static void k_spin_unlock(struct k_spinlock*s,int k){(void)s;(void)k;}
#define K_MUTEX_DEFINE(n) static int n
#define K_FOREVER 0
struct k_work{int unused;};
#define K_WORK_DELAYABLE_DEFINE(n,fn) static struct k_work n
#define K_MSEC(n) (n)
static int k_work_schedule(struct k_work*w,int ms){(void)w;assert(ms==150);return 0;}
#define LOG_WRN(...) ((void)0)
static void k_mutex_lock(int*m,int t){(void)t;assert(!*m);*m=1;}
static void k_mutex_unlock(int*m){assert(*m);*m=0;}
static bool initialized=true,transition;
static int writes,redraws,fail;
static bool corne_activity_sleep_transition(void){return transition;}
static void ws2812_request_static_sync(bool interrupt){(void)interrupt;redraws++;}
typedef ssize_t (*settings_read_cb)(void *,void *,size_t);
#define SETTINGS_STATIC_HANDLER_DEFINE(a,b,c,d,e,f)
static unsigned char disk[512];static size_t disk_len;
static int settings_save_one(const char *key,const void *data,size_t n){
 assert(!strcmp(key,"corne_columns/v1")&&n<=sizeof(disk));writes++;
 if(fail)return -EIO;memcpy(disk,data,n);disk_len=n;return 0;
}
static ssize_t read_stored(void *arg,void *out,size_t n){memcpy(out,arg,n);return n;}
#include "columns.inc"
int main(void){
 assert(CORNE_COLUMN_COUNT==6&&CORNE_COLUMN_EFFECTS==40);
 for(unsigned e=0;e<40;e++)for(int p=0;p<65536;p+=257)for(int c=0;c<6;c++){
  uint32_t rgb=corne_column_color(e,271,73,51,p,c);assert(rgb<=0xffffff);
  assert(corne_column_color(e,271,73,0,p,c)==0);
  assert(corne_column_color(e,271,73,51,p,c)==corne_column_color(e,271,73,51,(uint16_t)(p+65536u),c));
 }
 assert(corne_column_color(0,0,100,100,0,0)==0xff0000);
 assert(corne_column_color(0,120,100,100,0,0)==0x00ff00);
 assert(corne_column_color(0,240,100,100,0,0)==0x0000ff);
 for(unsigned rise=25;rise<=2000;rise+=25){
  uint16_t q=0;for(unsigned i=0;i<rise/25;i++)q=corne_column_slew(q,255,rise,1000);
  assert(q==65280u);
  for(unsigned i=0;i<40;i++)q=corne_column_slew(q,0,rise,1000);
  assert(q==0);
 }
 for(unsigned target=1;target<=255;target+=17){
  for(unsigned ms=50;ms<=2000;ms+=50){
   uint16_t q=0,previous=0;
   for(unsigned i=0;i<500;i++){q=corne_column_envelope(q,target,ms,ms);assert(q>=previous&&q<=target*256u);previous=q;}
   assert(q==target*256u);
   for(unsigned i=0;i<500;i++){q=corne_column_envelope(q,0,ms,ms);assert(q<=previous);previous=q;}
   assert(q==0);
  }
 }
 assert(corne_column_envelope(0,20,0,2000)==5120);
 assert(corne_column_envelope(5120,0,2000,0)==0);
 assert(corne_column_envelope(0,20,1000,1000)<corne_column_envelope(0,20,100,100));
 assert(corne_column_slew(0,255,0,2000)==65280);
 assert(corne_column_slew(65280,0,2000,0)==0);
 struct corne_led_fade f={0};
 assert(corne_led_fade_tick(&f,0x640000,0,1000)==0x640000);
 assert(corne_led_fade_tick(&f,0,1000,0)==0);
 memset(&f,0,sizeof(f));
 assert(corne_led_fade_tick(&f,0x640000,100,200)==0x190000);
 assert(corne_led_fade_tick(&f,0x006400,100,200)==0x003200);
 assert(corne_led_fade_tick(&f,0x006400,100,200)==0x004b00);
 assert(corne_led_fade_tick(&f,0x006400,100,200)==0x006400);
 for(unsigned i=0;i<7;i++)assert(corne_led_fade_tick(&f,0,100,200)>0);
 assert(corne_led_fade_tick(&f,0,100,200)==0);
 for(unsigned e=0;e<40;e++)for(unsigned p=0;p<65536;p+=509)for(unsigned c=0;c<6;c++){
  uint32_t rgb=corne_column_color_mode(e,271,73,51,p,c,1);
  assert(rgb<=0xffffff);assert(corne_column_color_mode(e,271,73,0,p,c,1)==0);
  assert(corne_led_fade_tick(&f,rgb,0,0)==rgb);
 }
 int32_t v[3],fade[]={425,950,0},mask[]={5,0,0},cap[]={0x123456,37,3},inherit[]={-1,0,0};
 assert(!corne_columns_get(4,v)&&v[0]==100&&v[1]==175);
 int32_t zero[3]={0};assert(!corne_columns_set(4,zero));
 memset(&col_store,0,sizeof(col_store));assert(!col_load("v1",disk_len,read_stored,disk));
 assert(!corne_columns_get(4,v)&&!memcmp(v,zero,sizeof(v)));writes=0;
 assert(!corne_columns_get(39,v)&&v[0]==0&&v[1]==0);
 assert(!corne_columns_get(110,v)&&v[0]==63);
 assert(!corne_columns_get(148,v)&&v[0]==-1);
 assert(!corne_columns_set(39,fade)&&writes==1);
 assert(!corne_columns_set(39,fade)&&writes==1);
 assert(!corne_columns_set(110,mask)&&!corne_columns_set(142,mask)&&!corne_columns_set(148,cap));
 assert(!corne_columns_get(148,v)&&!memcmp(v,cap,sizeof(v)));
 memset(&col_store,0,sizeof(col_store));assert(!col_load("v1",disk_len,read_stored,disk));
 assert(!corne_columns_get(39,v)&&!memcmp(v,fade,sizeof(v)));
 assert(!corne_columns_get(110,v)&&v[0]==5);
 assert(!corne_columns_get(142,v)&&v[0]==5);
 assert(!corne_columns_get(148,v)&&!memcmp(v,cap,sizeof(v)));
 fail=1;assert(corne_columns_set(148,inherit)==-EIO);
 assert(!corne_columns_get(148,v)&&!memcmp(v,cap,sizeof(v)));fail=0;
 assert(corne_columns_set(149,cap)==-ERANGE);
 assert(corne_columns_set(143,mask)==0); // RGB color 5, 0% brightness, solid
 int32_t invalid[]={64,0,0};assert(corne_columns_set(40,invalid)==-ERANGE);
 int before=writes;
 assert(!corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST));
 assert(!corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST+2));
 assert(!corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST+5));
 assert(writes==before);col_adjust_worker(NULL);
 assert(writes==before+1);assert(!corne_columns_get(39,v)&&v[0]==625&&v[1]==950);
 assert(!corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_LAST));col_adjust_worker(NULL);
 assert(!corne_columns_get(39,v)&&v[0]==0&&v[1]==0);
 for(unsigned i=0;i<32;i++)assert(!corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST));
 assert(corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST)==-ENOSPC);col_adjust_worker(NULL);
 assert(!corne_columns_get(39,v)&&v[0]==3200&&v[1]==3200);
 int32_t long_fade[]={10000,9875,0};assert(!corne_columns_set(39,long_fade));
 memset(&col_store,0,sizeof(col_store));assert(!col_load("v1",disk_len,read_stored,disk));
 assert(!corne_columns_get(39,v)&&v[0]==10000&&v[1]==9875);
 assert(!corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST));col_adjust_worker(NULL);
 assert(!corne_columns_get(39,v)&&v[0]==10000&&v[1]==9975);
 long_fade[0]=10001;assert(corne_columns_set(39,long_fade)==-ERANGE);
 uint16_t q=0;for(unsigned i=0;i<2500;i++)q=corne_column_envelope(q,255,10000,10000);assert(q==65280);
 for(unsigned i=0;i<2500;i++)q=corne_column_envelope(q,0,10000,10000);assert(q==0);
 transition=true;assert(corne_columns_queue_adjust(39,CORNE_SMOOTH_CMD_FIRST)==-EBUSY);assert(corne_columns_set(39,fade)==-EBUSY);
 assert(!corne_columns_reset());assert(!corne_columns_get(148,v)&&v[0]==-1);
 assert(!corne_columns_get(39,v)&&v[0]==0);
 printf("Stored bytes: %zu\n",sizeof(col_store));return 0;
}
"""
  with tempfile.TemporaryDirectory() as d:
   p=Path(d)
   for n in ('column_engine.h','columns.inc'):(p/n).write_bytes((ROOT/'dya/v34'/n).read_bytes())
   (p/'corne_columns.h').write_bytes((ROOT/'dya/v34/columns.h').read_bytes())
   (p/'test.c').write_text(harness)
   subprocess.run(['cc','-std=c11','-O2',str(p/'test.c'),'-o',str(p/'test')],check=True)
   subprocess.run([str(p/'test')],check=True)
 def test_both_compositions(self):
  for role in ('left','right'):
   s=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),role)
   self.assertIn('#include "corne_columns.inc"',s)
   self.assertIn('active_flash_mask=request->column_mask_set?request->column_mask:63u;',s)
   self.assertIn('if(i>=6){output_pixels[i]=(struct led_rgb){0,0,0};continue;}',s)
   self.assertIn('corne_rgb_widget_write(pixels,WS2812_NUM_PIXELS)',s)
   self.assertIn('corne_fade(color,duration_ms,true)',s)
   # V36 BuildFix: installer must emit real line breaks, not literal backslash-n.
   self.assertNotIn(r'\n',s)
   self.assertIn('caps_render_brightness[6];\nstatic bool caps_rgb_background,caps_background_running;\nint corne_rgb_widget_caps_write',s)
   self.assertIn('caps_render_mask,&caps_background_running);\n    return corne_rgb_widget_write',s)
  self.assertIn('K_MSEC(25)',(ROOT/'firmware/rgb/20_renderer_and_rail.inc').read_text())
  self.assertIn('case 66:',(ROOT/'dya/v21/corne_v21_rpc.c').read_text())
if __name__=='__main__':unittest.main()
