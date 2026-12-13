#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <assert.h>
#include <sys/types.h>
#define BUILD_ASSERT(x) _Static_assert(x,#x)
#define LOG_MODULE_DECLARE(...)
#define LOG_DBG(...)
#define CONFIG_ZMK_LOG_LEVEL 0
#define ZMK_KEYMAP_LAYERS_LEN 3
#define ZMK_KEYMAP_SENSORS_LEN 1
#define ZMK_BLE_PROFILE_COUNT 5
#define DT_NODELABEL(n) n
#define DEV_inc_dec_kp "enc_key_press"
#define DEV_kp "key_press"
#define DEV_none "none"
#define DEVICE_DT_NAME_I(n) DEV_##n
#define DEVICE_DT_NAME(n) DEVICE_DT_NAME_I(n)
#define DT_PROP(n,p) 5
struct zmk_behavior_binding { uint16_t local_id; const char *behavior_dev; uint32_t param1,param2; };
enum zmk_transport {ZMK_TRANSPORT_USB,ZMK_TRANSPORT_BLE};
static const struct zmk_behavior_binding stock_bindings[3]={
    {.behavior_dev="enc_key_press",.param1=0xc00e9,.param2=0xc00ea},
    {.behavior_dev="enc_key_press",.param1=0x107004f,.param2=0x1070050},
    {0},
};
static inline uint16_t zmk_behavior_get_local_id(const char *name){
    return !strcmp(name,"key_press")?101:!strcmp(name,"none")?102:UINT16_MAX;
}
const struct zmk_behavior_binding *corne_encoder_stock_binding(uint32_t l,uint32_t s){
    return l<3 && s==0?&stock_bindings[l]:NULL;
}
struct k_spinlock{int unused;};
typedef int k_spinlock_key_t;
static int lock_depth;
static inline int k_spin_lock(struct k_spinlock *l){(void)l;assert(!lock_depth);lock_depth++;return 0;}
static inline void k_spin_unlock(struct k_spinlock *l,int key){(void)l;(void)key;assert(lock_depth==1);lock_depth--;}
typedef ssize_t (*settings_read_cb)(void*,void*,size_t);
static int storage_rc,save_count;
static char last_key[64];
static uint8_t saved_bytes[128];
static size_t saved_len;
static inline int settings_save_one(const char *key,const void *data,size_t len){
    assert(!lock_depth && len<=sizeof(saved_bytes));save_count++;
    if(storage_rc)return storage_rc;
    snprintf(last_key,sizeof(last_key),"%s",key);
    memcpy(saved_bytes,data,len);saved_len=len;return 0;
}
static int delete_count;
static inline int settings_delete(const char *key){
    assert(!lock_depth);delete_count++;
    if(storage_rc)return storage_rc;
    snprintf(last_key,sizeof(last_key),"%s",key);saved_len=0;return 0;
}
static inline ssize_t read_fixture(void *arg,void *out,size_t len){memcpy(out,arg,len);return len;}
#define SETTINGS_STATIC_HANDLER_DEFINE(id,key,get,set,commit,export) \
 static __attribute__((used)) int (*settings_##id)(const char*,size_t,settings_read_cb,void*)=set
enum {ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED=0,ZMK_STUDIO_CORE_LOCK_STATE_LOCKED=1};
static int locked;
static inline int zmk_studio_core_get_lock_state(void){return locked;}
enum {ZMK_STUDIO_RPC_HANDLER_UNSECURED=0};
struct zmk_rpc_custom_subsystem_meta {char **ui_urls;size_t ui_urls_count;int security;};
typedef struct {int unused;} pb_callback_t;
typedef struct {const uint8_t *bytes;size_t len;} pb_istream_t;
typedef struct {struct {uint8_t bytes[256];size_t size;} payload;} zmk_custom_CallRequest;
static inline pb_istream_t pb_istream_from_buffer(const uint8_t *data,size_t n){return (pb_istream_t){data,n};}
/* A fixture transport passes a typed request object, not real wire bytes. */
static inline bool pb_decode(pb_istream_t *s,const void *fields,void *out){
    (void)fields;if(!s->len)return false;memcpy(out,s->bytes,s->len);return true;
}
#define ZMK_RPC_CUSTOM_SUBSYSTEM(id,meta,handler) \
    static bool handler(const zmk_custom_CallRequest*,pb_callback_t*); \
    static __attribute__((used)) void *registration_##id=meta
#define ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(id,type) \
    static type buffer_##id; \
    static inline type *allocate_##id(pb_callback_t *cb){(void)cb;memset(&buffer_##id,0,sizeof(type));return &buffer_##id;}
#define ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(id,cb) allocate_##id(cb)
typedef struct {uint8_t type;struct {uint8_t val[6];} a;} bt_addr_le_t;
static bt_addr_le_t peers[5]={
    {.type=1,.a={{1,2,3,4,5,6}}}, {.type=1,.a={{6,5,4,3,2,1}}},
};
static bool open_slots[5]={false,false,true,true,true};
static bool connected_slots[5]={true,false,false,false,false};
static int active_profile,select_count,priority_count;
static enum zmk_transport preferred;
static bool split_connected=true;
static inline bool zmk_ble_profile_is_open(uint8_t i){assert(i<5);return open_slots[i];}
static inline bool zmk_ble_profile_is_connected(uint8_t i){assert(i<5);return connected_slots[i];}
static inline int zmk_ble_active_profile_index(void){return active_profile;}
static inline bt_addr_le_t *zmk_ble_profile_address(uint8_t i){assert(i<5);return &peers[i];}
static inline int bt_addr_le_to_str(const bt_addr_le_t *a,char *out,size_t n){
    return snprintf(out,n,"%02X:%02X:%02X:%02X:%02X:%02X",a->a.val[0],a->a.val[1],a->a.val[2],a->a.val[3],a->a.val[4],a->a.val[5]);
}
static inline int zmk_ble_prof_select(uint8_t i){assert(i<5);active_profile=i;select_count++;return 0;}
enum zmk_transport corne_preferred_transport(void){return preferred;}
static inline int zmk_endpoints_select_transport(enum zmk_transport t){preferred=t;priority_count++;return 0;}
bool corne_split_peer_connected(void){return split_connected;}
