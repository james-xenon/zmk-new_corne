#!/usr/bin/env python3
"""Direct nice!view host tests. Native Zephyr ARM build/hardware still required."""
from pathlib import Path
import sys
import tempfile
import subprocess
import re
import unittest

ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"dya/v23_direct"
sys.path.insert(0,str(ROOT/"scripts"))
import install_direct_display as port
import package_v23 as package

RENDER_TEST=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "render.h"
struct guarded {uint8_t pre[16],f[CORNE_LCD_BYTES],post[16];};
static bool black_at(const uint8_t *f,int x,int y){
    return !(f[y*CORNE_LCD_STRIDE+x/8]&(1u<<(x&7)));
}
static bool portrait_black(const uint8_t *f,int x,int y){return black_at(f,159-y,x);}
int main(void){
    struct guarded g;
    uint8_t last[CORNE_LCD_BYTES],art[CORNE_LCD_ART_BYTES];
    struct corne_lcd_state s={0};
    memset(&g,0x5a,sizeof g);
    for(unsigned i=0;i<sizeof art;i++)art[i]=(uint8_t)(i*73+19);
    memcpy(s.layer_name,"default_1_layer",16);
    s.active_profile=0;s.link=CORNE_LCD_USB;
    for(unsigned k=0;k<105;k++){
        s.battery=k;s.charging=k%2;s.active_profile=k%5;s.link=k%4;
        for(unsigned j=0;j<10;j++)s.wpm[j]=(uint8_t)(j*k);
        for(unsigned j=0;j<5;j++){s.connected[j]=(k+j)%3==0;s.bonded[j]=(k+j)%3!=1;}
        corne_lcd_render_left(g.f,&s,false);
        memcpy(last,g.f,sizeof last);
        corne_lcd_render_left(g.f,&s,true);
        for(unsigned j=0;j<sizeof last;j++)assert((g.f[j]^last[j])==255);
        assert(portrait_black(last,2,3)); /* battery border, rotation */
        corne_lcd_render_right(g.f,&s,art,false);
        for(int y=0;y<68;y++)for(int x=0;x<140;x++)
            assert(black_at(g.f,x,y)==!(art[y*18+x/8]&(0x80u>>(x&7))));
        for(unsigned j=0;j<16;j++)assert(g.pre[j]==0x5a&&g.post[j]==0x5a);
    }
    memset(s.layer_name,'A',sizeof s.layer_name); /* nonterminated input */
    corne_lcd_render_left(g.f,&s,false);
    memset(s.layer_name,0xe0,sizeof s.layer_name);
    corne_lcd_render_left(g.f,&s,false);
    for(unsigned j=0;j<16;j++)assert(g.pre[j]==0x5a&&g.post[j]==0x5a);
    unsigned first,count;
    memcpy(last,g.f,sizeof last);
    assert(corne_lcd_dirty_rows(g.f,last,false,&first,&count)&&first==0&&count==68);
    assert(!corne_lcd_dirty_rows(g.f,last,true,&first,&count)&&count==0);
    g.f[20*12]^=1;g.f[20*16+19]^=1;
    assert(corne_lcd_dirty_rows(g.f,last,true,&first,&count)&&first==12&&count==5);
    return 0;
}
"""

# These adapters model the exact public API shape and queue separation,
# not the Zephyr scheduler or actual SPI electrical behavior.
MOCK=r"""
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
#include "render.h"
#define IS_ENABLED(x) (x)
#define CONFIG_USB_DEVICE_STACK 1
#define CONFIG_ZMK_WPM CENTRAL
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL CENTRAL
#define CONFIG_NICE_VIEW_WIDGET_INVERTED 0
#define CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN 32
#define BUILD_ASSERT(x,msg) _Static_assert(x,msg)
#define DT_CHOSEN(x) 0
#define DT_BUS(x) 1
#define DT_NODELABEL(x) 1
#define DT_REG_ADDR(x) (x)
#define CONFIG_PM_DEVICE 1
#define DT_NODE_HAS_COMPAT(n,c) 1
#define DT_PROP(n,p) MOCK_##p
#define MOCK_width 160
#define MOCK_height 68
#define DEVICE_DT_GET(x) ((x)==1?&mock_bus:&mock_device)
#define LOG_MODULE_DECLARE(...)
#define LOG_ERR(...)
#define LOG_WRN(...)
#define ARG_UNUSED(x) (void)(x)
#define MIN(a,b) ((a)<(b)?(a):(b))
#define PIXEL_FORMAT_MONO01 2
#define SCREEN_INFO_MONO_VTILED 1
#define SCREEN_INFO_MONO_MSB_FIRST 2
#define K_THREAD_STACK_DEFINE(n,s) uint8_t n[s]
#define K_THREAD_STACK_SIZEOF(n) sizeof(n)
struct device {int n;};
static const struct device mock_device={1},mock_bus={2};
#define K_FOREVER (-1)
#define K_MSEC(x) (x)
struct k_mutex {int locked;};
#define K_MUTEX_DEFINE(n) struct k_mutex n={0}
static int k_mutex_lock(struct k_mutex *m,int timeout){
    if(m->locked){assert(timeout!=K_FOREVER);return -EAGAIN;}
    m->locked=1;return 0;
}
static int k_mutex_unlock(struct k_mutex *m){assert(m->locked);m->locked=0;return 0;}
enum pm_device_action {PM_DEVICE_ACTION_RESUME,PM_DEVICE_ACTION_SUSPEND};
static bool bus_on=true,resume_fail,suspend_fail,transition;
static unsigned resumes,suspends;
static int pm_device_action_run(const struct device *d,enum pm_device_action a){
    assert(d==&mock_bus);
    if(a==PM_DEVICE_ACTION_RESUME){
        if(bus_on)return -EALREADY;
        if(resume_fail)return -EIO;
        bus_on=true;resumes++;return 0;
    }
    if(!bus_on)return -EALREADY;
    if(suspend_fail)return -EIO;
    bus_on=false;suspends++;return 0;
}
enum zmk_activity_state {ZMK_ACTIVITY_ACTIVE,ZMK_ACTIVITY_IDLE,ZMK_ACTIVITY_SLEEP};
static enum zmk_activity_state activity;
bool corne_activity_sleep_transition(void){return transition;}
static enum zmk_activity_state zmk_activity_get_state(void){return activity;}
struct k_work {void (*handler)(struct k_work *);};
struct k_work_q {int started;struct k_work *pending;};
#define K_WORK_DEFINE(n,fn) struct k_work n={fn}
static void k_work_queue_start(struct k_work_q *q,void *stack,unsigned size,int prio,void *cfg){
    (void)stack;(void)cfg;assert(size==2048&&prio==5);q->started=1;
}
static int k_work_submit_to_queue(struct k_work_q *q,struct k_work *w){
    assert(q->started);q->pending=w;return 1;
}
static void run_work(struct k_work_q *q){
    struct k_work *p=q->pending;q->pending=NULL;
    if(p)p->handler(p);
}
struct k_spinlock {int locked;};
typedef int k_spinlock_key_t;
static k_spinlock_key_t k_spin_lock(struct k_spinlock *s){assert(!s->locked);s->locked=1;return 0;}
static void k_spin_unlock(struct k_spinlock *s,int key){(void)key;assert(s->locked);s->locked=0;}
typedef int atomic_t;
static int atomic_get(const atomic_t *p){return *p;}
static void atomic_set(atomic_t *p,int v){*p=v;}
struct display_capabilities {uint16_t x_resolution,y_resolution;int current_pixel_format;uint32_t screen_info;};
struct display_buffer_descriptor {uint32_t buf_size;uint16_t width,height,pitch;};
static bool dev_ready=true,bad_caps=false,write_fail=false,charge=false,link_up=true;
static unsigned writes,last_y,last_h,level=57;
static uint8_t mock_frame[CORNE_LCD_BYTES];
static bool device_is_ready(const struct device *d){assert(d==&mock_device||d==&mock_bus);return d==&mock_bus||dev_ready;}
static void display_get_capabilities(const struct device *d,struct display_capabilities *c){
    assert(d==&mock_device);*c=(struct display_capabilities){160,68,PIXEL_FORMAT_MONO01,0};
    if(bad_caps)c->x_resolution=159;
}
static int display_blanking_off(const struct device *d){assert(d==&mock_device);return -ENOTSUP;}
static int display_write(const struct device *d,uint16_t x,uint16_t y,const struct display_buffer_descriptor *desc,const void *buf){
    assert(d==&mock_device&&x==0&&desc->width==160&&desc->pitch==160&&desc->height>0);
    assert(y+desc->height<=68&&desc->buf_size==20u*desc->height);
    assert(bus_on);writes++;last_y=y;last_h=desc->height;
    if(write_fail)return -EIO;
    memcpy(mock_frame+y*20,buf,desc->buf_size);return 0;
}
static uint8_t zmk_battery_state_of_charge(void){return (uint8_t)level;}
static bool zmk_usb_is_powered(void){return charge;}
typedef int zmk_event_t;
enum {EV_BATTERY=1,EV_USB,EV_ENDPOINT,EV_BLE,EV_LAYER,EV_WPM,EV_SPLIT,EV_OTHER,EV_ACTIVITY};
#define ZMK_EV_EVENT_BUBBLE 0
#define ZMK_LISTENER(...)
#define ZMK_SUBSCRIPTION(...)
#define EV_FN(name,id) static bool as_##name(const zmk_event_t *e){return *e==id;}
EV_FN(zmk_battery_state_changed,EV_BATTERY)
EV_FN(zmk_activity_state_changed,EV_ACTIVITY)
EV_FN(zmk_usb_conn_state_changed,EV_USB)
#if CENTRAL
#define ZMK_TRANSPORT_USB 0
#define ZMK_TRANSPORT_BLE 1
#define ZMK_BLE_PROFILE_COUNT 5
struct endpoint {int transport;};
static struct endpoint zmk_endpoints_selected(void){return (struct endpoint){ZMK_TRANSPORT_BLE};}
static bool zmk_ble_active_profile_is_connected(void){return link_up;}
static bool zmk_ble_active_profile_is_open(void){return false;}
static unsigned zmk_ble_active_profile_index(void){return 2;}
static bool zmk_ble_profile_is_connected(unsigned i){return i==2&&link_up;}
static bool zmk_ble_profile_is_open(unsigned i){return i>2;}
typedef uint8_t zmk_keymap_layer_index_t;
static zmk_keymap_layer_index_t zmk_keymap_highest_layer_active(void){return 1;}
static uint8_t zmk_keymap_layer_index_to_id(unsigned idx){return idx;}
static const char *zmk_keymap_layer_name(unsigned id){(void)id;return "default_2_layer";}
static int wpm=32;
static int zmk_wpm_get_state(void){return wpm;}
EV_FN(zmk_endpoint_changed,EV_ENDPOINT)
EV_FN(zmk_ble_active_profile_changed,EV_BLE)
EV_FN(zmk_layer_state_changed,EV_LAYER)
EV_FN(zmk_wpm_state_changed,EV_WPM)
#else
static uint32_t sys_rand32_get(void){return 1;}
static bool zmk_split_bt_peripheral_is_connected(void){return link_up;}
static const uint8_t corne_art_balloon[CORNE_LCD_ART_BYTES]={0x80};
static const uint8_t corne_art_mountain[CORNE_LCD_ART_BYTES]={0x01};
EV_FN(zmk_split_peripheral_status_changed,EV_SPLIT)
#endif
"""
MOCK_TEST=r"""
int main(void){
    zmk_event_t ev=EV_BATTERY;
    assert(!zmk_display_is_initialized());
    assert(screen_event(&ev)==0&&!writes);
    assert(!zmk_display_init());assert(!writes);
    dev_ready=false;run_work(&screen_q);
    assert(!zmk_display_is_initialized()&&!writes);
    assert(!bus_on);dev_ready=true;bad_caps=true;init_work(NULL);
    assert(!zmk_display_is_initialized()&&!writes);
    bad_caps=false;init_work(NULL);
    assert(zmk_display_is_initialized()&&writes==1&&last_y==0&&last_h==68&&!bus_on);
    ev=EV_OTHER;screen_event(&ev);assert(!screen_q.pending);
    ev=EV_BATTERY;screen_event(&ev);assert(screen_q.pending&&writes==1);
    unsigned resume_count=resumes;
    run_work(&screen_q);assert(writes==1&&resumes==resume_count&&!bus_on); /* unchanged frame */
    level=91;screen_event(&ev);assert(writes==1);
    run_work(&screen_q);assert(writes==2);
    write_fail=true;level=3;screen_event(&ev);run_work(&screen_q);
    assert(writes==3&&!last_valid&&!bus_on);
    write_fail=false;screen_event(&ev);run_work(&screen_q);
    assert(writes==4&&last_valid&&last_y==0&&last_h==68);
    assert(!memcmp(last_frame,mock_frame,CORNE_LCD_BYTES));
#if CENTRAL
    ev=EV_WPM;wpm=71;screen_event(&ev);assert(state.wpm[9]==71);
    run_work(&screen_q);assert(writes==5);
#else
    ev=EV_SPLIT;link_up=false;screen_event(&ev);run_work(&screen_q);
    assert(writes==5&&state.link==CORNE_LCD_BONDED);
#endif
    assert(!bus_on);
    ev=EV_BATTERY;level=42;resume_fail=true;
    screen_event(&ev);run_work(&screen_q);
    assert(writes==5&&!last_valid&&!bus_on);
    resume_fail=false;screen_event(&ev);run_work(&screen_q);
    assert(writes==6&&last_valid&&!bus_on&&last_h==68);
    level=80;suspend_fail=true;screen_event(&ev);run_work(&screen_q);
    assert(writes==7&&last_valid&&bus_on);
    transition=true;activity=ZMK_ACTIVITY_SLEEP;
    assert(corne_direct_display_prepare_sleep()==-EIO&&bus_on);
    transition=false;activity=ZMK_ACTIVITY_ACTIVE;
    suspend_fail=false;screen_event(&ev);run_work(&screen_q);
    assert(writes==7&&!bus_on); /* unchanged frame retries suspend only */
    transition=true;activity=ZMK_ACTIVITY_SLEEP;level=10;
    screen_event(&ev);run_work(&screen_q);
    assert(writes==7&&redraw_deferred&&!bus_on);
    assert(!corne_direct_display_prepare_sleep());
    screen_io_mutex.locked=1;
    assert(corne_direct_display_prepare_sleep()==-EAGAIN);
    screen_io_mutex.locked=0;
    transition=false;activity=ZMK_ACTIVITY_IDLE;ev=EV_ACTIVITY;
    screen_event(&ev);run_work(&screen_q);
    assert(writes==8&&!redraw_deferred&&!bus_on);
    /* An early sleep can defer init, then recovery retries it once. */
    ready=0;last_valid=false;transition=true;activity=ZMK_ACTIVITY_SLEEP;
    init_work(NULL);assert(!ready&&init_deferred&&writes==8);
    transition=false;activity=ZMK_ACTIVITY_ACTIVE;
    screen_event(&ev);run_work(&screen_q);
    assert(ready&&!init_deferred&&writes==9&&!bus_on);
    return 0;
}
"""

def compile_run(code,role=None):
    with tempfile.TemporaryDirectory() as td:
        p=Path(td);(p/"test.c").write_text(code)
        cmd=["cc","-std=c11","-O2","-Wall","-Wextra","-Werror","-I",str(SRC)]
        if role is not None:cmd+=["-DCENTRAL="+str(role)]
        cmd += [str(p/"test.c"),str(SRC/"render.c"),"-o",str(p/"test")]
        subprocess.run(cmd,check=True)
        subprocess.run([str(p/"test")],check=True)

class Tests(unittest.TestCase):
    def test_renderer(self):
        compile_run(RENDER_TEST)
    def test_both_roles(self):
        # Use production C, replace only external header includes with adapters.
        direct=(SRC/"direct.c").read_text()
        direct=re.sub(r"(?m)^#include .*\n","",direct)
        for role in (0,1):compile_run(MOCK+direct+MOCK_TEST,role)
    def test_original_art_conversion(self):
        source=""
        raw=bytes(i%256 for i in range(1224))
        for n in ("balloon","mountain"):
            source+="const uint8_t "+n+"_map[] = {\n#if CONFIG_NICE_VIEW_WIDGET_INVERTED\n0xff,\n#else\n0,0,0,0,0,0,0,0,\n#endif\n};\n"
            source=source.replace("0,0,0,0,0,0,0,0,", "0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,")
            source=source[:source.rfind("#endif\n};")]+ "#endif\n"+",".join("0x%02x"%v for v in raw)+"\n};\n"
            source+="const lv_img_dsc_t "+n+" = { .header.cf=LV_IMG_CF_INDEXED_1BIT, .header.w=140, .header.h=68, .data_size=1232, .data="+n+"_map,};\n"
        code=port.extract_art(source)
        for n in ("balloon","mountain"):
            m=re.search("corne_art_"+n+r"\[1224\] = \{(.*?)\};",code,re.S)
            self.assertEqual(bytes(int(v,16) for v in re.findall(r"0x[0-9a-f]+",m[1])),raw)
        with self.assertRaises(RuntimeError):port.extract_art(source.replace(".header.w=140",".header.w=139"))
    def test_pinned_selection_anchors(self):
        k="menuconfig ZMK_DISPLAY\n    bool \"Enable ZMK Display\"\n    select DISPLAY\n    select LVGL\n    imply LV_CONF_MINIMAL\n\nif ZMK_DISPLAY\nendif\n"
        p=port.app_kconfig(k)
        self.assertIn("select DISPLAY",p)
        self.assertIn("select LVGL if !CORNE_DIRECT_DISPLAY",p)
        self.assertIn("if ZMK_DISPLAY && !CORNE_DIRECT_DISPLAY",p)
        self.assertIn("select ZMK_WPM if ZMK_SPLIT_ROLE_CENTRAL",p)
        with self.assertRaises(RuntimeError):port.app_kconfig(k.replace("select LVGL","select unknown"))
        self.assertIn("if SHIELD_NICE_VIEW && !CORNE_DIRECT_DISPLAY",port.shield_kconfig("if SHIELD_NICE_VIEW\nendif\n"))
        self.assertIn("target_sources(app PRIVATE corne_direct.c corne_direct_render.c)",port.app_cmake("target_sources_ifdef(CONFIG_ZMK_DISPLAY app PRIVATE main.c)\n"))
        self.assertIn("#if IS_ENABLED(CONFIG_LVGL)\n#include <lvgl.h>",port.app_main("#include <lvgl.h>\n#if IS_ENABLED(CONFIG_ARCH_POSIX)\n#endif\n"))
    def test_package_gates(self):
        syms=("SHIELD_NICE_VIEW","ZMK_DISPLAY","DISPLAY","LS0XX","CORNE_DIRECT_DISPLAY")
        cfg="".join("CONFIG_"+x+"=y\n" for x in syms)
        for target in ("eyelash_corne_studio_left","eyelash_corne_right"):
            c=cfg+("CONFIG_ZMK_WPM=y\n" if target.endswith("_left") else "")
            package.profile_check(c,target,"direct_display")
            for sym in syms:
                with self.assertRaises(ValueError):
                    package.profile_check(c.replace("CONFIG_"+sym+"=y\n",""),target,"direct_display")
            for sym in ("LVGL","NICE_VIEW_WIDGET_STATUS","ZMK_DISPLAY_STATUS_SCREEN_CUSTOM"):
                with self.assertRaises(ValueError):package.profile_check(c+"CONFIG_"+sym+"=y\n",target,"direct_display")
            # Inert Zephyr defaults from the real failed packaging run:
            package.profile_check(c+"CONFIG_LV_FONT_MONTSERRAT_14=y\nCONFIG_LV_USE_CANVAS=y\nCONFIG_LV_USE_IMG=y\n",target,"direct_display")
            fixture=ROOT/"tests/fixtures/v23_direct"/("left.config" if target.endswith("_left") else "right.config")
            package.profile_check(fixture.read_text(),target,"direct_display")
        with tempfile.TemporaryDirectory() as td:
            p=Path(td);m=p/"zmk.map"
            ok="corne_direct.c.obj\ncorne_direct_render.c.obj\nls0xx.c.obj\nzmk_display_init\n"
            m.write_text(ok);package.linked_display_check(p,"direct_display")
            for extra in ("LOAD modules/lvgl/libmodules__lvgl.a\n",
                          "LOAD modules/gui/libmodules__lvgl.a\n",
                          " .rodata.lv_font_montserrat_14\n",
                          "                0x00044000                lv_init\n"):
                m.write_text(ok+extra)
                with self.assertRaises(ValueError):package.linked_display_check(p,"direct_display")
            m.write_text(ok.replace("ls0xx.c.obj",""))
            with self.assertRaises(ValueError):package.linked_display_check(p,"direct_display")

if __name__=="__main__":unittest.main()
