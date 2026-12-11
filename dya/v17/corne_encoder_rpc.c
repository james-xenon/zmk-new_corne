/* SPDX-License-Identifier: MIT
 * DYA encoder protocol for the existing Eyelash Corne stock sensor binding.
 * Existing QDEC FIFO, trigger arithmetic, layer selection and behavior queue
 * are untouched. Only an explicit successful RPC changes the tapped binding.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/keymap.h>
#include <zmk/sensors.h>
#include <zmk/studio/custom.h>
#include <zmk/studio/core.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <proto/zmk/runtime_sensor_rotate/runtime_sensor_rotate.pb.h>
#include <zmk/studio/corne_studio_v17.h>
#include "corne_encoder_policy.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
BUILD_ASSERT(ZMK_KEYMAP_LAYERS_LEN<=32);
BUILD_ASSERT(ZMK_KEYMAP_SENSORS_LEN==1);
#define ENC_NAME DEVICE_DT_NAME(DT_NODELABEL(inc_dec_kp))
#define KP_NAME DEVICE_DT_NAME(DT_NODELABEL(kp))
#define NONE_NAME DEVICE_DT_NAME(DT_NODELABEL(none))
#define ENC_TAP DT_PROP(DT_NODELABEL(inc_dec_kp), tap_ms)
#define ENC_SETTINGS "corne_enc_v1"

static struct corne_encoder_record overrides[ZMK_KEYMAP_LAYERS_LEN][2];
static struct k_spinlock override_lock;
/* RPC is serialized. Protect only RAM copies from the sensor workqueue.
 * Never hold the spinlock across a flash write or a ZMK callback. */
static struct corne_encoder_record get_record(unsigned l,unsigned d) {
    k_spinlock_key_t key=k_spin_lock(&override_lock);
    struct corne_encoder_record value=overrides[l][d];
    k_spin_unlock(&override_lock,key);
    return value;
}
static void publish_record(unsigned l,unsigned d,struct corne_encoder_record value) {
    k_spinlock_key_t key=k_spin_lock(&override_lock);
    overrides[l][d]=value;
    k_spin_unlock(&override_lock,key);
}
static bool is_supported(const struct zmk_behavior_binding *b) {
    return b && b->behavior_dev && strcmp(b->behavior_dev,ENC_NAME)==0;
}
static int load_record(const char *name,size_t len,settings_read_cb read_cb,void *arg) {
    unsigned l,d;
    if (!corne_encoder_parse_key(name,ZMK_KEYMAP_LAYERS_LEN,&l,&d)) return -ENOENT;
    struct corne_encoder_record r={0};
    if (len==0) { publish_record(l,d,r); return 0; }
    if (len!=sizeof(r) || read_cb(arg,&r,sizeof(r))!=(ssize_t)sizeof(r) ||
        !corne_encoder_record_valid(r)) {
        /* Corrupt/unknown record: keep the original default, not arbitrary keys. */
        publish_record(l,d,(struct corne_encoder_record){0});
        return 0;
    }
    publish_record(l,d,r);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_encoder,ENC_SETTINGS,NULL,load_record,NULL,NULL);

static int save_record(unsigned l,unsigned d,struct corne_encoder_record r) {
    struct corne_encoder_record previous=get_record(l,d);
    if (corne_encoder_equal(previous,r)) return 0;
    char key[32];
    snprintf(key,sizeof(key),ENC_SETTINGS "/l%02u/d%u",l,d);
    /* Save-before-publish: failed storage leaves the old live value intact. */
    int rc=settings_save_one(key,&r,sizeof(r));
    if (rc) return rc;
    publish_record(l,d,r);
    return 0;
}

void corne_encoder_apply_override(const struct zmk_behavior_binding *sensor_binding,
    uint32_t layer,uint32_t sensor,bool clockwise,
    struct zmk_behavior_binding *triggered,uint32_t *tap_ms) {
    if (sensor!=0 || layer>=ZMK_KEYMAP_LAYERS_LEN || !is_supported(sensor_binding)) return;
    struct corne_encoder_record r=get_record(layer,clockwise?0:1);
    if (r.mode==CORNE_ENC_STOCK) return;
    if (!corne_encoder_record_valid(r)) return;
    const char *name=r.mode==CORNE_ENC_KP?KP_NAME:NONE_NAME;
    /* The original queue consumes names. No new local IDs are allocated. */
    *triggered=(struct zmk_behavior_binding){.behavior_dev=name,
                                           .param1=r.keycode,.param2=0};
    *tap_ms=r.tap_ms;
}

