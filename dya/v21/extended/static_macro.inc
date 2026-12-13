/* SPDX-License-Identifier: MIT -- compiled native macros; override only at boot. */
#include "corne_static_api.h"
#define CORNE_MACRO_ROW(n) DEVICE_DT_GET(n),
static const struct device *const corne_macros[]={
    DT_FOREACH_STATUS_OKAY(zmk_behavior_macro,CORNE_MACRO_ROW)
    DT_FOREACH_STATUS_OKAY(zmk_behavior_macro_one_param,CORNE_MACRO_ROW)
    DT_FOREACH_STATUS_OKAY(zmk_behavior_macro_two_param,CORNE_MACRO_ROW)
};
unsigned corne_macro_count(void){return ARRAY_SIZE(corne_macros);}
int corne_macro_field(unsigned i,unsigned f,struct corne_static_field *out,const int32_t *set){
    if(i>=ARRAY_SIZE(corne_macros))return -ENOENT;
    const struct device *dev=corne_macros[i];
    /* Native MACRO_INST declares this object mutable, not in ROM. */
    struct behavior_macro_config *cfg=(struct behavior_macro_config *)dev->config;
    if(f>cfg->count)return -ENOENT;
    *out=(struct corne_static_field){.owner=dev->name,.fields=cfg->count+1,.editable=true};
    if(!f){
        out->count=2; out->v[0]=cfg->default_wait_ms;out->v[1]=cfg->default_tap_ms;
        if(set){
            if(set[0]<0||set[0]>5000||set[1]<0||set[1]>5000)return -ERANGE;
            cfg->default_wait_ms=set[0];cfg->default_tap_ms=set[1];
        }
    }else{
        out->binding=&cfg->bindings[f-1];out->count=3;
        /* Preserve press/release control topology and all parameter routing.
         * Editing a timed control is supported, editing other control nodes
         * is not. In a macro with press/release, only timings are editable:
         * editing one half of a held-key pair could leave a stuck key. */
        bool timing=IS_WAIT_TIME(out->binding->behavior_dev)||IS_TAP_TIME(out->binding->behavior_dev);
        bool simple=true;
        for(unsigned j=0;j<cfg->count;j++){
            const char *n=cfg->bindings[j].behavior_dev;
            if(IS_PRESS_MODE(n)||IS_RELEASE_MODE(n)||IS_PAUSE(n)||IS_P1TO1(n)||IS_P1TO2(n)||IS_P2TO1(n)||IS_P2TO2(n))simple=false;
        }
        struct behavior_macro_trigger_state probe={0};
        bool control=handle_control_binding(&probe,out->binding)||IS_PAUSE(out->binding->behavior_dev);
        out->editable=timing||(simple&&!control);
        /* Generic validator treats a timing-only field as a special case. */
        if(timing)out->count=4;
    }
    return 0;
}
void corne_macro_refresh(void){
    for(unsigned i=0;i<ARRAY_SIZE(corne_macros);i++){
        struct behavior_macro_state *state=corne_macros[i]->data;
        state->release_state=(struct behavior_macro_trigger_state){0};
        (void)behavior_macro_init(corne_macros[i]);
    }
}
