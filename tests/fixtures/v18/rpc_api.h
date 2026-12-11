#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#define LOG_MODULE_DECLARE(...)
#define LOG_WRN(...) do {} while (0)
#define CONFIG_ZMK_LOG_LEVEL 0
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 1
#define CONFIG_ZMK_BLE 1
#define CONFIG_ZMK_USB 1
#define CONFIG_ZMK_SPLIT 1
#define CONFIG_ZMK_DISPLAY 0
#define CONFIG_ZMK_RGB_UNDERGLOW 1
#define CONFIG_ZMK_BACKLIGHT 0
#define CONFIG_ZMK_BATTERY_REPORTING 1
#define CONFIG_BOARD "nice_nano_v2"
#define ZMK_BLE_PROFILE_COUNT 5
#define IS_ENABLED(x) (x)
#define DT_NODELABEL(x) x
#define DEVICE_DT_NAME(x) #x
#define K_MSEC(x) (x)
typedef struct {int dummy;} pb_ostream_t;
typedef struct {int dummy;} pb_field_t;
typedef struct {
    struct { bool (*encode)(pb_ostream_t*,const pb_field_t*,void *const*); } funcs;
    void *arg;
} pb_callback_t;
typedef struct {const uint8_t *data;size_t len;} pb_istream_t;
typedef struct {struct {uint8_t bytes[256];size_t size;} payload;} zmk_custom_CallRequest;
static inline pb_istream_t pb_istream_from_buffer(const uint8_t *d,size_t n){return (pb_istream_t){d,n};}
static inline bool pb_decode(pb_istream_t *s,const void *f,void *out){
    (void)f;if(!s->len)return false;memcpy(out,s->data,s->len);return true;
}
struct zmk_rpc_custom_subsystem_meta{char **ui_urls;size_t ui_urls_count;int security;};
struct zmk_rpc_custom_subsystem{int dummy;};
enum{ZMK_STUDIO_RPC_HANDLER_UNSECURED,ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED=0};
#define ZMK_RPC_CUSTOM_SUBSYSTEM(id,meta,handler) \
    static bool handler(const zmk_custom_CallRequest*,pb_callback_t*); \
    static __attribute__((unused)) void *registration_##id=meta; \
    static __attribute__((unused)) struct zmk_rpc_custom_subsystem zmk_rpc_custom_subsystem_##id
#define ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(id,type) \
    static type buffer_##id; \
    static inline type *allocate_##id(pb_callback_t *cb){(void)cb;memset(&buffer_##id,0,sizeof(type));return &buffer_##id;}
#define ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(id,cb) allocate_##id(cb)
#define STRUCT_SECTION_COUNT(t,p) (*(p)=1)
#define STRUCT_SECTION_GET(t,i,p) (*(p)=&zmk_rpc_custom_subsystem_zmk__settings)
struct zmk_studio_custom_notification{uint8_t subsystem_index;pb_callback_t encode_payload;};
static uint8_t notification_bytes[64];
static unsigned notifications;
static inline bool zmk_rpc_custom_subsystem_encode_response_payload(
    pb_ostream_t *s,const pb_field_t *f,const void *desc,const void *data){
    (void)s;(void)f;(void)desc;/* Checked explicitly by the event fixture below. */
    (void)data;return true;
}
static int raise_zmk_studio_custom_notification(struct zmk_studio_custom_notification n);
struct k_work{int dummy;};
struct k_work_delayable{void (*fn)(struct k_work*);int scheduled;};
#define K_WORK_DELAYABLE_DEFINE(id,handler) struct k_work_delayable id={handler,0}
static inline int k_work_reschedule(struct k_work_delayable *w,int ms){w->scheduled=ms;return 1;}
static inline int64_t k_uptime_get(void){return 123456;}
static inline uint32_t k_uptime_get_32(void){return 123456;}
static int lock_state;
static inline int zmk_studio_core_get_lock_state(void){return lock_state;}
struct zmk_behavior_binding{const char *behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event{uint32_t position;int64_t timestamp;};
static bool peer_connected=true,transition;
static int send_rc,sends;
static uint32_t sent_idle,sent_sleep;
static inline bool corne_split_peer_connected(void){return peer_connected;}
static inline bool corne_activity_sleep_transition(void){return transition;}
static inline int zmk_split_central_invoke_behavior(uint8_t source,struct zmk_behavior_binding *b,
        struct zmk_behavior_binding_event e,bool pressed){
    (void)e;assert(source==0&&pressed);sends++;sent_idle=b->param1;sent_sleep=b->param2;return send_rc;
}
