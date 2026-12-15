#!/usr/bin/env python3
"""Compile the actual V21.3 edit journal, pointer and raw-capture code with host adapters.
Does not stand in for compilation of the ZMK/Zephyr integration or hardware tests."""
import pathlib, tempfile, subprocess, re, sys
ROOT=pathlib.Path(__file__).resolve().parents[1]
EXT=ROOT/'dya/v21/extended'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v21_extended import extend_widget, extend_combo, extend_pointer, extend_macro, extend_dance

def body(name):
    return re.sub(r'^#(?:include|pragma) .*$','',(EXT/name).read_text(),flags=re.M)

STUB=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(x[0]))
#define K_FOREVER 0
#define K_MUTEX_DEFINE(n) int n
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
#define DT_NODELABEL(n) n
#define DEVICE_DT_NAME(n) #n
#define ZMK_KEYMAP_LAYERS_LEN 23
#define ZMK_KEYMAP_LEN 42
#define CORNE_HT_IDENTITY "abcd"
#define CORNE_SESSION_LEASE_MS 15000
#define CORNE_POINTER_VALUES 4u
#define CORNE_STYLE_COUNT 13u
#define IS_ENABLED(x) 1
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 1
#define ARG_UNUSED(x) (void)(x)
typedef int atomic_t;
static int atomic_get(atomic_t *p){return *p;}
static void atomic_set(atomic_t *p,int v){*p=v;}
static void atomic_clear(atomic_t *p){*p=0;}
struct k_spinlock {int dummy;}; typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *p){return 0;}
static void k_spin_unlock(struct k_spinlock *p,int k){}
static void k_mutex_lock(int *p,int k){}
static void k_mutex_unlock(int *p){}
static void k_sched_lock(void){}
static void k_sched_unlock(void){}
static int64_t now;
static int64_t k_uptime_get(void){return now;}
static bool sleeping;
bool corne_activity_sleep_transition(void){return sleeping;}
typedef ssize_t (*settings_read_cb)(void *,void *,size_t);
static int fail,writes,deletes;
static unsigned char disk[128];static size_t disklen;
static int settings_save_one(const char *k,const void *p,size_t n){if(fail)return -EIO;assert(n<=sizeof(disk));memcpy(disk,p,n);disklen=n;writes++;return 0;}
static int settings_delete(const char *k){if(fail)return -EIO;disklen=0;deletes++;return 0;}
static ssize_t read_disk(void *a,void *p,size_t n){if(n!=disklen)return -EIO;memcpy(p,disk,n);return n;}
static bool settings_name_steq(const char *name,const char *s,const char **next){size_t n=strlen(s);if(strncmp(name,s,n)||name[n]!='/')return false;*next=name+n+1;return true;}
struct zmk_behavior_binding {const char *behavior_dev;uint32_t param1,param2;};
static void *zmk_behavior_get_binding(const char *n){return (void*)n;}
static int zmk_behavior_validate_binding(const struct zmk_behavior_binding *b){return b->param1>10000?-EINVAL:0;}
'''
ADAPTER=r'''
static struct zmk_behavior_binding native_macro={"kp",4,0};
static int32_t native_wait=30,native_tap=40;
unsigned corne_macro_count(void){return 1;}
unsigned corne_dance_count(void){return 0;}
unsigned corne_combo_count(void){return 0;}
int corne_macro_field(unsigned i,unsigned f,struct corne_static_field *o,const int32_t *set){if(i||f>1)return -ENOENT;*o=(struct corne_static_field){.owner="m",.fields=2,.editable=true};if(f){o->binding=&native_macro;o->count=3;}else{o->v[0]=native_wait;o->v[1]=native_tap;o->count=2;if(set){native_wait=set[0];native_tap=set[1];}}return 0;}
int corne_dance_field(unsigned i,unsigned f,struct corne_static_field *o,const int32_t *set){return -ENOENT;}
int corne_combo_field(unsigned i,unsigned f,struct corne_static_field *o,const int32_t *set){return -ENOENT;}
void corne_macro_refresh(void){}void corne_combo_refresh(void){}
'''
# Tests are run against the actual implementation, not a parallel model.
STATIC_TEST=r'''
int main(void){
    const char *target;unsigned state;struct corne_static_field f;
    corne_static_boot_apply();int32_t v[]={1,42,0};
    assert(!corne_static_set(0,0,1,v,3));assert(native_macro.param1==4);
    assert(!corne_static_get(0,0,1,2,&f,&target,&state)&&f.v[1]==42&&state==1);
    assert(!corne_static_get(0,0,1,0,&f,&target,&state)&&f.v[1]==4);
    int w=writes;assert(!corne_static_set(0,0,1,v,3)&&writes==w);
    v[1]=43;fail=1;assert(corne_static_set(0,0,1,v,3)==-EIO);fail=0;
    assert(!corne_static_get(0,0,1,2,&f,&target,&state)&&f.v[1]==42);
    memset(edits,0,sizeof(edits));boot_done=0;input_seen=0;
    assert(!static_load("abcd/0_0_1",disklen,read_disk,NULL));corne_static_boot_apply();
    assert(native_macro.param1==42);assert(!corne_static_get(0,0,1,1,&f,&target,&state)&&f.v[1]==4&&state==0);
    assert(!corne_static_reset_all());assert(native_macro.param1==42&&disklen==0);
    assert(!corne_static_get(0,0,1,2,&f,&target,&state)&&f.v[1]==4&&state==1);
    v[0]=2;v[1]=1;assert(corne_static_set(0,0,1,v,3)==-EINVAL);
    v[0]=1;v[1]=55;assert(!corne_static_set(0,0,1,v,3));
    native_macro.param1=4;memset(edits,0,sizeof(edits));boot_done=0;input_seen=0;
    assert(!static_load("abcd/0_0_1",disklen,read_disk,NULL));corne_static_note_input();corne_static_boot_apply();
    assert(native_macro.param1==4);assert(!corne_static_get(0,0,1,2,&f,&target,&state)&&state==2);
    puts("static edits: staging, persistence, no duplicate writes, failed write, reboot, reset, invalid binding, early input guard OK");
}
'''
POINTER_ADAPTER=r'''
struct behavior_input_two_axis_config {int16_t x_code,y_code;uint16_t delay_ms,time_to_max_speed_ms;uint8_t trigger_period_ms,acceleration_exponent;uint16_t corne_scale_percent;};
struct device {const void *config;};
static const struct behavior_input_two_axis_config stock0={1,2,0,300,10,1,0},stock1={3,4,5,500,10,2,0};
static const struct device mmv={&stock0},msc={&stock1};
#define DEVICE_DT_GET(n) (&n)
'''
POINTER_TEST=r'''
int main(void){int32_t v[4];struct behavior_input_two_axis_config copy;
assert(!corne_pointer_get(0,false,v)&&v[0]==100&&v[1]==1);assert(pointer_snapshot(&mmv,&copy)==&stock0);
int32_t set[]={200,2,400,10};assert(!corne_pointer_set(0,set));assert(pointer_snapshot(&mmv,&copy)==&copy&&copy.corne_scale_percent==200&&copy.delay_ms==10);assert(pointer_snapshot(&msc,&copy)==&stock1);
set[0]=301;assert(corne_pointer_set(0,set)==-ERANGE);set[0]=150;fail=1;assert(corne_pointer_set(0,set)==-EIO);fail=0;assert(!corne_pointer_get(0,false,v)&&v[0]==200);
memset(pointer_rows,0,sizeof(pointer_rows));assert(!pointer_load("move",disklen,read_disk,NULL));assert(!corne_pointer_get(0,false,v)&&v[0]==200);assert(!corne_pointer_reset());assert(pointer_snapshot(&mmv,&copy)==&stock0);puts("pointer: native defaults, isolation, bounded inputs, persistence, failure and reset OK");}
'''
RAW_TEST=r'''
int main(void){int32_t v[5];corne_raw_sample(1,true,false);assert(!corne_raw_get(1,v)&&v[0]==0&&!v[4]);corne_raw_capture(1);now=10;corne_raw_sample(1,false,false);now=11;corne_raw_sample(1,true,false);now=13;corne_raw_sample(1,false,false);assert(!corne_raw_get(1,v)&&v[0]==3&&v[1]==2&&v[2]==1&&v[3]==1&&v[4]);now=16000;corne_raw_sample(1,true,false);assert(!corne_raw_get(1,v)&&v[0]==3&&!v[4]);corne_raw_capture(2);assert(!corne_raw_get(1,v)&&v[0]==0);assert(!writes);puts("raw capture: disabled, edges, mismatch, lease expiration, clear, no flash OK");}
'''
WIDGET_ADAPTER=r'''
#define PERSISTENT_LAYER_COLOR 0x00ffff
#define CONFIG_WS2812_WIDGET_LAYER_COLOR_ON 0xffffff
#define CONFIG_WS2812_WIDGET_LAYER_COLOR_OFF 0xff0000
#define CONFIG_WS2812_WIDGET_LAYER_COLOR_MANUAL 0x00ff00
#define WS2812_WIDGET_LAYER_COLOR_MANUAL_ORANGE 0xff4500
#define CONFIG_WS2812_WIDGET_LAYER_FADE_IN_MS 250
#define CONFIG_WS2812_WIDGET_LAYER_HOLD_MS 500
#define CONFIG_WS2812_WIDGET_LAYER_FADE_OUT_MS 250
#define CONFIG_WS2812_WIDGET_LAYER_BLINK_PAUSE_MS 500
#define CONFIG_WS2812_WIDGET_LAYER_REPEAT_COUNT 1
static int syncs;
static void ws2812_request_static_sync(bool flag){syncs++;}
struct led_rgb {uint8_t r,g,b;};
static struct led_rgb hex_to_rgb(uint32_t v){return (struct led_rgb){v>>16,v>>8,v};}
enum indicator_kind {LAYER};
#define CORNE_COL_FLASH_BASE 40u
static int corne_columns_get(unsigned key,int32_t *v){(void)key;v[0]=63;v[1]=v[2]=0;return 0;}
struct indicator_request {enum indicator_kind kind;struct led_rgb color;uint16_t fade_in_ms,hold_ms,fade_out_ms,gap_ms;uint8_t repeat_count,column_mask;bool column_mask_set;};
'''
WIDGET_TEST=r'''
int main(void){int32_t v[13];corne_style_get(false,v);assert(v[0]==0xffff&&v[8]==250);assert(!corne_style_set(0,0x123456)&&syncs==1);struct led_rgb c=corne_style_color(2,(struct led_rgb){0});assert(c.r==0x12&&c.g==0x34&&c.b==0x56);assert(!corne_style_set(9,700));assert(corne_style_request(LAYER,4).hold_ms==700);int w=writes;assert(!corne_style_set(9,700)&&writes==w);assert(corne_style_set(12,0)==-ERANGE);fail=1;assert(corne_style_set(9,800)==-EIO);fail=0;assert(corne_style_request(LAYER,4).hold_ms==700);corne_style_initialized=false;assert(!corne_style_load("values",disklen,read_disk,NULL));assert(corne_style_request(LAYER,4).hold_ms==700);assert(!corne_style_reset());corne_style_get(false,v);assert(v[0]==0xffff&&v[9]==500);puts("widget: colors, timing, validation, no duplicate write, failure, reload, reset OK");}
'''
def compile_run(label,src):
    with tempfile.TemporaryDirectory() as td:
        p=pathlib.Path(td);(p/'test.c').write_text(src)
        subprocess.run(['cc','-std=c11','-O0',str(p/'test.c'),'-o',str(p/'test')],check=True,timeout=15)
        subprocess.run([str(p/'test')],check=True,timeout=10)

def main():
    compile_run('static',STUB+body('static_api.h')+ADAPTER+body('static_records.c')+STATIC_TEST)
    compile_run('pointer',STUB+POINTER_ADAPTER+body('pointer.inc')+POINTER_TEST)
    compile_run('raw',STUB+body('raw_matrix.c')+RAW_TEST)
    compile_run('widget',STUB+WIDGET_ADAPTER+body('widget_style.inc')+WIDGET_TEST)
    stock=(ROOT/'patches/ws2812_widget.c').read_text();ext=extend_widget(stock)
    assert 'corne_style_color(persistent_layers[i].layer,persistent_layers[i].color)' in ext
    for required in ['corne_widget_style.inc','corne_style_request','ws2812_request_static_sync','sync_static_lighting_locked']:
        assert required in ext
    try:extend_widget(ext)
    except RuntimeError:pass
    else:raise AssertionError('duplicate patch accepted')
    rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
    for op in range(29):assert f'case {op}:' in rpc
    assert 'mask&~CORNE_RESET_ALL' in rpc
    peer=(EXT/'peer.c').read_text();assert all(f'CORNE_PAGE({i})' in peer for i in range(16,51))
    assert 'BT_GATT_PERM_READ_ENCRYPT' in peer and 'K_TIMER_DEFINE' not in peer
    print('RPC/port: all operations present, encrypted peer pages, widget duplicate port rejected')
if __name__=='__main__':main()
