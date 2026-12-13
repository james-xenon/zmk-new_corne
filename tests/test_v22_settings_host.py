#!/usr/bin/env python3
"""V22 regression: compile the real audited ZMK settings callbacks on host.
Tests the invalid-index defects and preserves the normal record formats.
Not a controller boot test.
"""
from pathlib import Path
import subprocess, sys, tempfile
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from port_v22_settings import guard_keymap, guard_ble
FIX=ROOT/'tests/fixtures/v22'

ADAPTER='\n#include <assert.h>\n#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include <stdio.h>\n#include <string.h>\n#include <errno.h>\n#include <sys/types.h>\n#define LOG_DBG(...) do {} while(0)\n#define LOG_WRN(...) do {} while(0)\n#define LOG_ERR(...) do {} while(0)\n#define LOG_HEXDUMP_DBG(...) do {} while(0)\n#define IS_ENABLED(x) (x)\n#define MIN(a,b) ((a)<(b)?(a):(b))\n#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))\n#define ZMK_KEYMAP_LAYERS_LEN 23\n#define ZMK_KEYMAP_LEN 48\n#define CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN 32\n#define ZMK_KEYMAP_LAYER_ID_INVAL UINT8_MAX\n#define CONFIG_ZMK_KEYMAP_LAYER_REORDERING 1\n#define CONFIG_ZMK_BEHAVIOR_LOCAL_IDS_IN_BINDINGS 1\n#define CONFIG_ZMK_SPLIT_BLE 1\n#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 1\n#define ZMK_SPLIT_BLE_PERIPHERAL_COUNT 1\n#define ZMK_BLE_PROFILE_COUNT 5\n#define BT_ADDR_LE_STR_LEN 30\ntypedef uint8_t zmk_keymap_layer_id_t;\ntypedef uint16_t zmk_behavior_local_id_t;\ntypedef ssize_t (*settings_read_cb)(void *,void *,size_t);\nstruct zmk_behavior_binding {uint16_t local_id; const char *behavior_dev;uint32_t param1,param2;};\nstruct __attribute__((packed)) zmk_behavior_binding_setting {uint16_t behavior_local_id;uint32_t param1,param2;};\nstatic char zmk_keymap_layer_names[ZMK_KEYMAP_LAYERS_LEN][CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN];\nstatic struct zmk_behavior_binding zmk_keymap[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN];\nstatic uint8_t settings_layer_orders[ZMK_KEYMAP_LAYERS_LEN];\nstatic uint8_t keymap_layer_orders[ZMK_KEYMAP_LAYERS_LEN];\nstatic const char *zmk_behavior_find_behavior_name_from_local_id(uint16_t id){return id==1?"kp":NULL;}\ntypedef struct {uint8_t type; uint8_t val[6];} bt_addr_le_t;\nstruct zmk_ble_profile {bt_addr_le_t peer;char name[15];};\nstatic struct zmk_ble_profile profiles[ZMK_BLE_PROFILE_COUNT];\nstatic bt_addr_le_t peripheral_addrs[ZMK_SPLIT_BLE_PERIPHERAL_COUNT];\nstatic uint8_t active_profile;\nstatic void bt_addr_le_to_str(const bt_addr_le_t *addr,char *str,size_t n){(void)addr;if(n)str[0]=0;}\nstatic bool settings_name_steq(const char *name,const char *key,const char **next){\n    size_t n=strlen(key);\n    if(strncmp(name,key,n))return false;\n    if(name[n]==\'/\'){*next=name+n+1;return true;}\n    if(name[n]==\'\\0\'){*next=NULL;return true;}\n    return false;\n}\nstatic unsigned calls;\nstruct record {const void *data;size_t len;bool short_read;};\nstatic ssize_t rd(void *arg,void *dest,size_t len){\n    struct record *r=arg; calls++;\n    if(r->short_read){if(len)memcpy(dest,r->data,1);return len?1:0;}\n    if(len>r->len)return -EIO;\n    memcpy(dest,r->data,len);return len;\n}\nstatic ssize_t observe_bad_pointer(void *arg,void *dest,size_t n){\n    (void)arg;(void)n;calls++;\n    /* The stock callback incorrectly passes an address outside the\n       array; do not actually write to it in the reproduction. */\n    assert((uintptr_t)dest >= (uintptr_t)zmk_keymap_layer_names+sizeof(zmk_keymap_layer_names));\n    return -EIO;\n}\n'
OLD_CASE='\nint main(void){\n    calls=0;\n    assert(keymap_handle_set("l_n/23",5,observe_bad_pointer,NULL)==-EIO);\n    assert(calls==1);\n    uint8_t id=255;\n    struct record r={&id,1,false};\n    assert(!ble_profiles_handle_set("active_profile",1,rd,&r));\n    assert(active_profile==255);\n    puts("Confirmed original defects: invalid layer address passed to storage reader; out-of-range active BLE profile accepted.");\n}\n'
CASES='\nint main(void){\n    char good[]="Layer";\n    struct record rec={good,5,false};\n    memset(zmk_keymap_layer_names,0,sizeof(zmk_keymap_layer_names));\n    for(unsigned i=0;i<ARRAY_SIZE(keymap_layer_orders);i++)keymap_layer_orders[i]=settings_layer_orders[i]=i;\n    calls=0;\n    assert(keymap_handle_set("l_n/23",5,observe_bad_pointer,&rec)==-EINVAL);\n    assert(calls==0);\n    assert(keymap_handle_set("l_n/256",5,rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l_n/-1",5,rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l_n/",5,rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l_n/1",5,rd,&rec)==0);\n    assert(!strcmp(zmk_keymap_layer_names[1],"Layer"));\n    rec.short_read=true;\n    assert(keymap_handle_set("l_n/1",5,rd,&rec)==-EINVAL);\n    assert(!strcmp(zmk_keymap_layer_names[1],"Layer"));\n    struct zmk_behavior_binding_setting binding={1,42,17};\n    rec=(struct record){&binding,sizeof(binding),false};\n    assert(keymap_handle_set("l/0/256",sizeof(binding),rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l/256/0",sizeof(binding),rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l/0/",sizeof(binding),rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l/0/1",3,rd,&rec)==-EINVAL);\n    assert(keymap_handle_set("l/0/1",2,rd,&rec)==0);\n    assert(zmk_keymap[0][1].local_id==1&&zmk_keymap[0][1].param1==0);\n    assert(keymap_handle_set("l/0/1",6,rd,&rec)==0);\n    assert(zmk_keymap[0][1].param1==42&&zmk_keymap[0][1].param2==0);\n    assert(keymap_handle_set("l/0/1",10,rd,&rec)==0);\n    assert(zmk_keymap[0][1].param2==17);\n    uint8_t order[ZMK_KEYMAP_LAYERS_LEN];\n    memcpy(order,keymap_layer_orders,sizeof(order));\n    rec=(struct record){order,sizeof(order),false};\n    order[1]=99;\n    assert(keymap_handle_set("layer_order",sizeof(order),rd,&rec)==-EINVAL);\n    assert(keymap_layer_orders[1]==1);\n    order[1]=0;\n    assert(keymap_handle_set("layer_order",sizeof(order),rd,&rec)==-EINVAL);\n    order[1]=UINT8_MAX;\n    assert(keymap_handle_set("layer_order",sizeof(order),rd,&rec)==-EINVAL);\n    order[0]=1;order[1]=0;\n    assert(keymap_handle_set("layer_order",sizeof(order),rd,&rec)==0);\n    assert(keymap_layer_orders[0]==1&&keymap_layer_orders[1]==0);\n    uint8_t profile=255;\n    rec=(struct record){&profile,1,false};\n    active_profile=2;\n    assert(ble_profiles_handle_set("active_profile",1,rd,&rec)==-EINVAL);\n    assert(active_profile==2);\n    profile=4;\n    assert(ble_profiles_handle_set("active_profile",1,rd,&rec)==0&&active_profile==4);\n    struct zmk_ble_profile saved={.peer={.type=1,.val={2,3,4,5,6,7}},.name="test"};\n    rec=(struct record){&saved,sizeof(saved),false};\n    assert(ble_profiles_handle_set("profiles/256",sizeof(saved),rd,&rec)==-EINVAL);\n    assert(ble_profiles_handle_set("profiles/1",sizeof(saved),rd,&rec)==0);\n    assert(!memcmp(&profiles[1],&saved,sizeof(saved)));\n    rec.short_read=true;\n    assert(ble_profiles_handle_set("profiles/1",sizeof(saved),rd,&rec)==-EINVAL);\n    assert(!memcmp(&profiles[1],&saved,sizeof(saved)));\n    bt_addr_le_t addr={.type=1,.val={1,2,3,4,5,6}};\n    rec=(struct record){&addr,sizeof(addr),false};\n    assert(ble_profiles_handle_set("peripheral_addresses/garbage",sizeof(addr),rd,&rec)==-EINVAL);\n    assert(ble_profiles_handle_set("peripheral_addresses/0",sizeof(addr),rd,&rec)==0);\n    assert(!memcmp(peripheral_addrs,&addr,sizeof(addr)));\n    puts("Real ZMK settings callbacks: malformed layer/profile/index records rejected; valid original records accepted; no unintended mutation.");\n}\n'

def extract(s,begin,end):
    i=s.index(begin)
    return s[i:s.index(end,i)]

def run(code):
    with tempfile.TemporaryDirectory() as td:
        p=Path(td)
        (p/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-O1','-g','-fsanitize=undefined',
                        '-fno-sanitize-recover=all',str(p/'test.c'),
                        '-o',str(p/'test')],check=True)
        subprocess.run([str(p/'test')],check=True,timeout=10)

def main():
    key=(FIX/'audited_keymap_settings.c').read_text()
    ble=(FIX/'audited_ble_settings.c').read_text()
    kb,ke='static int keymap_handle_set(', 'static int keymap_handle_commit('
    bb,be='static int ble_profiles_handle_set(', 'static int zmk_ble_complete_startup(void);'
    run(ADAPTER+extract(key,kb,ke)+extract(ble,bb,be)+OLD_CASE)
    newkey,newble=guard_keymap(key),guard_ble(ble)
    for fn,already in [(guard_keymap,newkey),(guard_ble,newble)]:
        try: fn(already)
        except RuntimeError: pass
        else: raise AssertionError('duplicate patch accepted')
    run(ADAPTER+extract(newkey,kb,ke)+extract(newble,bb,be)+CASES)

if __name__=='__main__':
    main()
