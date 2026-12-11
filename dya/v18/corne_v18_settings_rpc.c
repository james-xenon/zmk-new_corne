/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdio.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/logging/log.h>
#include <zmk/behavior.h>
#include <zmk/split/central.h>
#include <zmk/studio/core.h>
#include <zmk/studio/custom.h>
#include <zmk/studio/corne_studio_v17.h>
#include <zmk/corne_v18_limits.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <proto/zmk/settings/core.pb.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
bool corne_activity_sleep_transition(void);
int corne_v18_send_limits(void) {
    if (!corne_split_peer_connected() || corne_activity_sleep_transition()) return -ENOTCONN;
    struct corne_v18_limits v=corne_v18_get_limits();
    struct zmk_behavior_binding binding={
        .behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(ws2812_async)),
        .param1=CORNE_V18_SYNC_TAG|v.idle_ms,.param2=v.sleep_ms};
    struct zmk_behavior_binding_event event={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&binding,event,true);
}
/* One bounded send on a reconnect/snapshot request, no periodic poll.
 * The existing BLE queue guarantees neither application nor flash ACK;
 * the RPC therefore reports central state only. */
static void sync_work_handler(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(corne_v18_sync_work,sync_work_handler);
static void sync_work_handler(struct k_work *work) {
    (void)work;
    int rc=corne_v18_send_limits();
    if (rc && rc!=-ENOTCONN) LOG_WRN("Corne timeout relay enqueue: %d",rc);
}
void corne_v18_schedule_sync(void) {
    (void)k_work_reschedule(&corne_v18_sync_work,K_MSEC(400));
}
static struct zmk_rpc_custom_subsystem_meta meta={
    .ui_urls=NULL,.ui_urls_count=0,.security=ZMK_STUDIO_RPC_HANDLER_UNSECURED};
ZMK_RPC_CUSTOM_SUBSYSTEM(zmk__settings,&meta,handle_settings);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(zmk__settings,zmk_settings_Response);
static zmk_settings_ActivitySettings current(void) {
    struct corne_v18_limits v=corne_v18_get_limits();
    return (zmk_settings_ActivitySettings){.idle_ms=v.idle_ms,.sleep_ms=v.sleep_ms,.source=0};
}
static void settings_error(zmk_settings_Response *res,const char *message) {
    res->which_response_type=zmk_settings_Response_error_tag;
    snprintf(res->response_type.error.message,sizeof(res->response_type.error.message),
             "%s",message);
}
static bool encode_notification(pb_ostream_t *stream,const pb_field_t *field,void *const *arg) {
    return zmk_rpc_custom_subsystem_encode_response_payload(
        stream,field,zmk_settings_Notification_fields,*arg);
}
static int notify_current(void) {
    size_t count;
    STRUCT_SECTION_COUNT(zmk_rpc_custom_subsystem,&count);
    for (size_t i=0;i<count;i++) {
        struct zmk_rpc_custom_subsystem *item;
        STRUCT_SECTION_GET(zmk_rpc_custom_subsystem,i,&item);
        if (item!=&zmk_rpc_custom_subsystem_zmk__settings) continue;
        if (i>UINT8_MAX) return -ERANGE;
        zmk_settings_Notification n=zmk_settings_Notification_init_zero;
        n.which_notification_type=zmk_settings_Notification_activity_settings_tag;
        n.notification_type.activity_settings.has_settings=true;
        n.notification_type.activity_settings.settings=current();
        /* The backported V16 custom event encodes synchronously. */
        return raise_zmk_studio_custom_notification((struct zmk_studio_custom_notification){
            .subsystem_index=(uint8_t)i,.encode_payload={.funcs.encode=encode_notification,.arg=&n}});
    }
    return -ENOENT;
}
static void report_settings_handler(struct k_work *work) {
    (void)work;
    if (notify_current()<0) LOG_WRN("Unable to emit central settings notification");
}
K_WORK_DELAYABLE_DEFINE(corne_v18_report_work,report_settings_handler);
static bool handle_settings(const zmk_custom_CallRequest *raw,pb_callback_t *encode) {
    zmk_settings_Response *res=ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(zmk__settings,encode);
    zmk_settings_Request req=zmk_settings_Request_init_zero;
    pb_istream_t in=pb_istream_from_buffer(raw->payload.bytes,raw->payload.size);
    if (!pb_decode(&in,zmk_settings_Request_fields,&req)) {
        settings_error(res,"Invalid settings request"); return true;
    }
    switch (req.which_request_type) {
    case zmk_settings_Request_get_activity_settings_tag:
        res->which_response_type=zmk_settings_Response_get_activity_settings_tag;
        res->response_type.get_activity_settings.has_settings=true;
        res->response_type.get_activity_settings.settings=current();
        break;
    case zmk_settings_Request_get_all_activity_settings_tag:
        if (k_work_reschedule(&corne_v18_report_work,K_MSEC(20))<0) {
            settings_error(res,"Cannot schedule central settings report"); break;
        }
        res->which_response_type=zmk_settings_Response_get_all_activity_settings_tag;
        res->response_type.get_all_activity_settings.request_sent=true;
        break;
    case zmk_settings_Request_set_activity_settings_tag: {
        if (zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
            settings_error(res,"Unlock Studio first"); break;
        }
        if (!req.request_type.set_activity_settings.has_settings) {
            settings_error(res,"Missing settings"); break;
        }
        zmk_settings_ActivitySettings s=req.request_type.set_activity_settings.settings;
        struct corne_v18_limits v={s.idle_ms,s.sleep_ms};
        if (s.source!=0 || !corne_v18_limits_valid(v)) {
            settings_error(res,"Idle: 0 or 1s-24h; sleep: 0 or 60s-24h; idle <= sleep"); break;
        }
        if (!corne_split_peer_connected()) {
            settings_error(res,"Wake and connect both halves before changing timeouts"); break;
        }
        if (corne_v18_set_limits(v)) {
            settings_error(res,"Settings not saved (busy or storage error)"); break;
        }
        int rc=corne_v18_send_limits();
        corne_v18_schedule_sync();
        if (rc) {
            settings_error(res,"Central saved; right delivery not confirmed. Reconnect and refresh."); break;
        }
        res->which_response_type=zmk_settings_Response_set_activity_settings_tag;
        res->response_type.set_activity_settings.success=true;
        /* Success is the central write; the right is not an ACK-capable RPC peer. */
        break;
    }
    default: settings_error(res,"Unsupported request"); break;
    }
    return true;
}
