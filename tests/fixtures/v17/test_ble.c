#include "host_api.h"
#include "corne_ble_rpc.c"
static zmk_ble_management_Response call(zmk_ble_management_Request req){
    zmk_custom_CallRequest raw={0};pb_callback_t cb={0};
    assert(sizeof(req)<=sizeof(raw.payload.bytes));
    memcpy(raw.payload.bytes,&req,sizeof(req));raw.payload.size=sizeof(req);
    assert(handle_ble(&raw,&cb));return buffer_cormoran_ble;
}
static zmk_ble_management_Response get(void){
    return call((zmk_ble_management_Request){.which_request_type=zmk_ble_management_Request_get_profiles_tag});
}
static zmk_ble_management_Response name(unsigned i,const char *label){
    zmk_ble_management_Request q={.which_request_type=zmk_ble_management_Request_set_profile_name_tag};
    q.request_type.set_profile_name.index=i;
    snprintf(q.request_type.set_profile_name.name,sizeof(q.request_type.set_profile_name.name),"%s",label);
    return call(q);
}
int main(void){
    zmk_ble_management_Response r=get();
    assert(r.response_type.get_profiles.profiles_count==5);
    assert(r.response_type.get_profiles.profiles[0].is_active);
    assert(r.response_type.get_profiles.profiles[0].is_connected);
    assert(r.response_type.get_profiles.profiles[2].is_open);
    r=name(0,"PC");assert(r.response_type.set_profile_name.success&&save_count==1);
    r=get();assert(!strcmp(r.response_type.get_profiles.profiles[0].name,"PC"));
    r=name(0,"PC");assert(save_count==1);
    storage_rc=-EIO;r=name(0,"New");assert(r.which_response_type==zmk_ble_management_Response_error_tag);
    r=get();assert(!strcmp(r.response_type.get_profiles.profiles[0].name,"PC"));storage_rc=0;
    peers[0].a.val[0]=9;
    r=get();assert(!strcmp(r.response_type.get_profiles.profiles[0].name,"Profile 0"));
    int writes=save_count;
    r=name(2,"unused");assert(r.which_response_type==zmk_ble_management_Response_error_tag);
    r=name(0,"bad\nname");assert(r.which_response_type==zmk_ble_management_Response_error_tag);
    r=name(65536,"bad");assert(r.which_response_type==zmk_ble_management_Response_error_tag);
    assert(save_count==writes);
    zmk_ble_management_Request q={.which_request_type=zmk_ble_management_Request_switch_profile_tag};
    q.request_type.switch_profile.index=1;r=call(q);
    assert(r.response_type.switch_profile.success&&active_profile==1&&select_count==1);
    q.request_type.switch_profile.index=256;r=call(q);
    assert(r.which_response_type==zmk_ble_management_Response_error_tag&&select_count==1);
    locked=1;q.request_type.switch_profile.index=0;r=call(q);
    assert(r.which_response_type==zmk_ble_management_Response_error_tag&&select_count==1);locked=0;
    q=(zmk_ble_management_Request){.which_request_type=zmk_ble_management_Request_set_output_priority_tag};
    q.request_type.set_output_priority.priority=zmk_ble_management_OutputPriority_OUTPUT_PRIORITY_BLE;r=call(q);
    assert(r.response_type.set_output_priority.success&&preferred==ZMK_TRANSPORT_BLE);
    q=(zmk_ble_management_Request){.which_request_type=zmk_ble_management_Request_get_output_priority_tag};
    r=call(q);assert(r.response_type.get_output_priority.priority==zmk_ble_management_OutputPriority_OUTPUT_PRIORITY_BLE);
    q=(zmk_ble_management_Request){.which_request_type=zmk_ble_management_Request_get_split_info_tag};
    r=call(q);assert(r.response_type.get_split_info.has_info&&r.response_type.get_split_info.info.peripheral_connected);
    split_connected=false;r=call(q);assert(!r.response_type.get_split_info.info.peripheral_connected);
    q=(zmk_ble_management_Request){.which_request_type=zmk_ble_management_Request_unpair_profile_tag};
    assert(call(q).which_response_type==zmk_ble_management_Response_error_tag);
    q=(zmk_ble_management_Request){.which_request_type=zmk_ble_management_Request_forget_split_bond_tag};
    assert(call(q).which_response_type==zmk_ble_management_Response_error_tag);
    assert(select_count==1&&priority_count==1&&save_count==writes);
    r=name(1,"Laptop");assert(r.response_type.set_profile_name.success);
    storage_rc=-EIO;assert(corne_v21_ble_labels_reset()==-EIO);storage_rc=0;
    r=get();assert(!strcmp(r.response_type.get_profiles.profiles[1].name,"Laptop"));
    assert(!corne_v21_ble_labels_reset());
    r=get();assert(!strcmp(r.response_type.get_profiles.profiles[1].name,"Profile 1"));
    assert(r.response_type.get_profiles.profiles[1].is_active&&!r.response_type.get_profiles.profiles[1].is_open);
    assert(!strcmp(last_key,"corne_ble_v1/p01"));
    int deleted=delete_count;assert(!corne_v21_ble_labels_reset()&&deleted==delete_count);
    puts("PASS: real BLE adapter: live profiles, address-bound names, persistence failure, bounds, selection, priority, split status, destructive RPC blocked");
    return 0;
}
