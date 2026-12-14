#!/usr/bin/env python3
"""V21.5 source integration for pinned ZMK/Zephyr. Fail closed on anchor drift."""
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
FINAL=ROOT/'dya/v21/final'

def once(s,a,b):
    if s.count(a)!=1: raise RuntimeError('V21.5 unexpected anchor: '+a[:100])
    return s.replace(a,b,1)

def queue_hook(s,name,index):
    s=once(s,'K_MSGQ_DEFINE('+name+',','CORNE_MSGQ_DEFINE('+name+',')
    a='k_msgq_put(&'+name+','
    if a not in s: raise RuntimeError('V21.5 missing producer: '+name)
    return s.replace(a,f'corne_queue_put({index}, &{name},')

def central_hook(s):
    s=queue_hook(s,'peripheral_event_msgq',0)
    s=queue_hook(s,'zmk_split_central_split_run_msgq',1)
    s=once(s,'    slot->state = PERIPHERAL_SLOT_STATE_OPEN;', '    slot->state = PERIPHERAL_SLOT_STATE_OPEN;\n    if(index==0)corne_recovery_peer_lost();')
    s=once(s,'    LOG_DBG("[NOTIFICATION] data %p length %u", data, length);','    if(length!=POSITION_STATE_DATA_LEN)return BT_GATT_ITER_CONTINUE;\n    LOG_DBG("[NOTIFICATION] data %p length %u", data, length);')
    s=once(s,'    LOG_HEXDUMP_DBG(slot->position_state, POSITION_STATE_DATA_LEN, "data");','    LOG_HEXDUMP_DBG(slot->position_state, POSITION_STATE_DATA_LEN, "data");\n    if(peripheral_slot_index_for_conn(conn)==0)corne_recovery_remote_keys(slot->position_state);')
    s=once(s,'            slot->run_behavior_handle = bt_gatt_attr_value_handle(attr);','            slot->run_behavior_handle = bt_gatt_attr_value_handle(attr);\n            if(peripheral_slot_index_for_conn(conn)==0)corne_recovery_peer_ready();')
    return '#include "../../corne_final_api.h"\n'+s

def physical_hook(s):
    a='        raise_zmk_position_state_changed(\n            (struct zmk_position_state_changed){.source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,'
    return '#include "corne_final_api.h"\n'+once(s,a,'        corne_recovery_local_key(position,pressed);\n'+a)

def right_hook(s):
    return '#include "../../corne_final_api.h"\n'+queue_hook(s,'position_state_msgq',0)

def rgb_hook(s):
    s=once(s,'#include "../corne_v21.h"','#include "../corne_v21.h"\n#include "../corne_final_api.h"')
    a='#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\n    if (binding->param1 == CORNE_V21_POLICY_TAG) {'
    return once(s,a,'''#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if (binding->param1 == CORNE_QUEUE_TAG || binding->param1 == CORNE_RECOVERY_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if(!corne_activity_remote_allowed())return -EBUSY;
        if(binding->param1==CORNE_QUEUE_TAG)return corne_queue_remote((int32_t)binding->param2);
        return -ENOTSUP; /* V24 factory reset requires the confirmed control channel. */
    }
    if (binding->param1 == CORNE_V21_POLICY_TAG) {''')

def extend_final_plan(base,role,edits,cm):
    src=base/'zmk/app/src'
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,s):edits[p]=s.encode() if isinstance(s,str) else s
    for a,b in [('final_policy.h','corne_final_policy.h'),('final_api.h','corne_final_api.h'),('queues.c','corne_final_queues.c'),('link.c','corne_final_link.c'),('recovery.c','corne_final_recovery.c')]:
        p=src/b
        if p.exists() or p in edits:raise RuntimeError('V21.5 unexpected existing file '+str(p))
        put(p,(FINAL/a).read_bytes())
    p=src/'behaviors/behavior_rgb_underglow.c';put(p,rgb_hook(read(p)))
    p=src/'main.c';s=once(read(p),'#include <zephyr/settings/settings.h>','#include <zephyr/settings/settings.h>\n#include "corne_final_api.h"')
    a='    corne_static_boot_apply();' if role=='left' else '    settings_load();'
    put(p,once(s,a,a+'\n    corne_recovery_boot_ready();\n    corne_link_boot_ready();'))
    if role=='left':
        p=src/'split/bluetooth/central.c';put(p,central_hook(read(p)))
        p=src/'physical_layouts.c';put(p,physical_hook(read(p)))
    else:
        p=src/'split/bluetooth/service.c';put(p,right_hook(read(p)))
    return cm+'target_sources(app PRIVATE src/corne_final_queues.c src/corne_final_link.c src/corne_final_recovery.c)\n'
