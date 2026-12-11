#include "rpc_api.h"
#include <zmk/corne_v18_limits.h>
static struct corne_v18_limits limits={60000,3600000};
static int save_rc,saves;
struct corne_v18_limits corne_v18_get_limits(void){return limits;}
int corne_v18_set_limits(struct corne_v18_limits v){saves++;if(save_rc)return save_rc;limits=v;return 0;}
#include "corne_v18_settings_rpc.c"
static int raise_zmk_studio_custom_notification(struct zmk_studio_custom_notification n){
    assert(n.subsystem_index==0);
    const zmk_settings_Notification *msg=n.encode_payload.arg;
    assert(msg->which_notification_type==zmk_settings_Notification_activity_settings_tag);
    assert(msg->notification_type.activity_settings.has_settings);
    assert(msg->notification_type.activity_settings.settings.source==0);
    assert(msg->notification_type.activity_settings.settings.idle_ms==limits.idle_ms);
    assert(msg->notification_type.activity_settings.settings.sleep_ms==limits.sleep_ms);
    notifications++;
    return 0;
}
static zmk_settings_Response call(zmk_settings_Request req){
    zmk_custom_CallRequest raw={0};raw.payload.size=sizeof(req);
    memcpy(raw.payload.bytes,&req,sizeof(req));pb_callback_t cb={0};
    assert(handle_settings(&raw,&cb));return buffer_zmk__settings;
}
int main(void){
    zmk_settings_Request q={.which_request_type=zmk_settings_Request_get_activity_settings_tag};
    zmk_settings_Response r=call(q);
    assert(r.response_type.get_activity_settings.has_settings);
    assert(r.response_type.get_activity_settings.settings.sleep_ms==3600000);
    q.which_request_type=zmk_settings_Request_get_all_activity_settings_tag;
    r=call(q);assert(r.response_type.get_all_activity_settings.request_sent);
    assert(corne_v18_report_work.scheduled==20&&notifications==0);
    corne_v18_report_work.fn(NULL);assert(notifications==1);
    q=(zmk_settings_Request){.which_request_type=zmk_settings_Request_set_activity_settings_tag};
    q.request_type.set_activity_settings.has_settings=true;
    q.request_type.set_activity_settings.settings=(zmk_settings_ActivitySettings){.idle_ms=30000,.sleep_ms=120000};
    r=call(q);assert(r.response_type.set_activity_settings.success);
    assert(saves==1&&sends==1&&sent_idle==(CORNE_V18_SYNC_TAG|30000)&&sent_sleep==120000);
    assert(corne_v18_sync_work.scheduled==400);
    corne_v18_sync_work.fn(NULL);assert(sends==2);
    peer_connected=false;r=call(q);assert(r.which_response_type==zmk_settings_Response_error_tag&&saves==1);
    peer_connected=true;
    lock_state=1;r=call(q);assert(r.which_response_type==zmk_settings_Response_error_tag&&saves==1);
    lock_state=0;
    q.request_type.set_activity_settings.settings.idle_ms=UINT32_MAX;
    r=call(q);assert(r.which_response_type==zmk_settings_Response_error_tag&&saves==1);
    q.request_type.set_activity_settings.settings.idle_ms=2000;
    save_rc=-EIO;r=call(q);assert(r.which_response_type==zmk_settings_Response_error_tag&&saves==2&&sends==2);
    save_rc=0;send_rc=-EIO;r=call(q);assert(r.which_response_type==zmk_settings_Response_error_tag&&saves==3);
    assert(limits.idle_ms==2000);/* Central commit, not a fabricated remote ACK. */
    puts("PASS: native Settings RPC: read, notification, validation, lock, real enqueue and partial failure");
    return 0;
}
