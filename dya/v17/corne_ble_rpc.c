/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/addr.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include <zmk/ble.h>
#include <zmk/endpoints.h>
#include <zmk/studio/core.h>
#include <zmk/studio/custom.h>
#include <zmk/studio/corne_studio_v17.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <proto/zmk/ble_management/ble_management.pb.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
BUILD_ASSERT(ZMK_BLE_PROFILE_COUNT<=16);
#define PROFILE_SETTINGS "corne_ble_v1"
#define NAME_SIZE 32

/* Names belong to an address, not to the next host paired in that slot.
 * Store only a private UI label, not a bond, IRK, or Bluetooth key. */
struct label_record { uint8_t type; uint8_t addr[6]; char name[NAME_SIZE]; };
static struct label_record labels[ZMK_BLE_PROFILE_COUNT];
static bool match_address(const struct label_record *r,const bt_addr_le_t *addr) {
    return r->type==addr->type && memcmp(r->addr,addr->a.val,6)==0;
}
static bool valid_name(const char *s) {
    size_t n=0;
    while (n<NAME_SIZE && s[n]) n++;
    if (n>=NAME_SIZE) return false;
    for (size_t i=0;i<n;i++) if ((unsigned char)s[i]<0x20 || s[i]==0x7f) return false;
    return true;
}
static int load_label(const char *name,size_t len,settings_read_cb read_cb,void *arg) {
    if (!name || strlen(name)!=3 || name[0]!='p' || name[1]<'0' || name[1]>'9' ||
        name[2]<'0' || name[2]>'9') return -ENOENT;
    unsigned i=(name[1]-'0')*10U+(name[2]-'0');
    if (i>=ZMK_BLE_PROFILE_COUNT) return -ENOENT;
    struct label_record r={0};
    if (len==sizeof(r) && read_cb(arg,&r,sizeof(r))==(ssize_t)sizeof(r) &&
        valid_name(r.name)) labels[i]=r;
    else labels[i]=(struct label_record){0};
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_ble_names,PROFILE_SETTINGS,NULL,load_label,NULL,NULL);

