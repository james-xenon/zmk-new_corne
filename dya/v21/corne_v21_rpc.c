/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include <zmk/activity.h>
#include <zmk/keymap.h>
#include <zmk/behavior.h>
#include <zmk/split/central.h>
#include <zmk/studio/custom.h>
#include <zmk/studio/core.h>
#include <zmk/studio/corne_studio_v17.h>
#include <zmk/corne_v18_limits.h>
#include <cormoran/zmk/custom_settings.h>
#include <cormoran/runtime_combo/runtime_combo.h>
#include <cormoran/zmk/runtime_macro.h>
#include <cormoran/runtime_tapdance/runtime_tapdance.h>
#include <cormoran/default-layer/default_layer.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <proto/corne/v21/corne_v21.pb.h>
#include "corne_build_version.h"
#include "../corne_v21.h"
#include "../corne_v22.h"
#include "../corne_columns.h"
#include "../corne_static_api.h"
#include "../corne_extended_api.h"
#include "../corne_final_api.h"
#include "corne_v21_sources.inc"

/* Custom RPC response-buffer macros expand LOG_DBG in this translation unit. */
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
extern int corne_battery_read_percent(void);
extern volatile uint32_t corne_boot_resetreas;
extern bool corne_activity_sleep_transition(void);
static struct zmk_rpc_custom_subsystem_meta meta={
    .ui_urls=NULL,.ui_urls_count=0,.security=ZMK_STUDIO_RPC_HANDLER_UNSECURED};
ZMK_RPC_CUSTOM_SUBSYSTEM(corne__v21,&meta,handle_v21);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(corne__v21,corne_v21_Response);
static int rgb_peer(const int32_t *v) {
    if(!corne_split_peer_connected())return -ENOTCONN;
    if(!corne_rgb_valid(v)||corne_activity_sleep_transition())return -EBUSY;
    return corne_peer_command(CORNE_CONTROL_RGB,0,v,0);
}
static int monitor_peer(unsigned mode) {
    if (!corne_split_peer_connected()) return -ENOTCONN;
    struct zmk_behavior_binding b={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(rgb_ug)),
        .param1=CORNE_V21_MONITOR_TAG,.param2=mode};
    struct zmk_behavior_binding_event ev={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&b,ev,true);
}
static int radio_peer(int32_t value) {
    if(!corne_split_peer_connected())return -ENOTCONN;
    struct zmk_behavior_binding b={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(rgb_ug)),.param1=CORNE_V21_RADIO_TAG,.param2=(uint32_t)value};
    struct zmk_behavior_binding_event ev={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&b,ev,true);
}
static int raw_peer(unsigned mode) {
    if(!corne_split_peer_connected())return -ENOTCONN;
    struct zmk_behavior_binding b={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(rgb_ug)),.param1=CORNE_V21_RAW_TAG,.param2=mode};
    struct zmk_behavior_binding_event ev={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&b,ev,true);
}
static int style_peer(unsigned index,int32_t value) {
    if(!corne_split_peer_connected())return -ENOTCONN;
    if(corne_activity_sleep_transition())return -EBUSY;
    return corne_peer_command(CORNE_CONTROL_STYLE,index,&value,0);
}
static int policy_peer(const int32_t *v){
    if(!corne_split_peer_connected())return -ENOTCONN;
    if(corne_activity_sleep_transition())return -EBUSY;
    return corne_peer_command(CORNE_CONTROL_POLICY,0,v,0);
}
static int get_hold(corne_v21_Response *r,unsigned index,bool defaults) {
    struct corne_ht_values value; const char *name,*hold,*tap;
    int rc=corne_ht_get(index,defaults,&value,&name,&hold,&tap);
    if (rc) return rc;
    r->total=corne_ht_count();
    r->offset=zmk_behavior_get_local_id(name);
    if (strlen(name)>=sizeof(r->name)) return -EOVERFLOW;
    snprintf(r->name,sizeof(r->name),"%s",name);
    size_t h=strlen(hold)+1,t=strlen(tap)+1;
    if (h+t>sizeof(r->data.bytes)) return -EOVERFLOW;
    memcpy(r->data.bytes,hold,h); memcpy(r->data.bytes+h,tap,t);
    r->data.size=h+t;
    memcpy(r->values,value.v,sizeof(value.v)); r->values_count=CORNE_V21_HT_VALUES;
    return 0;
}
static int source_page(corne_v21_Response *r,unsigned index,unsigned offset) {
    if (index>=ARRAY_SIZE(corne_v21_sources)) return -ENOENT;
    const struct corne_v21_source *s=&corne_v21_sources[index];
    size_t total=s->size;
    if (offset>total) return -ERANGE;
    r->total=total; r->offset=offset;
    snprintf(r->name,sizeof(r->name),"%s",s->name);
    r->data.size=corne_v21_source_read(s,offset,r->data.bytes,sizeof(r->data.bytes));
    return 0;
}
/* Exact scopes from the pinned DYA modules. Never use a wildcard or
 * erase the Bluetooth/settings partition. Suppress per-setting RPC
 * notifications just as the upstream reset handler does. */
