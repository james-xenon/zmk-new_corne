#!/usr/bin/env python3
"""V38 passive power accounting and invisible lighting admission, host mocks."""
from pathlib import Path
import sys
from test_v12_host import run_c
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v28_2 import patch_widget
from install_v21_extended import extend_widget
from install_v22 import flash_widget

def cut(s,a,b):
    start=s.index(a);return s[start:s.index(b,start)]
def test_visibility():
    for role in ('left','right'):
        s=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),role)
        caps=(ROOT/'dya/v34/caps_pixels.inc').read_text()
        run_c(r"""
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <string.h>
#define BIT(i) (1u<<(i))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX_PERSISTENT_LAYERS 3
#define CORNE_COL_LAYER_BASE 111
#define CORNE_COL_CAPS_BASE 143
struct led_rgb {uint8_t r,g,b;};
struct persistent_layer_config {bool configured;uint8_t layer,start_pixel,num_pixels;struct led_rgb color;};
struct indicator_request {unsigned repeat_count,column_mask;bool column_mask_set;struct led_rgb color;};
static struct persistent_layer_config persistent_layers[3];
static bool persistent_layer_cyan_enabled=true;
static unsigned corne_glow_color,widget_brightness_percent=50,cap_mask,cap_color,cap_brightness;
static unsigned layer_mask=63;
static int32_t overrides[6][3];
static unsigned atomic_get(unsigned *p){return *p;}
static struct led_rgb hex_to_rgb(uint32_t c){return (struct led_rgb){c>>16,c>>8,c};}
static bool persistent_slot_active(const struct persistent_layer_config *p){return p->configured;}
static struct led_rgb corne_style_color(unsigned l,struct led_rgb c){(void)l;return c;}
static int corne_columns_get(unsigned key,int32_t *v){
    if(key>=143){memcpy(v,overrides[key-143],3*sizeof(int32_t));}
    else{v[0]=layer_mask;v[1]=v[2]=0;}return 0;
}
static void caps_read_view(uint32_t *mask,uint8_t *brightness,uint8_t *mode,uint32_t *color,uint32_t *start){
    *mask=cap_mask;*brightness=cap_brightness;*mode=0;*color=cap_color;*start=0;
}
"""+cut(s,'static bool corne_color_visible(', '#include "corne_caps_columns.inc"')+
cut(caps,'static bool corne_caps_peak_visible(', 'static void caps_animation_work_fn(')+
cut(s,'static void corne_layer_pixels(', 'static int redraw_static_lighting_locked(')+
cut(s,'static bool corne_flash_visible(', 'static void execute_indicator_request(')+r"""
int main(void){
    for(unsigned i=0;i<6;i++)overrides[i][0]=-1;
    assert(!static_lighting_needed()&&!corne_caps_visible());
    corne_glow_color=0x01000000;assert(!static_lighting_needed());
    corne_glow_color=0x01000001;assert(!static_lighting_needed());
    corne_glow_color=0x010000ff;assert(static_lighting_needed());
    layer_mask=0;assert(!static_lighting_needed());layer_mask=63;
    persistent_layers[0]=(struct persistent_layer_config){true,2,0,6,{0,0,0}};
    assert(!static_lighting_needed());
    persistent_layers[0].color=(struct led_rgb){0,255,0};assert(static_lighting_needed());
    cap_mask=63;cap_color=0;cap_brightness=100;assert(!static_lighting_needed());
    cap_mask=1;assert(static_lighting_needed());
    cap_mask=63;cap_color=1;cap_brightness=50;assert(!corne_caps_visible()&&!static_lighting_needed());
    cap_color=255;assert(corne_caps_visible()&&static_lighting_needed());
    cap_color=0;overrides[3][0]=0xff0000;overrides[3][1]=10;assert(static_lighting_needed());
    persistent_layer_cyan_enabled=false;assert(static_lighting_needed());
    overrides[3][1]=0;assert(!static_lighting_needed());
    struct indicator_request r={1,63,true,{0,0,0}};
    assert(!corne_flash_visible(&r));r.color.r=1;assert(!corne_flash_visible(&r));
    r.color.r=255;assert(corne_flash_visible(&r));r.column_mask=0;assert(!corne_flash_visible(&r));
    r.column_mask_set=false;assert(corne_flash_visible(&r));r.repeat_count=0;assert(!corne_flash_visible(&r));
    return 0;
}
""",'V38 actual static/flash visibility '+role)
        assert s.index('execute_diag_request(request);return;')<s.index('!corne_flash_visible(request)')
        assert 'animated|=effect!=0&&corne_color_visible(rgb,br);' in caps

def test_audit():
    s=(ROOT/'patches/battery_reporting.c').read_text()
    run_c(r"""
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <assert.h>
struct k_spinlock {int dummy;};
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *p){(void)p;return 0;}
static void k_spin_unlock(struct k_spinlock *p,int k){(void)p;(void)k;}
static int64_t now;
static int64_t k_uptime_get(void){return now;}
static int pct=-1;
static int corne_battery_read_percent(void){return pct;}
static struct {int ENABLE;} spim,spim0,adc;
#define NRF_SPIM0 (&spim0)
#define NRF_SPIM3 (&spim)
#define NRF_SAADC (&adc)
static bool usb,transition;
static bool corne_usb_present(void){return usb;}
static bool corne_activity_sleep_transition(void){return transition;}
static int zmk_activity_get_state(void){return 1;}
void corne_ext_power_audit(int32_t *out){out[0]=0;out[1]=123;out[2]=2;}
"""+cut(s,'static struct k_spinlock corne_battery_audit_lock;', 'int corne_battery_read_percent(void);')+
s[s.index('extern void corne_ext_power_audit(int32_t *out);'):]+r"""
int main(void){
    int32_t v[4];
    assert(!corne_power_audit_page(0,v)&&v[0]==-1&&v[1]==-1&&v[2]==-1&&v[3]==0);
    now=18000;corne_last_mv=3784;pct=50;corne_last_sample_ms=10000;corne_sample_count=3;
    assert(!corne_power_audit_page(0,v)&&v[0]==3784&&v[1]==50&&v[2]==8&&v[3]==3);
    assert(!corne_power_audit_page(1,v)&&v[0]==0&&v[1]==123&&v[2]==2&&v[3]==0);
    usb=true;adc.ENABLE=1;assert(!corne_power_audit_page(2,v)&&v[0]==18&&v[1]==1&&v[2]==25&&v[3]==1);
    transition=true;corne_last_sample_usb=true;assert(!corne_power_audit_page(2,v)&&v[2]==31);
    spim0.ENABLE=7;assert(!corne_power_audit_page(2,v)&&v[2]==63);
    assert(corne_power_audit_page(3,v)==-ERANGE);
    return 0;
}
""",'V38 cached voltage, age, rail and peripheral state')
    assert 'if(p[1]==CORNE_MSG_READ)return peer_values(p[2],out);' in (ROOT/'dya/v21/v22/message_server.inc').read_text()
    assert 'page<=221u' in (ROOT/'dya/v21/v22/message_wire.h').read_text()

if __name__=='__main__':
    test_visibility();test_audit()