static int set_label(uint32_t i,const char *name) {
    if (i>=ZMK_BLE_PROFILE_COUNT || !valid_name(name) || zmk_ble_profile_is_open(i)) return -EINVAL;
    bt_addr_le_t *addr=zmk_ble_profile_address(i);
    if (!addr) return -EINVAL;
    struct label_record r={.type=addr->type};
    memcpy(r.addr,addr->a.val,sizeof(r.addr));
    snprintf(r.name,sizeof(r.name),"%s",name);
    if (!memcmp(&labels[i],&r,sizeof(r))) return 0;
    char key[32];
    snprintf(key,sizeof(key),PROFILE_SETTINGS "/p%02u",(unsigned)i);
    int rc=settings_save_one(key,&r,sizeof(r));
    if (!rc) labels[i]=r;
    return rc;
}
/* Remove only Corne's private profile labels, never a BLE bond or key. */
int corne_v21_ble_labels_reset(void){
    for(unsigned i=0;i<ZMK_BLE_PROFILE_COUNT;i++){
        const struct label_record empty={0};
        if(!memcmp(&labels[i],&empty,sizeof(empty)))continue;
        char key[32];snprintf(key,sizeof(key),PROFILE_SETTINGS "/p%02u",i);
        int rc=settings_delete(key);if(rc)return rc;
        labels[i]=empty;
    }
    return 0;
}
static struct zmk_rpc_custom_subsystem_meta meta={
    .ui_urls=NULL,.ui_urls_count=0,.security=ZMK_STUDIO_RPC_HANDLER_UNSECURED,
};
ZMK_RPC_CUSTOM_SUBSYSTEM(cormoran_ble,&meta,handle_ble);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(cormoran_ble,zmk_ble_management_Response);
static void ble_error(zmk_ble_management_Response *resp,const char *message) {
    resp->which_response_type=zmk_ble_management_Response_error_tag;
    snprintf(resp->response_type.error.message,sizeof(resp->response_type.error.message),
             "%s",message);
}
static bool unlocked(zmk_ble_management_Response *resp) {
    if (zmk_studio_core_get_lock_state()==ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) return true;
    ble_error(resp,"Unlock Studio first");
    return false;
}
static void get_profiles(zmk_ble_management_Response *resp) {
    resp->which_response_type=zmk_ble_management_Response_get_profiles_tag;
    zmk_ble_management_GetProfilesResponse *out=&resp->response_type.get_profiles;
    out->max_profiles=ZMK_BLE_PROFILE_COUNT;
    out->profiles_count=ZMK_BLE_PROFILE_COUNT;
    for (unsigned i=0;i<ZMK_BLE_PROFILE_COUNT;i++) {
        zmk_ble_management_ProfileInfo *row=&out->profiles[i];
        *row=(zmk_ble_management_ProfileInfo)zmk_ble_management_ProfileInfo_init_zero;
        row->index=i;
        row->is_open=zmk_ble_profile_is_open(i);
        row->is_active=(i==(unsigned)zmk_ble_active_profile_index());
        row->is_connected=zmk_ble_profile_is_connected(i);
        bt_addr_le_t *addr=zmk_ble_profile_address(i);
        if (!row->is_open && addr) {
            bt_addr_le_to_str(addr,row->address,sizeof(row->address));
            if (match_address(&labels[i],addr) && labels[i].name[0])
                snprintf(row->name,sizeof(row->name),"%s",labels[i].name);
        }
        if (!row->name[0]) snprintf(row->name,sizeof(row->name),"Profile %u",i);
    }
}
static bool handle_ble(const zmk_custom_CallRequest *raw,pb_callback_t *encode) {
    zmk_ble_management_Response *resp=ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(cormoran_ble,encode);
    zmk_ble_management_Request req=zmk_ble_management_Request_init_zero;
    pb_istream_t in=pb_istream_from_buffer(raw->payload.bytes,raw->payload.size);
    if (!pb_decode(&in,zmk_ble_management_Request_fields,&req)) {
        ble_error(resp,"Invalid BLE management request"); return true;
    }
    switch (req.which_request_type) {
    case zmk_ble_management_Request_get_profiles_tag:
        get_profiles(resp); break;
    case zmk_ble_management_Request_get_split_info_tag:
        resp->which_response_type=zmk_ble_management_Response_get_split_info_tag;
        resp->response_type.get_split_info.has_info=true;
        resp->response_type.get_split_info.info=(zmk_ble_management_SplitInfo){
            .is_split=true,.is_central=true,.peripheral_connected=corne_split_peer_connected(),
            .central_bonded=false,
        };
        break;
    case zmk_ble_management_Request_get_output_priority_tag:
        resp->which_response_type=zmk_ble_management_Response_get_output_priority_tag;
        resp->response_type.get_output_priority.priority=
            corne_preferred_transport()==ZMK_TRANSPORT_BLE ?
            zmk_ble_management_OutputPriority_OUTPUT_PRIORITY_BLE :
            zmk_ble_management_OutputPriority_OUTPUT_PRIORITY_USB;
        break;
    case zmk_ble_management_Request_set_profile_name_tag:
        if (!unlocked(resp)) break;
        if (set_label(req.request_type.set_profile_name.index,req.request_type.set_profile_name.name)) {
            ble_error(resp,"Select a paired profile and a valid name (31 UTF-8 bytes max)"); break;
        }
        resp->which_response_type=zmk_ble_management_Response_set_profile_name_tag;
        resp->response_type.set_profile_name.success=true;
        break;
    case zmk_ble_management_Request_switch_profile_tag: {
        if (!unlocked(resp)) break;
        uint32_t i=req.request_type.switch_profile.index;
        if (i>=ZMK_BLE_PROFILE_COUNT || zmk_ble_prof_select((uint8_t)i)) {
            ble_error(resp,"Profile selection failed"); break;
        }
        resp->which_response_type=zmk_ble_management_Response_switch_profile_tag;
        resp->response_type.switch_profile.success=true;
        break;
    }
    case zmk_ble_management_Request_set_output_priority_tag: {
        if (!unlocked(resp)) break;
        uint32_t p=req.request_type.set_output_priority.priority;
        if (p>1 || zmk_endpoints_select_transport(p==1?ZMK_TRANSPORT_BLE:ZMK_TRANSPORT_USB)) {
            ble_error(resp,"Invalid output priority"); break;
        }
        resp->which_response_type=zmk_ble_management_Response_set_output_priority_tag;
        resp->response_type.set_output_priority.success=true;
        break;
    }
    /* Do not change split pairing or remove a host from inside a live RPC.
     * The original physical BLE clear behavior and reset UF2s remain. */
    case zmk_ble_management_Request_unpair_profile_tag:
        ble_error(resp,"Use the existing physical BLE clear binding; remote unpair disabled"); break;
    case zmk_ble_management_Request_forget_split_bond_tag:
        ble_error(resp,"Remote split reset disabled; use the supplied settings_reset UF2s"); break;
    default: ble_error(resp,"Unknown BLE management request"); break;
    }
    return true;
}
