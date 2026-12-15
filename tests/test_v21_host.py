#!/usr/bin/env python3
"""Host checks of production V21 validation, Hold-Tap and source packaging.
Not a replacement for ARM compile or electrical tests.
"""
import importlib.util
from pathlib import Path
import re
import subprocess
import tempfile
import zlib
import sys
import yaml
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21'
spec=importlib.util.spec_from_file_location('v21',ROOT/'scripts/install_v21.py')
v21=importlib.util.module_from_spec(spec); spec.loader.exec_module(v21)

C=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define K_FOREVER 0
#define K_MUTEX_DEFINE(n) int n
#define DT_DRV_INST(n) n
#define DEVICE_DT_GET(n) (&devices[n])
#define DT_INST_FOREACH_STATUS_OKAY(fn) fn(0) fn(1)
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
struct k_spinlock { int dummy; };
typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *p) {(void)p;return 0;}
static void k_spin_unlock(struct k_spinlock *p,int k){(void)p;(void)k;}
static void k_mutex_lock(int *p,int k){(void)p;(void)k;}
static void k_mutex_unlock(int *p){(void)p;}
struct behavior_hold_tap_config {
    int32_t tapping_term_ms,quick_tap_ms,require_prior_idle_ms,flavor;
    bool retro_tap,hold_while_undecided,hold_while_undecided_linger,hold_trigger_on_release;
    const char *hold_behavior_dev,*tap_behavior_dev;
    int32_t hold_trigger_key_positions_len; uint8_t hold_trigger_key_positions[64];
};
struct active_hold_tap { struct behavior_hold_tap_config corne_snapshot; };
struct device {const char *name; const void *config;};
static const struct behavior_hold_tap_config original={220,150,150,1,0,0,0,0,"kp_once","kp",3,{0,26,41}};
static const struct behavior_hold_tap_config second={200,-1,-1,0,0,0,0,0,"kp","kp",0,{0}};
static const struct device devices[]={{"edit_ht",&original},{"mt",&second}};
static int failure,save_count,delete_count;
static bool sleeping;
static unsigned char stored[28];
static char stored_key[48];
bool corne_activity_sleep_transition(void){return sleeping;}
typedef ssize_t (*settings_read_cb)(void *,void *,size_t);
static int settings_name_steq(const char *name,const char *prefix,const char **next) {
    size_t n=strlen(prefix); if(strncmp(name,prefix,n) || name[n]!='/')return 0;
    *next=name+n+1;return 1;
}
static int settings_save_one(const char *key,const void *v,size_t len){
    if(failure)return -EIO; assert(len==sizeof(stored));memcpy(stored,v,len);
    snprintf(stored_key,sizeof(stored_key),"%s",key);save_count++;return 0;
}
static int settings_delete(const char *key){if(failure)return -EIO;assert(!strcmp(key,stored_key));delete_count++;return 0;}
static ssize_t read_record(void *arg,void *buf,size_t len){memcpy(buf,arg,len);return len;}
#include "hold_tap_runtime.inc"
int main(void){
    struct corne_ht_values v,defaults; const char *n,*h,*t;
    struct active_hold_tap a,b;
    assert(corne_ht_count()==2);
    assert(!corne_ht_get(0,0,&v,&n,&h,&t));assert(!strcmp(n,"edit_ht"));assert(!strcmp(h,"kp_once"));
    assert(v.v[0]==220 && ((uint32_t)v.v[5]&(1u<<26)) && ((uint32_t)v.v[6]&(1u<<9)));
    defaults=v;
    assert(corne_ht_snapshot(&a,&original)==&original);
    v.v[0]=300;assert(!corne_ht_set(0,&v));assert(save_count==1);
    assert(!corne_ht_set(0,&v));assert(save_count==1);
    const struct behavior_hold_tap_config *p=corne_ht_snapshot(&a,&original);
    assert(p==&a.corne_snapshot && p->tapping_term_ms==300);
    v.v[0]=350; assert(!corne_ht_set(0,&v));assert(save_count==2);
    assert(p->tapping_term_ms==300);
    assert(corne_ht_snapshot(&b,&original)->tapping_term_ms==350);
    assert(corne_ht_snapshot(&a,&second)==&second);
    failure=1;v.v[0]=400;assert(corne_ht_set(0,&v)==-EIO);
    assert(corne_ht_snapshot(&b,&original)->tapping_term_ms==350);
    assert(corne_ht_reset(0)==-EIO);failure=0;
    sleeping=true;assert(corne_ht_set(0,&v)==-EBUSY);assert(corne_ht_reset(0)==-EBUSY);sleeping=false;
    assert(!corne_ht_reset(0));assert(delete_count==1);
    assert(corne_ht_snapshot(&a,&original)==&original);
    assert(!corne_ht_reset(0));assert(delete_count==1);
    assert(!ht_load("bad/0",sizeof(stored),read_record,stored));assert(corne_ht_snapshot(&a,&original)==&original);
    assert(!ht_load("0123456789abcdef/0",sizeof(stored),read_record,stored));
    assert(corne_ht_snapshot(&a,&original)->tapping_term_ms==350);
    assert(!ht_load("0123456789abcdef/0",1,read_record,stored));assert(corne_ht_snapshot(&a,&original)==&original);
    v=defaults;v.v[0]=0;assert(corne_ht_set(0,&v)==-EINVAL);
    v=defaults;v.v[4]=CORNE_HT_LINGER;assert(!corne_ht_valid(&v));
    v=defaults;v.v[4]=CORNE_HT_RETRO|CORNE_HT_UNDECIDED;assert(!corne_ht_valid(&v));
    assert(corne_ht_get(2,0,&v,&n,&h,&t)==-ENOENT);
    int32_t rgb[7]={0,0,0,0,100,1,10},out[7];unsigned checked=0;
    for(int on=0;on<2;on++)for(int e=0;e<=36;e++)for(int hue=0;hue<=360;hue+=10)for(int speed=1;speed<=5;speed++){
       rgb[0]=on;rgb[1]=e;rgb[2]=hue;rgb[5]=speed;assert(corne_rgb_valid(rgb));
       uint32_t a=corne_rgb_pack1(rgb),b=corne_rgb_pack2(rgb);
       assert((a&CORNE_V21_RGB_MASK)==CORNE_V21_RGB_TAG);corne_rgb_unpack(a,b,out);
       assert(!memcmp(rgb,out,sizeof(rgb)));checked++;
    }
    rgb[1]=40;assert(!corne_rgb_valid(rgb));rgb[1]=36;rgb[6]=9;assert(!corne_rgb_valid(rgb));
    printf("Hold-Tap: defaults, persistence, failure, reset, sleep, immutable press snapshot OK; RGB %u round trips OK\n",checked);
    return 0;
}
'''
def run_c():
    with tempfile.TemporaryDirectory() as td:
        p=Path(td); (p/'zephyr/settings').mkdir(parents=True);(p/'zephyr/settings/settings.h').write_text('')
        (p/'corne_v21_identity.h').write_text('#define CORNE_HT_IDENTITY "0123456789abcdef"\n')
        (p/'test.c').write_text(C)
        subprocess.run(['cc','-std=c11','-O2','-I',str(p),'-I',str(SRC),str(p/'test.c'),'-o',str(p/'test')],check=True)
        subprocess.run([str(p/'test')],check=True)

def source_test():
    # Real pipeline prepends DYA includes and appends the 32 runtime slots.
    # Exercise that layout (not only identical copies from the repository).
    keymap=(ROOT/'config/eyelash_corne.keymap').read_bytes()
    lines=keymap.splitlines(keepends=True)
    effective=v21.runtime_keymap(b''.join(lines[:5])+b'#include <behaviors/runtime_macro.dtsi>\n'+b''.join(lines[5:]))
    with tempfile.TemporaryDirectory() as td:
        base=Path(td);(base/'config').mkdir()
        (base/'config/eyelash_corne.keymap').write_bytes(effective)
        (base/'config/eyelash_corne.conf').write_bytes(
            (ROOT/'config/eyelash_corne.conf').read_bytes()+b'\nCONFIG_ZMK_DEFAULT_LAYER_STUDIO_RPC=y\n')
        code,hashes,raw,packed=v21.source_table(base,effective)
        driver=r"""
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "snapshot.inc"
int main(void) {
    for(size_t i=0;i<sizeof(corne_v21_sources)/sizeof(corne_v21_sources[0]);i++){
        const struct corne_v21_source *s=&corne_v21_sources[i];
        uint8_t out[193],expected[193];size_t total=s->size;
        assert(corne_v21_source_read(s,total,out,sizeof(out))==0);
        assert(corne_v21_source_read(s,total+1,out,sizeof(out))==0);
        for(size_t off=0;off<total;off++){
            size_t n=total-off<sizeof(out)?total-off:sizeof(out);
            assert(corne_v21_source_read(s,off,out,0)==0);
            assert(corne_v21_source_read(s,off,out,sizeof(out))==n);
            size_t skip=off,got=0;
            for(size_t j=0;j<s->count&&got<n;j++){
                for(size_t k=0;k<s->parts[j].size&&got<n;k++){
                    if(skip)skip--;else expected[got++]=s->parts[j].data[k];
                }
            }
            assert(got==n&&!memcmp(out,expected,n));
        }
        printf("%s %zu\n",s->name,total);
        for(size_t off=0;off<total;){
            size_t n=corne_v21_source_read(s,off,out,sizeof(out));
            assert(n);fwrite(out,1,n,stdout);off+=n;
        }
    }
}
"""
        (base/'snapshot.inc').write_text(code);(base/'check.c').write_text(driver)
        subprocess.run(['cc','-std=c11','-O2','-Wall','-Wextra','-Werror',
                        str(base/'check.c'),'-o',str(base/'check')],check=True)
        data=subprocess.check_output([str(base/'check')])
        originals=[]
        for name,expected in hashes.items():
            header,data=data.split(b'\n',1)
            file,size=header.decode().split()
            assert file==name
            n=int(size);stream,data=data[:n],data[n:]
            decoded=zlib.decompress(stream)
            assert v21.digest(decoded)==expected
            originals.append(decoded)
        assert not data and len(originals)==7
        old=sum(len(zlib.compress(x,9)) for x in originals)
        assert raw>old>packed>0
        assert old-packed>10000, (old,packed)
        print(f'Source snapshot: 7 exact round trips, {old} -> {packed} unique bytes')
    try: v21.once('no anchor','missing','new')
    except RuntimeError: pass
    else: raise AssertionError('missing anchor accepted')
    try: v21.once('x x','x','y')
    except RuntimeError: pass
    else: raise AssertionError('duplicate anchor accepted')
    # Four original UF2 jobs must remain present.
    matrix=yaml.safe_load((ROOT/'build.yaml').read_text())['include']
    assert len(matrix)==4
    assert {x['shield'] for x in matrix}=={'eyelash_corne_left nice_view','eyelash_corne_right nice_view','settings_reset'}
    workflow=(ROOT/'.github/workflows/build.yml').read_text()
    assert 'test_v21_host.py' in workflow and 'install_v21.py' in workflow
    assert 'CONFIG_BT_CTLR_TX_PWR_DBM=4' in workflow and 'CONFIG_BT_CTLR_TX_PWR_DBM=8' in workflow
    print('Workflow: four jobs retained; strict anchor rejection OK')

MONITOR_STUB = r"""
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <assert.h>
struct k_spinlock { int unused; };
typedef int k_spinlock_key_t;
static inline int k_spin_lock(struct k_spinlock *p){(void)p;return 0;}
static inline void k_spin_unlock(struct k_spinlock *p,int k){(void)p;(void)k;}
typedef int atomic_t;
static inline int atomic_get(atomic_t *p){return *p;}
static inline int atomic_set(atomic_t *p,int v){int old=*p;*p=v;return old;}
static inline int atomic_clear(atomic_t *p){return atomic_set(p,0);}
struct k_work {void (*fn)(struct k_work *);};
struct k_timer {void (*fn)(struct k_timer *);bool active;};
#define K_WORK_DEFINE(name,fn) struct k_work name={fn}
#define K_TIMER_DEFINE(name,fn,stop) struct k_timer name={fn,false}
#define K_SECONDS(s) ((s)*1000)
static int starts,stops,submissions;
static int64_t now;
static inline int64_t k_uptime_get(void){return now;}
static inline int k_work_submit(struct k_work *w){(void)w;submissions++;return 1;}
static inline void k_timer_start(struct k_timer *t,int a,int b){
    assert(a==2000 && b==2000);t->active=true;starts++;
}
static inline void k_timer_stop(struct k_timer *t){t->active=false;stops++;}
enum zmk_activity_state { ZMK_ACTIVITY_ACTIVE,ZMK_ACTIVITY_IDLE,ZMK_ACTIVITY_SLEEP };
static enum zmk_activity_state activity=ZMK_ACTIVITY_ACTIVE;
static inline enum zmk_activity_state zmk_activity_get_state(void){return activity;}
typedef int zmk_event_t;
#define ZMK_EV_EVENT_BUBBLE 0
#define ZMK_LISTENER(name,fn)
#define ZMK_SUBSCRIPTION(name,event)
"""
MONITOR_TEST = r"""
#include <stdio.h>
#include "stub.h"
static bool sleeping;
bool corne_activity_sleep_transition(void){return sleeping;}
#include "watchdog.c"
#include "diagnostics.c"
int main(void) {
    int32_t v[6];
    assert(!corne_v21_watchdog_enabled() && starts==0);
    listener(NULL);
    assert(starts==0 && submissions==0);
    assert(corne_v21_watchdog_configure(3)==-EINVAL);
    assert(!corne_v21_watchdog_configure(1) && starts==1);
    now=2000;tick(&corne_v21_monitor);assert(submissions==1);
    now=10000;tick(&corne_v21_monitor);assert(corne_v21_watchdog_incidents()==1);
    now=12000;tick(&corne_v21_monitor);assert(corne_v21_watchdog_incidents()==1);
    heartbeat(&corne_v21_heartbeat);
    now=14000;assert(!corne_v21_watchdog_configure(1));assert(starts==1);
    now=15000;tick(&corne_v21_monitor);assert(corne_v21_watchdog_enabled());
    activity=ZMK_ACTIVITY_IDLE;listener(NULL);assert(!corne_v21_watchdog_enabled());
    assert(corne_v21_watchdog_mode()==1);
    now=30000;activity=ZMK_ACTIVITY_ACTIVE;listener(NULL);
    assert(!corne_v21_watchdog_enabled() && corne_v21_watchdog_mode()==0);
    assert(!corne_v21_watchdog_configure(1));
    now=45000;tick(&corne_v21_monitor);
    assert(!corne_v21_monitor.active && corne_v21_watchdog_mode()==0);
    assert(!corne_v21_watchdog_configure(2));now+=60000;
    tick(&corne_v21_monitor);assert(corne_v21_watchdog_enabled());
    sleeping=true;tick(&corne_v21_monitor);assert(!corne_v21_monitor.active);
    sleeping=false;listener(NULL);assert(corne_v21_watchdog_enabled());
    assert(!corne_v21_watchdog_configure(0));assert(!corne_v21_monitor.active);
    int count=submissions;now+=100000;tick(&corne_v21_monitor);assert(submissions==count);

    corne_v21_diag_event(2,true);
    assert(!corne_v21_diag_get(2,v) && v[0]==0 && !v[2]);
    corne_v21_diag_capture(true,true);
    corne_v21_diag_event(2,true);now+=4;corne_v21_diag_event(2,false);
    assert(!corne_v21_diag_get(2,v) && v[0]==1 && v[1]==1 && v[2]==1 && v[3]==4 && v[4]==1);
    now+=1;corne_v21_diag_event(2,false);
    assert(!corne_v21_diag_get(2,v) && v[5]==1);
    now+=15000;corne_v21_diag_event(2,true);
    assert(!corne_v21_diag_get(2,v) && v[0]==1 && v[1]==2 && !v[2]);
    corne_v21_diag_capture(true,false);
    corne_v21_diag_event(2,true);
    assert(!corne_v21_diag_get(2,v) && v[0]==2 && v[3]==-1);
    corne_v21_diag_capture(false,true);
    assert(!corne_v21_diag_get(2,v) && v[0]==0 && v[1]==0 && !v[2] && v[4]==0);
    assert(corne_v21_diag_get(64,v)==-ERANGE);
    assert((CORNE_V21_MONITOR_TAG & CORNE_V21_RGB_MASK)!=CORNE_V21_RGB_TAG);
    uint8_t names[96];int32_t batch[15];uint32_t remaining,dropped;
    corne_trace_control(2);
    corne_trace_note(0,2,0,true,0,0,0,"off",now);
    assert(corne_trace_read(batch,names,&remaining,&dropped)==0);
    corne_trace_control(1);
    for(unsigned i=0;i<70;i++)corne_trace_note(1,i,3,true,10,20,-1,"test",now+i);
    assert(corne_trace_read(batch,names,&remaining,&dropped)==3&&remaining==61&&dropped==6);
    assert(((batch[1]>>5)&65535)==6&&batch[2]==10&&batch[3]==20&&batch[4]==-1&&names[0]=='t');
    corne_trace_control(2);now+=15000;
    corne_trace_note(0,2,0,true,0,0,0,"expired",now);
    assert(corne_trace_read(batch,names,&remaining,&dropped)==0&&dropped==0);
    corne_trace_control(1);corne_trace_note(0,2,0,false,0,0,0,0,now);
    corne_trace_control(0);corne_trace_note(0,2,0,true,0,0,0,0,now);
    assert(corne_trace_read(batch,names,&remaining,&dropped)==1&&remaining==0);
    puts("V35 trace: disabled boot, bounded FIFO, overflow, lease expiry, stop OK");
    puts("Monitor: OFF boot, renew, expiry, idle, sleep, continuous, stop; diagnostic lease and counters OK");
    return 0;
}
"""
def run_monitor_c():
    with tempfile.TemporaryDirectory() as td:
        p=Path(td); (p/'stub.h').write_text(MONITOR_STUB)
        for name in ('zephyr/kernel.h','zephyr/sys/atomic.h','zmk/activity.h',
                     'zmk/event_manager.h','zmk/events/activity_state_changed.h'):
            q=p/name;q.parent.mkdir(parents=True,exist_ok=True);q.write_text('#include "stub.h"\n')
        (p/'corne_v21_monitor_policy.h').write_bytes((SRC/'monitor_policy.h').read_bytes())
        (p/'corne_trace.h').write_bytes((ROOT/'dya/v35/trace.h').read_bytes())
        (p/'test.c').write_text(MONITOR_TEST)
        subprocess.run(['cc','-std=c11','-O2','-I',str(p),'-I',str(SRC),str(p/'test.c'),'-o',str(p/'test')],check=True)
        subprocess.run([str(p/'test')],check=True)


def rpc_logging_test():
    # Prevent recurrence of the missing log module in the V21.1 ARM log.
    source = (SRC / "corne_v21_rpc.c").read_text()
    def check(s):
        include = s.index("#include <zephyr/logging/log.h>")
        decl = s.index("LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);")
        macro = s.index("ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(corne__v21,")
        assert include < decl < macro, "Logging declaration must precede RPC macro"
    check(source)
    try:
        check(source.replace("LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);", ""))
    except (ValueError, AssertionError):
        pass
    else:
        raise AssertionError("Missing logging declaration accepted")
    print("RPC logging: declaration precedes macro; missing declaration rejected")

if __name__=='__main__':
    run_c();source_test();run_monitor_c();rpc_logging_test()