static int reset_dya_scope(const char *name) {
    zmk_custom_settings_notify_suppress_begin();
    int rc=zmk_custom_settings_reset_scope(name,NULL,NULL,NULL);
    zmk_custom_settings_notify_suppress_end();
    return rc;
}
extern int corne_layer_flash_page(unsigned page,int32_t *out);
extern int corne_layer_flash_set(unsigned layer,unsigned on,unsigned off);
extern int corne_layer_flash_reset(void);
extern int corne_layer_flash_page2(unsigned page,int32_t *out);
extern int corne_layer_glow_page(unsigned page,int32_t *out);
extern int corne_layer_glow_set(unsigned layer,int32_t color);
extern int corne_layer_glow_reset(void);
extern int corne_event_flash_page(unsigned page,int32_t *out);
extern int corne_event_flash_set(unsigned slot,unsigned kind,uint32_t id,unsigned profile);
extern int corne_event_flash_reset(void);
extern int corne_caps_get(int32_t *out);
extern int corne_caps_set(const int32_t *v);
extern int corne_caps_reset(void);
extern int corne_led_test(unsigned side,unsigned pixel);
extern int corne_diag_send(unsigned side,uint32_t mask,unsigned palette,unsigned mode,unsigned token);
extern void corne_diag_status(int32_t *out);
static int reset_scope_impl(corne_v21_Response *r,unsigned mask,bool peer) {
    // Deliberately scoped; never erase bonds, split identity, or unrelated settings.
    if (!mask || (mask&~CORNE_RESET_ALL)) return -EINVAL;
    unsigned done=0; int rc=0;
    if (mask&1u) {
        for (unsigned i=0;i<corne_ht_count();i++) { rc=corne_ht_reset(i); if (rc) goto end; }
        done|=1;
    }
    if (mask&2u) {
        rc=corne_v21_encoder_reset_all(); if (rc) goto end;
        done|=2;
    }
    if (mask&4u) {
        rc=corne_v21_rgb_reset(); if (rc) goto end;
        done|=4;
        int32_t v[CORNE_V21_RGB_VALUES]; rc=corne_v21_rgb_get(v);
        if (!rc && peer) rc=rgb_peer(v);
        if (rc) goto end;
    }
    if (mask&16u) {
        rc=zmk_keymap_reset_settings(); if (rc) goto end;
        done|=16;
    }
    if (mask&8u) {
        if (peer && !corne_split_peer_connected()) { rc=-ENOTCONN; goto end; }
        rc=corne_v18_set_limits((struct corne_v18_limits){CONFIG_ZMK_IDLE_TIMEOUT,CONFIG_ZMK_IDLE_SLEEP_TIMEOUT});
        if (rc) goto end;
        done|=8;
        if(peer)rc=corne_v18_send_limits();
        if (rc) goto end;
    }
    if (mask&32u) {
        rc=corne_radio_save(0,CONFIG_BT_CTLR_TX_PWR_DBM);
        if (rc==-ENOTCONN) rc=0; /* no active override survives a disconnect */
        if (rc) goto end;
        done|=32;
    }
    if (mask&64u) {
        rc=reset_dya_scope(ZMK_RUNTIME_MACRO_SUBSYSTEM_ID);
        if (rc) goto end;
        done|=64;
    }
    if (mask&128u) {
        rc=reset_dya_scope(ZMK_RUNTIME_COMBO_SUBSYSTEM_ID);
        /* A direct scope reset bypasses the combo setter. Refresh decoded
         * cache even if some records were reset before an error. */
        zmk_runtime_combo_invalidate_cache();
        if (rc) goto end;
        done|=128;
    }
    if (mask&256u) {
        rc=reset_dya_scope(ZMK_RUNTIME_TAPDANCE_SUBSYSTEM_ID);
        if (rc) goto end;
        done|=256;
    }
    if (mask&512u) {
        rc=reset_dya_scope("cormoran__default_layer");
        if (rc) goto end;
        zmk_default_layer_resolve_and_apply("Corne user reset");
        done|=512;
    }
    if (mask&1024u) {
        /* Only overrides are user preferences; keep detected OS data. */
        zmk_custom_settings_notify_suppress_begin();
        rc=zmk_custom_settings_reset_scope("cormoran__os_detection","ble_override",NULL,NULL);
        zmk_custom_settings_notify_suppress_end();
        if (rc) goto end;
        done|=1024;
    }
    if (mask&2048u) {
        rc=corne_v21_watchdog_configure(0);
        if (rc) goto end;
        corne_v21_diag_capture(false,true);
        corne_trace_control(0);corne_trace_control(2);
        corne_raw_capture(2);
        if(peer){rc=raw_peer(2);if(rc)goto end;}
        if(peer)rc=monitor_peer(0);
        if (rc) goto end;
        done|=2048;
    }
    if (mask&4096u) {
        rc=corne_static_reset_all(); if (rc) goto end;
        done|=4096u;
    }
    if (mask&8192u) {
        rc=corne_pointer_reset(); if (rc) goto end;
        done|=8192u;
    }
    if (mask&16384u) {
        if(peer&&!corne_split_peer_connected()){rc=-ENOTCONN;goto end;}
        rc=corne_style_reset();if(rc)goto end;
        rc=corne_layer_flash_reset();if(rc)goto end;
        rc=corne_layer_glow_reset();if(rc)goto end;
        rc=corne_event_flash_reset();if(rc)goto end;
        rc=corne_caps_reset();if(rc)goto end;
        rc=corne_columns_reset();if(rc)goto end;
        if(peer){const int32_t zero[3]={0};rc=corne_peer_command(CORNE_CONTROL_COLUMNS,255,zero,0);if(rc)goto end;}
        done|=16384u;if(peer){rc=style_peer(255,0);if(rc)goto end;}
    }
    if (mask&32768u) {
        if(peer&&!corne_split_peer_connected()){rc=-ENOTCONN;goto end;}
        rc=corne_radio_save(1,CONFIG_BT_CTLR_TX_PWR_DBM);if(rc)goto end;
        if(peer){rc=radio_peer(4);if(rc)goto end;}
        done|=32768u;
    }
    if(mask&65536u){
        if(peer&&!corne_split_peer_connected()){rc=-ENOTCONN;goto end;}
        rc=corne_widget_policy_reset();if(rc)goto end;
        int32_t v[CORNE_WIDGET_POLICY_VALUES];rc=corne_widget_policy_get(1,v);if(rc)goto end;
        done|=65536u;if(peer){rc=policy_peer(v);if(rc)goto end;}
    }
    if(mask&131072u){rc=corne_v21_ble_labels_reset();if(rc)goto end;done|=131072u;}
end:
    r->values_count=1; r->values[0]=done; return rc;
}
int corne_recovery_local_reset(void){
    corne_v21_Response r=corne_v21_Response_init_zero;
    int rc=reset_scope_impl(&r,CORNE_RESET_ALL,false);if(rc)return rc;
    extern int corne_rgb_flush_settings(void);
    extern int corne_widget_flush_settings(void);
    rc=corne_rgb_flush_settings();if(rc)return rc;
    rc=corne_widget_flush_settings();if(rc)return rc;
    rc=corne_queue_reset_all();if(rc)return rc;
    return corne_link_reset_all();
}
static int queue_peer(int32_t n){
    if(!corne_queue_valid(n))return -ERANGE;
    if(!corne_split_peer_connected())return -ENOTCONN;
    struct zmk_behavior_binding b={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(rgb_ug)),.param1=CORNE_QUEUE_TAG,.param2=(uint32_t)n};
    struct zmk_behavior_binding_event ev={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&b,ev,true);
}
/* A complete independently validated flash record in one confirmed write. */
static int flash_peer_record(unsigned profile,const int32_t *v,bool reset){
    if(!corne_split_peer_connected())return -ENOTCONN;
    if(corne_activity_sleep_transition())return -EBUSY;
    return corne_peer_command(reset?CORNE_CONTROL_FLASH_RESET:CORNE_CONTROL_FLASH,profile,v,0);
}
static bool handle_v21(const zmk_custom_CallRequest *raw,pb_callback_t *encode) {
    corne_v21_Response *r=ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(corne__v21,encode);
    *r=(corne_v21_Response)corne_v21_Response_init_zero;
    r->protocol=CORNE_V21_PROTOCOL;
    corne_v21_Request q=corne_v21_Request_init_zero;
    pb_istream_t in=pb_istream_from_buffer(raw->payload.bytes,raw->payload.size);
    if (!pb_decode(&in,corne_v21_Request_fields,&q)) { r->status=-EINVAL; return true; }
    r->index=q.index;
    if (q.op!=0 && q.protocol!=CORNE_V21_PROTOCOL) { r->status=-EPROTONOSUPPORT; return true; }
    /* Source files may contain user macro strings. Do not disclose them while
     * the Studio transport is locked. Capability discovery remains public. */
    if ((q.op==2 || q.op==3) && zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        r->status=-EACCES; return true;
    }
    /* These session-control calls mutate only RAM; they must not reset the
     * activity timer. Explicit stop remains available during idle/sleep transition. */
    if ((q.op==9 || q.op==13) &&
        zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        r->status=-EACCES; return true;
    }
    if ((q.op==9 || q.op==13) && q.index!=0 && corne_activity_sleep_transition()) {
        r->status=-EBUSY; return true;
    }
    if (q.op>=14 && zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        r->status=-EACCES; return true;
    }
    bool writes=q.op==30 || q.op==32 || q.op==34 || q.op==35 || q.op==36 || q.op==38 || q.op==27 || q.op==21 || q.op==16 || q.op==17 || q.op==19 || q.op==4 || q.op==5 || q.op==7 || q.op==8 || q.op==12 || q.op==42 || q.op==43 || q.op==46 || q.op==47 || q.op==51 || q.op==53 || q.op==55||q.op==57||q.op==59||q.op==60||q.op==62||q.op==63||q.op==66;
    bool lighting_write=q.op==7||q.op==21||q.op==30||q.op==46||q.op==47||q.op==51||q.op==53||q.op==55||q.op==57||q.op==59||q.op==62||q.op==60||q.op==63||q.op==66;
    enum zmk_activity_state activity=zmk_activity_get_state();
    if (writes && (zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED ||
        (activity!=ZMK_ACTIVITY_ACTIVE&&!(lighting_write&&activity==ZMK_ACTIVITY_IDLE)) ||
        corne_activity_sleep_transition())) {
        r->status=-EBUSY; return true;
    }
    if(writes && q.op!=36 && q.op!=38 && !(q.op==8&&q.index==CORNE_RESET_ALL) && corne_recovery_pending()){
        r->status=-EBUSY;return true;
    }
    switch (q.op) {
    case 0: // Capabilities: protocol, counts, radio compiled defaults, supported reset mask.
        r->values_count=10; r->values[9]=255; r->values[0]=corne_ht_count();
        r->values[1]=ARRAY_SIZE(corne_v21_sources); r->values[2]=40;
        r->values[3]=CONFIG_BT_CTLR_TX_PWR_DBM; r->values[4]=4;
        r->values[5]=CORNE_RESET_ALL; r->values[6]=2; r->values[7]=IS_ENABLED(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL); // software monitor mode control, no auto-reset
        r->values[8]=15000;
        break;
    case 1: { // Status, cached values only; -1 means not yet known.
        uint32_t age=UINT32_MAX;
        r->values_count=11;
        r->values[0]=corne_battery_read_percent();
        r->values[1]=corne_split_peer_connected()?corne_v21_right_battery(&age):-1;
        r->values[2]=age<=INT32_MAX?(int32_t)age:-1;
        r->values[3]=corne_split_peer_connected();
        r->values[4]=(int32_t)corne_boot_resetreas;
        r->values[5]=zmk_activity_get_state();
        r->values[6]=(int32_t)corne_v21_watchdog_incidents();
        r->values[7]=corne_v21_watchdog_enabled();
        struct corne_v18_limits limits=corne_v18_get_limits();
        r->values[8]=limits.idle_ms; r->values[9]=limits.sleep_ms;
        r->values[10]=corne_v21_watchdog_mode();
        break;
    }
    case 2: r->status=source_page(r,q.index,q.offset); break;
    case 3: r->status=get_hold(r,q.index,q.offset==1); break;
    case 4: {
        if (q.values_count!=CORNE_V21_HT_VALUES) { r->status=-EINVAL; break; }
        struct corne_ht_values v; memcpy(v.v,q.values,sizeof(v.v));
        r->status=corne_ht_set(q.index,&v);
        if (!r->status) r->status=get_hold(r,q.index,false);
        break;
    }
    case 5: r->status=corne_ht_reset(q.index);
        if (!r->status) r->status=get_hold(r,q.index,false);
        break;
    case 6: r->status=corne_v21_rgb_get(r->values);
        if (!r->status) r->values_count=CORNE_V21_RGB_VALUES;
        break;
    case 7: // 0 left, 1 both, 2 right only; V27 confirms right persistence.
        if (q.index>2 || q.values_count!=CORNE_V21_RGB_VALUES || !corne_rgb_valid(q.values)) {
            r->status=-EINVAL; break;
        }
        if (q.index && !corne_split_peer_connected()) { r->status=-ENOTCONN; break; }
        if(q.index==2){r->status=rgb_peer(q.values);break;}
        r->status=corne_v21_rgb_set(q.values);
        if (!r->status) {
            r->values_count=CORNE_V21_RGB_VALUES;
            r->status=corne_v21_rgb_get(r->values);
            if (!r->status && q.index==1) r->status=rgb_peer(r->values);
        }
        break;
    case 8:
        if(q.index==CORNE_RESET_ALL){r->status=corne_recovery_start(r->values);r->values_count=5;}
        else r->status=reset_scope_impl(r,q.index,true);
        break;
    case 9: // Start/stop/reset logical diagnostics, RAM only.
        if (q.index>2) { r->status=-EINVAL; break; }
        corne_v21_diag_capture(q.index==1,q.index==2); break;
    case 10:
        if(zmk_studio_core_get_lock_state()!=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED){r->status=-EACCES;break;}
        r->status=corne_v21_diag_get(q.index,r->values);
        if (!r->status) r->values_count=6;
        break;
    case 11:
        r->status=corne_v21_host_power(false,0,r->values);
        if (!r->status) r->values_count=1;
        break;
    case 12:
        if (q.values_count!=1) { r->status=-EINVAL; break; }
        r->status=corne_v21_host_power(true,q.values[0],r->values);
        if (!r->status) r->values_count=1;
        break;
    case 13: { // Off / session (renew) / explicit continuous, boot-local.
        if (q.index>2) { r->status=-EINVAL; break; }
        r->status=corne_v21_watchdog_configure(q.index);
        if (!r->status) {
            r->values_count=3;
            r->values[0]=corne_v21_watchdog_mode();
            r->values[1]=corne_v21_watchdog_enabled();
            /* Queue acceptance, not remote confirmation. A lost session
             * stop or renewal expires on the right independently. */
            r->values[2]=monitor_peer(q.index);
        }
        break;
    }
    case 14: // Actual compiled catalog counts (macro, dance, combo).
        r->values_count=4;
        for(unsigned k=0;k<3;k++)r->values[k]=corne_static_count(k);
        r->values[3]=CORNE_STATIC_LIMIT;
        break;
    case 15: { // Effective, compiled or staged field; explicit read-only marker.
        struct corne_static_field f;const char *target;unsigned state;
        r->status=corne_static_get(q.index>>16,q.index&65535u,q.offset&65535u,q.offset>>16,&f,&target,&state);
        if(r->status)break;
        if(strlen(f.owner)>=sizeof(r->name)||(target&&strlen(target)>=sizeof(r->data.bytes))){r->status=-EOVERFLOW;break;}
        snprintf(r->name,sizeof(r->name),"%s",f.owner);r->total=f.fields;r->offset=q.offset;
        memcpy(r->values,f.v,f.count*sizeof(int32_t));r->values[f.count]=f.editable;r->values[f.count+1]=state;r->values_count=f.count+2;
        if(target){r->data.size=strlen(target);memcpy(r->data.bytes,target,r->data.size);}
        break;
    }
    case 16: // Stage one validated field. No native mutations until restart.
        r->status=corne_static_set(q.index>>16,q.index&65535u,q.offset,q.values,q.values_count);break;
    case 17: // Reset one field, or all fields of an action with offset 65535.
        r->status=corne_static_reset(q.index>>16,q.index&65535u,q.offset);break;
    case 18: // Pointer movement / scroll; offset 1 = compiled defaults.
        r->status=corne_pointer_get(q.index,q.offset==1,r->values);
        if(!r->status)r->values_count=CORNE_POINTER_VALUES;
        break;
    case 19:
        if(q.values_count!=CORNE_POINTER_VALUES){r->status=-EINVAL;break;}
        r->status=corne_pointer_set(q.index,q.values);
        if(!r->status){r->status=corne_pointer_get(q.index,false,r->values);if(!r->status)r->values_count=CORNE_POINTER_VALUES;}
        break;
    case 20:
        r->status=corne_style_get(q.offset==1,r->values);if(!r->status)r->values_count=CORNE_STYLE_COUNT;break;
    case 21:
        if((q.index>=CORNE_STYLE_COUNT&&q.index!=255)||q.offset>2||q.values_count!=(q.index==255?0:1)){r->status=-EINVAL;break;}
        if(q.offset&&!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        if(q.offset!=2)r->status=q.index==255?corne_style_reset():corne_style_set(q.index,q.values[0]);
        if(!r->status&&q.offset)r->status=style_peer(q.index,q.index==255?0:q.values[0]);
        break;
    case 22: // Start one peer read; poll returned ticket, no background retry.
        if(corne_activity_sleep_transition()){r->status=-EBUSY;break;}
        if(!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        r->status=corne_peer_read(q.index,r->values);if(!r->status)r->values_count=1;break;
    case 23:
        r->status=corne_peer_result(q.index,r->values);if(!r->status)r->values_count=5;break;
    case 24: // Raw matrix lease control; stop and clear allowed during idle.
        if(q.index>2||q.offset>1){r->status=-EINVAL;break;}
        if(q.index==1&&corne_activity_sleep_transition()){r->status=-EBUSY;break;}
        corne_raw_capture(q.index);if(q.offset)r->status=raw_peer(q.index);break;
    case 25:
        r->status=corne_raw_get(q.index,r->values);if(!r->status)r->values_count=5;break;
    case 26: // Local host/split desired and actual; right split via peer page 7.
        r->status=corne_radio_status(q.index,true,r->values);if(!r->status)r->values_count=4;break;
    case 27: // Host(0), central split(1), peripheral split(2). Persist explicit request.
        if(q.index>2||q.values_count!=1){r->status=-EINVAL;break;}
        if(q.index==2){if(q.values[0]<0||q.values[0]>4){r->status=-ERANGE;break;}r->status=radio_peer(q.values[0]);}
        else r->status=corne_radio_save(q.index,q.values[0]);
        break;
    case 28:
        r->status=corne_stack_get(r->values);if(!r->status)r->values_count=4;break;
    case 29: // Local widget policy, view 0 active, 1 default, 2 saved.
        r->status=corne_widget_policy_get(q.offset,r->values);if(!r->status)r->values_count=CORNE_WIDGET_POLICY_VALUES;break;
    case 30: // Explicit full policy save: index 0 local, 1 both, 2 right.
        if(q.index>2||q.values_count!=CORNE_WIDGET_POLICY_VALUES||q.values[0]<0||q.values[0]>1||
           q.values[1]<1||q.values[1]>60||q.values[2]<0||q.values[2]>1){r->status=-EINVAL;break;}
        if(q.index&&!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        if(q.index!=2)r->status=corne_widget_policy_set(q.values);
        if(!r->status&&q.index)r->status=policy_peer(q.values);
        break;
    case 31: // Local queue status; right via peer pages 10 and 13.
        r->status=corne_queue_status(q.index,r->values);if(!r->status)r->values_count=6;break;
    case 32: // Queue: 0 central RX, 1 central commands, 2 right TX.
        if(q.index>2||q.values_count!=1){r->status=-EINVAL;break;}
        r->status=q.index==2?queue_peer(q.values[0]):corne_queue_set(q.index,q.values[0]);break;
    case 33: // Actual negotiated link values, 0 host, 1 split.
        r->status=corne_link_status(q.index,r->values);if(!r->status)r->values_count=12;break;
    case 34: // Begin a 30-second uncommitted latency trial.
        if(q.values_count!=1){r->status=-EINVAL;break;}
        r->status=corne_link_trial(q.index,q.values[0]);break;
    case 35: // Confirm/cancel only after negotiated readback.
        if(q.offset>1){r->status=-EINVAL;break;}
        r->status=corne_link_confirm(q.index,q.offset==1);break;
    case 36: // FACTORY reset of both settings partitions, INCLUDING Bluetooth bonds.
        r->status=corne_recovery_start(r->values);r->values_count=5;break;
    case 37: // Recovery status, available even when reset is pending.
        corne_recovery_status(r->values);r->values_count=5;break;
    case 38: // Resume the same pending recovery ID, never start a second one.
        r->status=corne_recovery_resume();break;
    case 39: // Additional operation revision and persistence schema.
        r->values_count=6;r->values[0]=CORNE_SERVICE_SCHEMA;r->values[1]=CORNE_V22_REVISION;
        r->values[2]=CORNE_QUEUE_MIN;r->values[3]=CORNE_QUEUE_MAX;r->values[4]=CORNE_LATENCY_MAX;r->values[5]=8u|16u|32u|64u|256u|512u|1024u|2048u|4096u|8192u|16384u;break; /* V27 split messages + V28.2 layer flash routes */
    case 40: // On-demand central resources; no permanent monitor.
        if(q.offset>1||q.index>4){r->status=-EINVAL;break;}
        r->values_count=4;
        if(q.index==0)corne_resources_memory(r->values);
        else if(q.index==1)corne_resources_uptime(r->values);
        else if(q.index==2)corne_resources_nvs(q.offset==1,r->values);
        else if(q.index==3)corne_resources_heap(r->values);
        else corne_resources_cpu(q.offset,r->values);
        break;
    case 41: { // Independent Hold-Tap slot, active state and actual native ID.
        const char *device;char label[25]={0};
        r->status=corne_runtime_ht_get(q.index,r->values,&device,label);
        if(!r->status){
            r->values_count=10;r->total=CORNE_RUNTIME_HT_SLOTS;
            r->offset=zmk_behavior_get_local_id(device);
            snprintf(r->name,sizeof(r->name),"%s",device);
            r->data.size=strlen(label);memcpy(r->data.bytes,label,r->data.size);
        }
        break;
    }
    case 42: // Create/update. 15 words; label occupies last six little-endian words.
        if(q.values_count!=15){r->status=-EINVAL;break;}
        r->status=corne_runtime_ht_set(q.index,q.values);break;
    case 43: // Delete unused slot, refusing direct keymap references.
        if(q.values_count){r->status=-EINVAL;break;}
        r->status=corne_runtime_ht_clear(q.index);break;
    case 44: { // Allowed nonrecursive native targets.
        const char *name;
        r->status=corne_runtime_ht_target(q.index,&name);
        if(!r->status){r->total=corne_runtime_ht_target_count();
            r->offset=zmk_behavior_get_local_id(name);snprintf(r->name,sizeof(r->name),"%s",name);}
        break;
    }
    case 45:
        if(q.offset>1){r->status=-EINVAL;break;}
        r->status=corne_flash_get(q.index,q.offset==1,r->values);
        if(!r->status)r->values_count=CORNE_FLASH_FIELDS;
        break;
    case 46: // 0 local, 1 both, 2 right; empty value list resets one profile.
        if(q.index>=CORNE_FLASH_PROFILES||q.offset>2||
            (q.values_count!=0&&q.values_count!=CORNE_FLASH_FIELDS)||
            (q.values_count&&!corne_flash_valid(q.index,q.values))){r->status=-EINVAL;break;}
        if(q.offset&&!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        if(q.offset!=2)r->status=q.values_count?corne_flash_set(q.index,q.values):corne_flash_reset(q.index);
        if(!r->status&&q.offset)r->status=flash_peer_record(q.index,q.values,!q.values_count);
        break;
    case 47: // Explicit resend of the complete current RGB record to right.
        r->status=corne_v21_rgb_get(r->values);
        if(!r->status){r->values_count=CORNE_V21_RGB_VALUES;r->status=rgb_peer(r->values);}
        break;
    case 48: // Feature descriptor. Factory-reset semantics are version 2.
        r->values_count=7;r->values[0]=CORNE_V22_REVISION;r->values[1]=CORNE_RUNTIME_HT_SLOTS;
        r->values[2]=corne_runtime_ht_target_count();r->values[3]=CORNE_FLASH_PROFILES;
        r->values[4]=CORNE_FLASH_FIELDS;r->values[5]=2;r->values[6]=5;break;
    case 49: // Read-only cache change detector; no settings writes.
        if(q.index||q.offset||q.values_count){r->status=-EINVAL;break;}
        r->status=corne_cache_stamp(r->values);
        if(!r->status){r->values_count=4;snprintf(r->name,sizeof(r->name),"%s",CORNE_CONFIG_VERSION);}
        break;
    case 50: /* 16 packed layer routes per page; read actual central map. */
        if(q.offset||q.values_count||q.index>1){r->status=-EINVAL;break;}
        r->status=corne_layer_flash_page(q.index,r->values);
        if(!r->status)r->values_count=16;
        break;
    case 51: /* One layer: [activation profile, deactivation profile]. */
        if(q.offset||q.values_count!=2||q.index>=32||
           q.values[0]<0||q.values[0]>7||q.values[1]<0||q.values[1]>7){
            r->status=-EINVAL;break;
        }
        r->status=corne_layer_flash_set(q.index,q.values[0],q.values[1]);
        break;
    case 52: /* Extended layer routes, 16 packed uint16 values. */
    case 54: /* Optional steady glow, -1 disabled or 0..0xffffff. */
        if(q.offset||q.values_count||q.index>1){r->status=-EINVAL;break;}
        r->status=q.op==52?corne_layer_flash_page2(q.index,r->values):corne_layer_glow_page(q.index,r->values);
        if(!r->status)r->values_count=16;
        break;
    case 53:
        if(q.offset||q.values_count!=2||q.index>=32||q.values[0]<0||q.values[0]>71||q.values[1]<0||q.values[1]>71){r->status=-EINVAL;break;}
        r->status=corne_layer_flash_set(q.index,q.values[0],q.values[1]);break;
    case 55:
        if(q.offset||q.values_count!=1||q.index>=32){r->status=-EINVAL;break;}
        r->status=corne_layer_glow_set(q.index,q.values[0]);break;
    case 56:
        if(q.offset||q.values_count||q.index>=13){r->status=-EINVAL;break;}
        r->status=corne_event_flash_page(q.index,r->values);if(!r->status)r->values_count=15;break;
    case 57:
        if(q.offset||q.values_count!=3||q.index>=64||q.values[0]<0||q.values[1]<0||q.values[2]<0){r->status=-EINVAL;break;}
        r->status=corne_event_flash_set(q.index,q.values[0],q.values[1],q.values[2]);break;
    case 58: case 59: r->status=-ENOTSUP;break;
    case 61:
        if(q.index||q.offset||q.values_count){r->status=-EINVAL;break;}
        r->status=corne_caps_get(r->values);if(!r->status)r->values_count=5;break;
    case 62:
        if(q.index||q.offset||q.values_count!=5){r->status=-EINVAL;break;}
        r->status=corne_caps_set(q.values);break;
    case 60:
        if(q.index>1||q.offset||q.values_count!=1||q.values[0]<0||q.values[0]>=21){r->status=-EINVAL;break;}
        if(q.index&&!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        r->status=corne_led_test(q.index,q.values[0]);break;
    case 63: /* Volatile test mask, palette, mode, token. */
        if(q.index>1||q.offset||q.values_count!=4||q.values[0]<0||q.values[1]<0||q.values[2]<0||q.values[3]<=0){
            r->status=-EINVAL;break;
        }
        if(q.index&&!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        r->status=corne_diag_send(q.index,q.values[0],q.values[1],q.values[2],q.values[3]);break;
    case 64: /* Local execution result, not a physical light sensor. */
        if(q.index||q.offset||q.values_count){r->status=-EINVAL;break;}
        corne_diag_status(r->values);r->values_count=4;break;
    case 65:
        if(q.index>=CORNE_COL_KEYS||q.offset||q.values_count){r->status=-EINVAL;break;}
        r->status=corne_columns_get(q.index,r->values);if(!r->status)r->values_count=3;break;
    case 66:
        if(q.index>=CORNE_COL_KEYS||q.offset>2||q.values_count!=3||!corne_columns_valid(q.index,q.values)){r->status=-EINVAL;break;}
        if(q.offset&&!corne_split_peer_connected()){r->status=-ENOTCONN;break;}
        if(q.offset!=2)r->status=corne_columns_set(q.index,q.values);
        if(!r->status&&q.offset)r->status=corne_peer_command(CORNE_CONTROL_COLUMNS,q.index,q.values,0);
        break;
    case 67: /* Trace lease: stop, renew, clear. */
        if(q.index>2||q.offset||q.values_count){r->status=-EINVAL;break;}
        if(q.index==1&&(corne_activity_sleep_transition()||corne_recovery_pending())){r->status=-EBUSY;break;}
        corne_trace_control(q.index);break;
    case 68: { /* Up to 3 actual firmware records, bounded, destructive read. */
        if(q.index||q.offset||q.values_count){r->status=-EINVAL;break;}
        uint32_t remaining=0,dropped=0;
        unsigned n=corne_trace_read(r->values,r->data.bytes,&remaining,&dropped);
        r->values_count=5u*n;r->data.size=32u*n;r->offset=remaining;r->total=dropped;break;
    }
    case 69: { /* V38 passive local power audit. Right: peer pages 219..221. */
        if(q.index>2||q.offset||q.values_count){r->status=-EINVAL;break;}
        extern int corne_power_audit_page(unsigned page,int32_t *out);
        r->status=corne_power_audit_page(q.index,r->values);
        if(!r->status)r->values_count=4;
        break;
    }
    default: r->status=-ENOTSUP; break;
    }
    return true;
}
