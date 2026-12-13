/* SPDX-License-Identifier: MIT */
#include "corne_static_api.h"
#define CORNE_DANCE_ROW(n) DEVICE_DT_GET(DT_DRV_INST(n)),
static const struct device *const corne_dances[]={DT_INST_FOREACH_STATUS_OKAY(CORNE_DANCE_ROW)};
unsigned corne_dance_count(void){return ARRAY_SIZE(corne_dances);}
int corne_dance_field(unsigned i,unsigned f,struct corne_static_field *out,const int32_t *set){
    if(i>=ARRAY_SIZE(corne_dances))return -ENOENT;
    const struct device *dev=corne_dances[i];
    struct behavior_tap_dance_config *cfg=(struct behavior_tap_dance_config *)dev->config;
    if(f>cfg->behavior_count)return -ENOENT;
    *out=(struct corne_static_field){.owner=dev->name,.fields=cfg->behavior_count+1,.editable=true};
    if(!f){
        out->count=1;out->v[0]=cfg->tapping_term_ms;
        if(set){if(set[0]<1||set[0]>5000)return -ERANGE;cfg->tapping_term_ms=set[0];}
    }else{out->binding=&cfg->behaviors[f-1];out->count=3;}
    return 0;
}
