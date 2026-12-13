#!/usr/bin/env python3
"""Host regression checks for V22. Not an ARM build or hardware simulation."""
from pathlib import Path
import re,sys
from test_v21_3_host import STUB,WIDGET_ADAPTER,body,compile_run
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21/v22'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v21_extended import extend_widget
from install_v22 import flash_widget,restore_startup_order,ble_startup_retry
from install_v21 import runtime_keymap

def fragment(path):
    return re.sub(r'^#(?:include|pragma) .*$','',path.read_text(),flags=re.M)

FACTORY_STUB=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
typedef ssize_t (*settings_read_cb)(void *,void *,size_t);
#define IS_ENABLED(x) 1
#define SYS_REBOOT_COLD 0
#define FIXED_PARTITION_ID(x) 9
struct nvs_fs {bool ready;void *flash_device;size_t offset,sector_size,sector_count;};
struct flash_area {void *fa_dev;size_t fa_off,fa_size;};
static struct nvs_fs fs={true,(void*)1,0xec000,4096,8};
static struct flash_area area={(void*)1,0xec000,32768};
static uint32_t marker[3];
static int erase,boots,fail,open_error,short_read;

static ssize_t read_marker(void *arg,void *dest,size_t n){memcpy(dest,marker,n);return short_read?0:(ssize_t)n;}
static int settings_load_subtree_direct(const char *name,int (*cb)(const char *,size_t,settings_read_cb,void *,void *),void *p){
    assert(!strcmp(name,"corne_factory2"));return cb("state",12,read_marker,0,p);
}
static int settings_storage_get(void **p){*p=&fs;return 0;}
static int flash_area_open(int id,const struct flash_area **p){assert(id==9);*p=&area;return open_error;}
static void flash_area_close(const struct flash_area *p){assert(p==&area);}
static int nvs_clear(struct nvs_fs *p){assert(p==&fs);erase++;return fail;}
static void sys_reboot(int mode){boots++;}
static int boot_erase_error;
"""
FACTORY_TEST=r"""
int main(void){
    corne_factory_before_settings_load();assert(!erase&&!boots);
    marker[0]=1;marker[1]=123;marker[2]=16;corne_factory_before_settings_load();assert(!erase);
    marker[0]=2;marker[2]=3;corne_factory_before_settings_load();assert(!erase);
    marker[2]=16;corne_factory_before_settings_load();assert(!erase);marker[2]=26;short_read=1;corne_factory_before_settings_load();assert(!erase);short_read=0;
    marker[1]=0;corne_factory_before_settings_load();assert(!erase);marker[1]=123;
    fs.offset=0;corne_factory_before_settings_load();assert(!erase&&boot_erase_error==-EINVAL);fs.offset=0xec000;
    fs.sector_count=7;corne_factory_before_settings_load();assert(!erase&&boot_erase_error==-EINVAL);fs.sector_count=8;
    fs.flash_device=(void*)2;corne_factory_before_settings_load();assert(!erase);fs.flash_device=(void*)1;
    fs.ready=false;corne_factory_before_settings_load();assert(!erase);fs.ready=true;
    open_error=-EIO;corne_factory_before_settings_load();assert(!erase&&boot_erase_error==-EIO);open_error=0;
    fail=-EIO;corne_factory_before_settings_load();assert(erase==1&&!boots&&boot_erase_error==-EIO);fail=0;
    corne_factory_before_settings_load();assert(erase==2&&boots==1);
    puts("Factory boot erase: marker/schema checks, short read, partition offset/size/device, backend failure and success OK");
}
"""
HT_STUB=r"""
#define CORNE_RUNTIME_HT_SLOTS 32u
#define CORNE_HT_RETRO 1
#define CORNE_HT_UNDECIDED 2
#define CORNE_HT_LINGER 4
#define CORNE_HT_RELEASE 8
struct corne_ht_values{int32_t v[7];};
struct behavior_hold_tap_config{
    char *hold_behavior_dev,*tap_behavior_dev;
    int32_t tapping_term_ms,quick_tap_ms,require_prior_idle_ms,flavor;
    bool retro_tap,hold_while_undecided,hold_while_undecided_linger,hold_trigger_on_release;
    int32_t hold_trigger_key_positions_len,hold_trigger_key_positions[64];
};
struct device{const char *name;const struct behavior_hold_tap_config *config;};
static bool corne_ht_valid(const struct corne_ht_values *v){return v->v[0]>=1&&v->v[0]<=5000;}
static void ht_read_defaults(const struct behavior_hold_tap_config *c,struct corne_ht_values *v){memset(v,0,sizeof(*v));v->v[0]=c->tapping_term_ms;}
static struct zmk_behavior_binding mapped;
static const struct zmk_behavior_binding *zmk_keymap_get_layer_binding_at_idx(unsigned l,unsigned p){return l==0&&p==0?&mapped:NULL;}
#undef DEVICE_DT_NAME
#define HT_STRINGIFY_(n) #n
#define HT_STRINGIFY(n) HT_STRINGIFY_(n)
#define DEVICE_DT_NAME(n) HT_STRINGIFY(n)
#define DEVICE_DT_GET(n) (&n)
"""
HT_TEST=r"""
int main(void){
    int32_t req[15]={1,3,200,0,-1,0,0,0,0,0x74736574};
    int32_t out[10];const char *device;char label[25];
    assert(!corne_runtime_ht_get(0,out,&device,label)&&!out[0]);
    assert(!corne_runtime_ht_set(0,req)&&writes==1);
    assert(!corne_runtime_ht_get(0,out,&device,label)&&out[0]==1&&out[1]==1&&out[2]==3&&!strcmp(label,"test"));
    assert(!corne_runtime_ht_set(0,req)&&writes==1);
    struct behavior_hold_tap_config copy;
    assert(runtime_config(corneht0.config,&copy)==&copy&&copy.tapping_term_ms==200&&!strcmp(copy.hold_behavior_dev,"kp"));
    req[2]=333;fail=1;assert(corne_runtime_ht_set(0,req)==-EIO);fail=0;
    assert(!corne_runtime_ht_get(0,out,&device,label)&&out[3]==200);
    assert(!corne_runtime_ht_set(1,req));assert(copy.tapping_term_ms==200);
    assert(!corne_runtime_ht_get(1,out,&device,label)&&out[3]==333);
    memset(runtime_rows,0,sizeof(runtime_rows));
    assert(!runtime_ht_load("abcd/1",disklen,read_disk,NULL));
    assert(!corne_runtime_ht_get(1,out,&device,label)&&out[3]==333&&out[0]);
    mapped.behavior_dev="corneht1";assert(corne_runtime_ht_clear(1)==-EBUSY);
    mapped.behavior_dev=NULL;assert(!corne_runtime_ht_clear(1));
    assert(!corne_runtime_ht_get(1,out,&device,label)&&!out[0]);
    req[0]=999;assert(corne_runtime_ht_set(0,req)==-EINVAL);req[0]=1;
    req[9]=0x01010101;assert(corne_runtime_ht_set(0,req)==-EINVAL);
    puts("Runtime Hold-Tap: allocation, native targets, immutable press snapshot, independent slots, write failure, reload, bound deletion and validation OK");
}
"""
FLASH_STUB=r"""
#define CORNE_FLASH_FIELDS 7u
#define CORNE_FLASH_PROFILES 7u
#define CONFIG_WS2812_WIDGET_BATTERY_COLOR_CRITICAL 0xff0000
#define CONFIG_WS2812_WIDGET_BATTERY_REMINDER_COLOR 0xff3300
#define CONFIG_WS2812_WIDGET_BATTERY_FADE_IN_MS 100
#define CONFIG_WS2812_WIDGET_BATTERY_HOLD_MS 500
#define CONFIG_WS2812_WIDGET_BATTERY_FADE_OUT_MS 100
#define CONFIG_WS2812_WIDGET_BATTERY_BLINK_PAUSE_MS 100
#define CONFIG_WS2812_WIDGET_BATTERY_CRITICAL_REPEAT_COUNT 3
#define CONFIG_WS2812_WIDGET_BATTERY_REMINDER_REPEAT_COUNT 1
#define CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL 10
#define CONFIG_WS2812_WIDGET_BATTERY_REMINDER 1
#define CONFIG_WS2812_WIDGET_BATTERY_REMINDER_INTERVAL_MS 60000
static int refreshes;
static void refresh_battery_reminder(void){refreshes++;}
"""
FLASH_TEST=r"""
int main(void){
    int32_t a[7],b[7];assert(!corne_flash_get(0,false,a)&&a[0]==0xffffff);
    assert(!corne_flash_get(1,false,b)&&b[0]==0xff0000);
    a[0]=0x112233;a[2]=321;assert(!corne_flash_set(0,a)&&writes==1);
    assert(!corne_flash_get(1,false,b)&&b[0]==0xff0000&&b[2]==500);
    struct indicator_request r={.kind=LAYER};
    r=corne_flash_apply(0,r);assert(r.color.r==0x11&&r.hold_ms==321&&r.repeat_count==1);
    a[2]=900;fail=1;assert(corne_flash_set(0,a)==-EIO);fail=0;
    assert(!corne_flash_get(0,false,b)&&b[2]==321);
    memset(flash_profiles,0,sizeof(flash_profiles));flash_load("p0",disklen,read_disk,NULL);
    assert(!corne_flash_get(0,false,b)&&b[2]==321);
    assert(!corne_flash_reset(0));assert(!corne_flash_get(0,false,b)&&b[0]==0xffffff);
    assert(!corne_flash_get(6,false,b)&&b[0]==1&&b[1]==10);
    b[0]=0;b[1]=15;b[3]=120000;assert(!corne_flash_set(6,b)&&refreshes==1);
    assert(!corne_low_battery_enabled()&&!corne_low_battery_reminder_enabled()&&corne_low_battery_threshold()==15);
    b[1]=99;assert(corne_flash_set(6,b)==-ERANGE);
    assert(!corne_flash_reset(6)&&corne_low_battery_enabled());
    assert(!corne_flash_get(4,false,b));b[6]=0;assert(!corne_flash_set(4,b));
    assert(!corne_flash_apply(4,r).repeat_count);
    puts("Flash profiles: independent colors/timing, persistence/reload, failed save, defaults, low-battery disable and threshold OK");
}
"""
def test_ble_startup():
    # Exercise the real source transformations on the exact pinned
    # ZMK function anchors. The firmware still uses stock BLE policy.
    import tempfile,subprocess
    main=restore_startup_order("int main(void) {\n    settings_subsys_init();\n    settings_load();\n    return 0;\n}\n")
    assert main.index('settings_subsys_init()')<main.index('corne_factory_before_settings_load()')<main.index('settings_load();')
    assert main.count('settings_subsys_init()')==1
    stock="""static void zmk_ble_ready(int err) {
    LOG_DBG("ready? %d", err);
    if (err) {
        LOG_ERR("Bluetooth init failed (err %d)", err);
        return;
    }

    update_advertising();
}"""
    source=ble_startup_retry(stock)
    adapter=r"""
