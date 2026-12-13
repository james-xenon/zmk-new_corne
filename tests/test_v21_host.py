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
    int32_t hold_trigger_key_positions_len,hold_trigger_key_positions[64];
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
    rgb[1]=37;assert(!corne_rgb_valid(rgb));rgb[1]=36;rgb[6]=9;assert(!corne_rgb_valid(rgb));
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
    code,hashes,raw,packed=v21.source_table(ROOT)
    rows=re.findall(r'static const uint8_t source_\d+\[\] = \{(.*?)\};',code,re.S)
    assert len(rows)==7==len(hashes)
    for row,expected in zip(rows,hashes.values()):
        data=zlib.decompress(bytes(int(i) for i in re.findall(r'\d+',row)))
        assert v21.digest(data)==expected
    assert raw>packed>0
    print(f'Source snapshot: 7 round trips, {raw} -> {packed} bytes')
    try: v21.once('no anchor','missing','new')
    except RuntimeError: pass
    else: raise AssertionError('missing anchor accepted')
    try: v21.once('x x','x','y')
    except RuntimeError: pass
    else: raise AssertionError('duplicate anchor accepted')
    # Four original UF2 jobs must remain present.
    matrix=yaml.safe_load((ROOT/'build.yaml').read_text())['include']
    assert len(matrix)==4
    assert {x['shield'] for x in matrix}=={'eyelash_corne_left','eyelash_corne_right','settings_reset'}
    workflow=(ROOT/'.github/workflows/build.yml').read_text()
    assert 'test_v21_host.py' in workflow and 'install_v21.py' in workflow
    assert 'CONFIG_BT_CTLR_TX_PWR_DBM=4' in workflow and 'CONFIG_BT_CTLR_TX_PWR_DBM=8' in workflow
    print('Workflow: four jobs retained; strict anchor rejection OK')
if __name__=='__main__':
    run_c();source_test()
