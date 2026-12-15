#!/usr/bin/env python3
"""Host regression checks for V22. Not an ARM build or hardware simulation."""
from pathlib import Path
import re,sys
from test_v21_3_host import STUB,WIDGET_ADAPTER,body,compile_run
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21/v22'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v21_extended import extend_widget
from install_v22 import flash_widget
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
#define IS_ENABLED(x) 1
#define SYS_REBOOT_COLD 0
#define FIXED_PARTITION_ID(x) 9
#define K_FOREVER 0
struct k_mutex {int locked;};
struct k_mutex settings_lock;
static int k_mutex_lock(struct k_mutex *m,int t){assert(!m->locked);m->locked=1;return 0;}
static int k_mutex_unlock(struct k_mutex *m){assert(m->locked);m->locked=0;return 0;}
struct nvs_fs {bool ready;void *flash_device;size_t offset,sector_size,sector_count;};
struct flash_area {void *fa_dev;size_t fa_off,fa_size;};
static struct nvs_fs fs={true,(void*)1,0xec000,4096,8};
static struct flash_area area={(void*)1,0xec000,32768};
static int erase,boots,fail,open_error,storage_error;
static int settings_storage_get(void **p){assert(settings_lock.locked);*p=&fs;return storage_error;}
static int flash_area_open(int id,const struct flash_area **p){assert(id==9);*p=&area;return open_error;}
static void flash_area_close(const struct flash_area *p){assert(p==&area);}
static int nvs_clear(struct nvs_fs *p){assert(p==&fs&&settings_lock.locked);erase++;return fail;}
static void sys_reboot(int mode){assert(settings_lock.locked);boots++;}
"""
FACTORY_TEST=r"""
int main(void){
    /* Merely validating a partition must never write or reboot. */
    assert(factory_erase(false)==0&&!erase&&!boots&&!settings_lock.locked);
    fs.offset=0;assert(factory_erase(true)==-EINVAL&&!erase);fs.offset=0xec000;
    fs.sector_count=7;assert(factory_erase(true)==-EINVAL&&!erase);fs.sector_count=8;
    fs.flash_device=(void*)2;assert(factory_erase(true)==-EINVAL&&!erase);fs.flash_device=(void*)1;
    fs.ready=false;assert(factory_erase(true)==-EINVAL&&!erase);fs.ready=true;
    storage_error=-ENODEV;assert(factory_erase(true)==-ENODEV&&!erase);storage_error=0;
    open_error=-EIO;assert(factory_erase(true)==-EIO&&!erase);open_error=0;
    fail=-EIO;assert(factory_erase(true)==-EIO&&erase==1&&!boots&&!settings_lock.locked);fail=0;
    /* On real hardware reboot does not return. The adapter records it. */
    assert(factory_erase(true)==-EIO&&erase==2&&boots==1&&!settings_lock.locked);
    puts("Explicit factory erase: preflight, exact partition guards, serialized writes and reboot only after successful erase OK");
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
    int32_t hold_trigger_key_positions_len; uint8_t hold_trigger_key_positions[64];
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
    _Static_assert(sizeof(struct runtime_ht_record)==72,"persistent record ABI changed");
    _Static_assert(sizeof(((struct behavior_hold_tap_config *)0)->hold_trigger_key_positions)==64,
                   "V23 compact positions not modeled");
    req[7]=req[8]=-1; /* all 64 positions, including 63 */
    assert(!corne_runtime_ht_get(0,out,&device,label)&&!out[0]);
    assert(!corne_runtime_ht_set(0,req)&&writes==1);
    assert(!corne_runtime_ht_get(0,out,&device,label)&&out[0]==1&&out[1]==1&&out[2]==3&&!strcmp(label,"test"));
    assert(!corne_runtime_ht_set(0,req)&&writes==1);
    struct behavior_hold_tap_config copy;
    assert(runtime_config(corneht0.config,&copy)==&copy&&copy.tapping_term_ms==200&&!strcmp(copy.hold_behavior_dev,"kp"));
    assert(copy.hold_trigger_key_positions_len==64);
    for(unsigned i=0;i<64;i++)assert(copy.hold_trigger_key_positions[i]==i);
    assert(out[8]==-1&&out[9]==-1);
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
#define CORNE_FLASH_PROFILES 71u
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
static void reschedule_battery_reminder(void){refresh_battery_reminder();}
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
    assert(!corne_flash_get(70,false,b)&&b[6]==0);
    b[0]=0xabcdef;b[6]=1;assert(!corne_flash_set(70,b));
    assert(!corne_flash_get(70,false,a)&&a[0]==0xabcdef&&a[6]==1);
    assert(corne_flash_get(71,false,b)==-ERANGE);
    puts("Flash profiles: independent colors/timing, persistence/reload, failed save, defaults, low-battery disable and threshold OK");
}
"""
def test_ble_startup():
    installer=(ROOT/'scripts/install_v22.py').read_text()
    for forbidden in ("p=src/'ble.c'", "p=src/'main.c'", "p=src/'behavior.c'",
                      "settings_store.c", "patch_usage_auto_enable", "factory_commit_hook"):
        assert forbidden not in installer,forbidden
    conf=(ROOT/'config/eyelash_corne.conf').read_text().splitlines()
    assert 'CONFIG_ZMK_DISPLAY=y' in conf
    assert 'CONFIG_THREAD_RUNTIME_STATS=n' in conf
    assert 'CONFIG_SYS_HEAP_RUNTIME_STATS=n' in conf
    assert 'CONFIG_WS2812_WIDGET_SHOW_BATTERY_ON_START=n' in conf
    recovery=(ROOT/'dya/v21/final/recovery.c').read_text()
    assert 'SYS_INIT(' not in recovery and 'settings_load_subtree_direct(' not in recovery
    assert 'factory_before_settings' not in recovery
    assert 'BT_CONN_CB_DEFINE' not in recovery
    assert 'ignore_old_recovery' in recovery and 'settings_save_one(' not in recovery
    assert recovery.count('factory_erase(true)')==2
    assert 'advance(RESET_LEFT|RESET_ERASE|RESET_DONE)' not in recovery
    for match in re.finditer(r'void corne_recovery_boot_ready\(void\)\{([^}]+)\}',recovery):
        assert match.group(1).strip()=='atomic_set(&ready,1);'
    print('Native startup: no V22 core loader/advertising patches, no boot erase, no automatic reconnect erase, original display and RGB defaults, instrumentation off')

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
            reject(role,True,widget)
            from install_v28_2 import patch_widget
            final=patch_widget(v22.decode(),"left" if role else "right").encode()
            widget.write_bytes(final)
            install.verify(base,role,True)
            reject(role,False,widget)
            widget.write_bytes(final+b'\n/* Unexpected source change */\n')
            reject(role,True,widget)
            widget.write_bytes(final)
            for other,data in power.items():
                if other==widget:continue
                other.write_bytes(data+b'\n/* Unexpected source change */\n')
                reject(role,True,other)
                other.write_bytes(data)
            install.verify(base,role,True)
            assert widget.read_bytes()==final
        widget.unlink()
        reject(True,True,widget)
    print('Post-build verifier: correct V22 accepted, V20/V21, damaged and missing sources rejected for both roles')

def main():
    test_ble_startup()
    test_post_build_verifier()
    r=(ROOT/'dya/v21/final/recovery.c').read_text()
    erase_fn=r[r.index('extern struct k_mutex settings_lock;'):r.index('static void publish_locked(')]
    compile_run('v22-factory',FACTORY_STUB+erase_fn+FACTORY_TEST)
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