#include <assert.h>
#include <stdint.h>
#define ZMK_BLE_PROFILE_COUNT 5
#define LOG_DBG(...) do {} while (0)
#define LOG_ERR(...) do {} while (0)
#define ARG_UNUSED(x) (void)(x)
#define K_MSEC(x) (x)
struct k_work {int unused;};
#define K_WORK_DELAYABLE_DEFINE(name,fn) struct k_work name
static int active_profile, attempts, failures, scheduled;
static int update_advertising(void){attempts++;return failures>0?(failures--,-1):0;}
static int k_work_reschedule(struct k_work *w,int delay){assert(delay==500);scheduled++;return 0;}
"""
    cases=r"""
int main(void){
    active_profile=3;zmk_ble_ready(0);assert(active_profile==3&&attempts==1&&!scheduled);
    active_profile=9;zmk_ble_ready(0);assert(active_profile==0&&attempts==2&&!scheduled);
    zmk_ble_ready(-1);assert(attempts==2&&!scheduled);
    failures=10;attempts=scheduled=0;zmk_ble_ready(0);
    assert(attempts==1&&scheduled==1);
    for(int i=0;i<4;i++)corne_adv_retry(&corne_adv_retry_work);
    assert(attempts==5&&scheduled==4&&!corne_adv_retries);
    failures=1;attempts=scheduled=0;zmk_ble_ready(0);
    corne_adv_retry(&corne_adv_retry_work);
    assert(attempts==2&&scheduled==1);
}
"""
    compile_run('v22-ble-startup',adapter+source+cases)
    conf=(ROOT/'config/eyelash_corne.conf').read_text().splitlines()
    assert 'CONFIG_THREAD_RUNTIME_STATS=n' in conf
    assert not any(l.startswith('CONFIG_SCHED_THREAD_USAGE') and l.endswith('=y') for l in conf)
    assert 'CONFIG_SYS_HEAP_RUNTIME_STATS=y' in conf
    recovery=(ROOT/'dya/v21/final/recovery.c').read_text()
    assert 'SYS_INIT(' not in recovery and 'settings_subsys_init();' not in recovery
    ready=recovery[recovery.index('void corne_recovery_peer_ready'):recovery.index('static int send_reset')]
    # Boot and reconnect cannot re-arm an unfinished reset automatically.
    peer=ready.split('/* This path')[0]
    boot=ready[ready.index('void corne_recovery_boot_ready'):]
    assert 'k_sem_give' not in peer and 'k_sem_give' not in boot
    print('BLE startup: normal settings order, bounded retries, invalid-profile guard, no automatic reset replay, CPU stats off')

def test_post_build_verifier():
    import tempfile
    import install_v18 as install
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)
        power=install.power_sources(base)
        for p,data in power.items():
            p.parent.mkdir(parents=True,exist_ok=True)
            p.write_bytes(data)
        widget=base/'zmk-ws2812-driver/src/widget.c'
        stock=power[widget]
        v21=extend_widget(stock.decode()).encode()
        v22=flash_widget(v21.decode()).encode()
        assert stock!=v21 and v21!=v22
        def reject(role,extended,path):
            try:install.verify(base,role,extended)
            except RuntimeError as exc:
                assert 'integrated power source mismatch' in str(exc)
                assert str(path) in str(exc)
            else:raise AssertionError('Modified or stale source accepted: '+str(path))
        for role in (False,True):
            widget.write_bytes(stock)
            install.verify(base,role)
            reject(role,True,widget)
            widget.write_bytes(v21)
            reject(role,True,widget)
            widget.write_bytes(v22)
            install.verify(base,role,True)
            reject(role,False,widget)
            widget.write_bytes(v22+b'\n/* Unexpected source change */\n')
            reject(role,True,widget)
            widget.write_bytes(v22)
            for other,data in power.items():
                if other==widget:continue
                other.write_bytes(data+b'\n/* Unexpected source change */\n')
                reject(role,True,other)
                other.write_bytes(data)
            install.verify(base,role,True)
            assert widget.read_bytes()==v22
        widget.unlink()
        reject(True,True,widget)
    print('Post-build verifier: correct V22 accepted, V20/V21, damaged and missing sources rejected for both roles')

def main():
    test_ble_startup()
    test_post_build_verifier()
    r=(ROOT/'dya/v21/final/recovery.c').read_text()
    constants=r[r.index('#define RESET_PENDING'):r.index('static struct reset_record record=')]
    boot=r[r.index('static bool valid_record'):r.index('static int commit(')]
    compile_run('v22-factory',FACTORY_STUB+constants+boot+FACTORY_TEST)
    devices=''.join(f'static const struct behavior_hold_tap_config cfg{i}={{.hold_behavior_dev="none",.tap_behavior_dev="none",.tapping_term_ms=200}};\nstatic const struct device corneht{i}={{"corneht{i}",&cfg{i}}};\n' for i in range(32))
    compile_run('v22-ht',STUB+HT_STUB+devices+fragment(SRC/'runtime_ht.inc')+HT_TEST)
    compile_run('v22-flash',STUB+WIDGET_ADAPTER+body('widget_style.inc')+FLASH_STUB+fragment(SRC/'flash_profiles.inc')+FLASH_TEST)
    keymap=(ROOT/'config/eyelash_corne.keymap').read_bytes()
    effective=runtime_keymap(keymap)
    assert effective.startswith(keymap) and len(re.findall(rb'corneht\d+:',effective))==32
    widget=flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text()))
    for x in ('corne_flash_apply','corne_low_battery_threshold','corne_low_battery_enabled'):
        assert x in widget
    rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
    assert all(f'case {i}:' in rpc for i in range(49))
    print('Source integration: 32 native slots, independent widget profiles and additive RPC cases OK')
if __name__=='__main__':main()
