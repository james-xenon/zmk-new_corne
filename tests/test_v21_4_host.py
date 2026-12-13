#!/usr/bin/env python3
"""Test the real display-policy and label-reset source with minimal host adapters.
Not an ARM compile or a test of physical LED rails/BLE delivery."""
from pathlib import Path
from test_v21_3_host import STUB, body, compile_run, extend_widget
ROOT=Path(__file__).resolve().parents[1]
ADAPTER=r'''
#define CONFIG_WS2812_IDLE_TIMER 1
#define CONFIG_WS2812_IDLE_TIMEOUT_MINUTES 15
#define CONFIG_WS2812_WIDGET_ENABLED_ON_START 1
static bool idle_timer_enabled=true,widget_enabled=true;
static uint32_t idle_timeout_minutes=15;
static int resets,cancels,wakes,changes,idle_work;
static unsigned irq_lock(void){return 0;}
static void irq_unlock(unsigned key){(void)key;}
static void ws2812_idle_timer_reset(void){resets++;}
static int k_work_cancel_delayable(int *work){cancels++;return 0;}
static int ws2812_set_idle_display_local(bool off){assert(!off);wakes++;return 0;}
static void ws2812_set_indication_enabled(bool enabled){widget_enabled=enabled;changes++;}
'''
POLICY_TEST=r'''
int main(void){
    int32_t v[3];int32_t request[]={1,25,0};int32_t off[]={0,25,0};int32_t invalid[]={1,61,0};
    assert(!corne_widget_policy_get(0,v)&&v[0]==1&&v[1]==15&&v[2]==1);
    assert(corne_widget_policy_get(3,v)==-EINVAL);
    assert(corne_widget_policy_set(invalid)==-ERANGE&&!writes&&!resets);
    fail=1;assert(corne_widget_policy_set(request)==-EIO);fail=0;
    assert(!corne_widget_policy_get(0,v)&&v[1]==15&&!writes&&!resets);
    sleeping=true;assert(corne_widget_policy_set(request)==-EBUSY&&!writes);sleeping=false;
    assert(!corne_widget_policy_set(request)&&writes==1&&resets==1&&changes==1);
    assert(!corne_widget_policy_get(0,v)&&v[1]==25&&v[2]==0);
    assert(!corne_widget_policy_set(request)&&writes==1&&resets==1&&changes==1);
    assert(!corne_widget_policy_set(off)&&writes==2&&cancels==1&&wakes==1);
    /* Physical controls keep their V20 volatile semantics. */
    idle_timeout_minutes=30;assert(!corne_widget_policy_get(0,v)&&v[1]==30);
    assert(!corne_widget_policy_get(2,v)&&v[1]==25);
    /* Reboot restores saved policy with no new work scheduled by load. */
    idle_timer_enabled=true;idle_timeout_minutes=15;widget_enabled=true;corne_policy_has_saved=false;
    assert(!corne_policy_load("values",disklen,read_disk,NULL));
    assert(!corne_widget_policy_get(0,v)&&!v[0]&&v[1]==25&&!v[2]);
    assert(resets==1&&cancels==1&&changes==1);
    assert(!corne_widget_policy_reset()&&deletes==1&&resets==2&&changes==2);
    assert(!corne_widget_policy_get(0,v)&&v[0]==1&&v[1]==15&&v[2]==1);
    assert(!corne_widget_policy_reset()&&deletes==1&&resets==2&&changes==2);
    puts("widget policy: defaults, validation, persistence failure, sleep, explicit save, no redundant work, load and reset OK");
}
'''
LABEL_STUB=r'''
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#define ZMK_BLE_PROFILE_COUNT 5
#define PROFILE_SETTINGS "corne_ble_v1"
#define NAME_SIZE 32
struct label_record {uint8_t type;uint8_t addr[6];char name[NAME_SIZE];};
static struct label_record labels[ZMK_BLE_PROFILE_COUNT];
static int deletes,fail_slot=-1;
static int settings_delete(const char *key){
    int slot=-1;assert(sscanf(key,PROFILE_SETTINGS "/p%02d",&slot)==1);assert(slot>=0&&slot<5);
    if(slot==fail_slot)return -EIO;
    deletes++;return 0;
}
'''
LABEL_TEST=r'''
int main(void){
    labels[0].addr[0]=1;strcpy(labels[0].name,"first");
    labels[3].addr[1]=4;strcpy(labels[3].name,"other");
    fail_slot=3;assert(corne_v21_ble_labels_reset()==-EIO&&deletes==1);
    assert(!labels[0].name[0]&&labels[3].name[0]);
    fail_slot=-1;assert(!corne_v21_ble_labels_reset()&&deletes==2);
    assert(!labels[3].name[0]);assert(!corne_v21_ble_labels_reset()&&deletes==2);
    puts("BLE labels: exact private settings keys only, partial failure and retry, no redundant deletion OK");
}
'''
def main():
    compile_run('policy',STUB+ADAPTER+body('widget_policy.inc')+POLICY_TEST)
    src=(ROOT/'dya/v17/corne_ble_rpc.c').read_text()
    fn=src.split('int corne_v21_ble_labels_reset(void){',1)[1].split('\nstatic struct zmk_rpc_custom_subsystem_meta',1)[0]
    compile_run('labels',LABEL_STUB+'int corne_v21_ble_labels_reset(void){'+fn+LABEL_TEST)
    widget=extend_widget((ROOT/'patches/ws2812_widget.c').read_text())
    assert widget.count('#include "corne_widget_policy.inc"')==1
    assert widget.index('void ws2812_set_indication_enabled(')<widget.index('#include "corne_widget_policy.inc"')
    rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text();header=(ROOT/'dya/v21/corne_v21.h').read_text()
    for op in (29,30):assert f'case {op}:' in rpc
    assert '#define CORNE_RESET_ALL 262143u' in header
    for bit in (65536,131072):assert f'mask&{bit}u' in rpc
    assert 'r->values[5]=CORNE_RESET_ALL' in rpc and 'r->values[9]=255' in rpc
    assert 'bool writes=q.op==30' in rpc
    peer=(ROOT/'dya/v21/extended/peer.c').read_text()
    assert 'CORNE_PAGE(9)' in peer and 'else if(page==9){corne_widget_policy_get(0,v);}' in peer
    print('RPC integration anchors: policy capability, reset scopes, write guard, peer page, unchanged power engine')
if __name__=='__main__':main()
