#include "rpc_api.h"
#include "corne_v18_info_rpc.c"
static int raise_zmk_studio_custom_notification(struct zmk_studio_custom_notification n){(void)n;return 0;}
int main(void){
    zmk_device_info_Request req={.which_request_type=zmk_device_info_Request_get_device_info_tag};
    zmk_custom_CallRequest raw={0};raw.payload.size=sizeof(req);
    memcpy(raw.payload.bytes,&req,sizeof(req));pb_callback_t cb={0};
    assert(handle_info(&raw,&cb));
    assert(buffer_zmk__device_info.which_response_type==zmk_device_info_Response_device_info_tag);
    zmk_device_info_DeviceInfoResponse *info=&buffer_zmk__device_info.response_type.device_info;
    assert(info->has_build&&info->has_hardware&&info->has_zmk_config&&info->has_runtime);
    assert(!strcmp(info->build.zmk_config_version,"Corne V28.3 0123456789ab"));
    assert(!strcmp(info->build.module_version,"Corne V28.3"));
    assert(info->hardware.flash_size_kb==1024&&info->hardware.sram_size_kb==256);
    assert(info->hardware.device_id[0]==0&&info->hardware.reset_cause==0);
    assert(info->runtime.uptime_ms==123456&&info->zmk_config.ble_profile_count==5);
    assert(info->zmk_config.ble_enabled&&info->zmk_config.usb_enabled);
    raw.payload.size=0;assert(handle_info(&raw,&cb));
    assert(buffer_zmk__device_info.which_response_type==zmk_device_info_Response_error_tag);
    puts("PASS: native Device Info RPC: actual build values, live uptime, no fabricated unique ID/reset data");
    return 0;
}