static bool to_wire(unsigned l,unsigned d,cormoran_rsr_Binding *out) {
    const struct zmk_behavior_binding *stock=corne_encoder_stock_binding(l,0);
    if (!is_supported(stock)) return false;
    struct corne_encoder_record r=get_record(l,d);
    if (!corne_encoder_record_valid(r)) r=(struct corne_encoder_record){0};
    const char *name=KP_NAME;
    uint32_t code=d?stock->param2:stock->param1;
    uint32_t tap=ENC_TAP;
    if (r.mode!=CORNE_ENC_STOCK) {
        name=r.mode==CORNE_ENC_KP?KP_NAME:NONE_NAME;
        code=r.keycode; tap=r.tap_ms;
    }
    uint16_t id=zmk_behavior_get_local_id(name);
    if (!id || id==UINT16_MAX) return false;
    *out=(cormoran_rsr_Binding){.behavior_id=id,.param1=code,.param2=0,.tap_ms=tap};
    return true;
}
static struct zmk_rpc_custom_subsystem_meta meta={
    .ui_urls=NULL,.ui_urls_count=0,.security=ZMK_STUDIO_RPC_HANDLER_UNSECURED,
};
ZMK_RPC_CUSTOM_SUBSYSTEM(cormoran_rsr,&meta,handle_encoder);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(cormoran_rsr,cormoran_rsr_Response);
static void encoder_error(cormoran_rsr_Response *resp,const char *message) {
    resp->which_response_type=cormoran_rsr_Response_error_tag;
    snprintf(resp->response_type.error.message,sizeof(resp->response_type.error.message),
             "%s",message);
}
static bool set_binding(cormoran_rsr_Response *resp,uint32_t sensor,uint32_t layer,
                        bool has_binding,const cormoran_rsr_Binding *b,unsigned d) {
    if (zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        encoder_error(resp,"Unlock Studio first"); return false;
    }
    if (sensor!=0 || layer>=ZMK_KEYMAP_LAYERS_LEN || !has_binding ||
        !is_supported(corne_encoder_stock_binding(layer,sensor))) {
        encoder_error(resp,"Invalid encoder or layer"); return false;
    }
    struct corne_encoder_record r;
    uint32_t kp=zmk_behavior_get_local_id(KP_NAME),none=zmk_behavior_get_local_id(NONE_NAME);
    if (!corne_encoder_from_request(b->behavior_id,kp,none,b->param1,b->param2,b->tap_ms,&r)) {
        encoder_error(resp,"Encoder supports Key Press, None or restore default; tap 1-20 ms"); return false;
    }
    const struct zmk_behavior_binding *stock=corne_encoder_stock_binding(layer,sensor);
    if (r.mode==CORNE_ENC_KP && r.keycode==(d?stock->param2:stock->param1) && r.tap_ms==ENC_TAP)
        r=(struct corne_encoder_record){0};
    if (save_record(layer,d,r)) {
        encoder_error(resp,"Encoder settings could not be saved"); return false;
    }
    return true;
}
static bool handle_encoder(const zmk_custom_CallRequest *raw,pb_callback_t *encode) {
    cormoran_rsr_Response *resp=ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(cormoran_rsr,encode);
    cormoran_rsr_Request req=cormoran_rsr_Request_init_zero;
    pb_istream_t in=pb_istream_from_buffer(raw->payload.bytes,raw->payload.size);
    if (!pb_decode(&in,cormoran_rsr_Request_fields,&req)) {
        encoder_error(resp,"Invalid encoder request"); return true;
    }
    switch (req.which_request_type) {
    case cormoran_rsr_Request_get_sensors_tag:
        resp->which_response_type=cormoran_rsr_Response_get_sensors_tag;
        resp->response_type.get_sensors.sensors_count=1;
        resp->response_type.get_sensors.sensors[0].index=0;
        snprintf(resp->response_type.get_sensors.sensors[0].name,
                 sizeof(resp->response_type.get_sensors.sensors[0].name),"Left encoder");
        break;
    case cormoran_rsr_Request_get_all_layer_bindings_tag: {
        if (req.request_type.get_all_layer_bindings.sensor_index!=0) {
            encoder_error(resp,"Invalid encoder index"); break;
        }
        resp->which_response_type=cormoran_rsr_Response_get_all_layer_bindings_tag;
        cormoran_rsr_GetAllLayerBindingsResponse *out=&resp->response_type.get_all_layer_bindings;
        for (unsigned l=0;l<ZMK_KEYMAP_LAYERS_LEN;l++) {
            cormoran_rsr_LayerBindings row=cormoran_rsr_LayerBindings_init_zero;
            row.layer=l;
            row.has_cw_binding=to_wire(l,0,&row.cw_binding);
            row.has_ccw_binding=to_wire(l,1,&row.ccw_binding);
            if (row.has_cw_binding || row.has_ccw_binding)
                out->bindings[out->bindings_count++]=row;
        }
        break;
    }
    case cormoran_rsr_Request_set_layer_cw_binding_tag: {
        const cormoran_rsr_SetLayerCwBindingRequest *r=&req.request_type.set_layer_cw_binding;
        if (set_binding(resp,r->sensor_index,r->layer,r->has_binding,&r->binding,0)) {
            resp->which_response_type=cormoran_rsr_Response_set_layer_cw_binding_tag;
            resp->response_type.set_layer_cw_binding.success=true;
        }
        break;
    }
    case cormoran_rsr_Request_set_layer_ccw_binding_tag: {
        const cormoran_rsr_SetLayerCcwBindingRequest *r=&req.request_type.set_layer_ccw_binding;
        if (set_binding(resp,r->sensor_index,r->layer,r->has_binding,&r->binding,1)) {
            resp->which_response_type=cormoran_rsr_Response_set_layer_ccw_binding_tag;
            resp->response_type.set_layer_ccw_binding.success=true;
        }
        break;
    }
    default: encoder_error(resp,"Unknown encoder request"); break;
    }
    return true;
}
