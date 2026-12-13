/* SPDX-License-Identifier: MIT */
#include "corne_static_api.h"
#include <zmk/matrix.h>
unsigned corne_combo_count(void){return ARRAY_SIZE(combos);}
int corne_combo_field(unsigned i,unsigned f,struct corne_static_field *out,const int32_t *set){
    if(i>=ARRAY_SIZE(combos)||f>1)return -ENOENT;
    struct combo_cfg *c=&combos[i];
    *out=(struct corne_static_field){.owner=c->corne_name,.fields=2,.editable=true};
    if(f){out->binding=&c->behavior;out->count=3;return 0;}
    out->count=7;
    out->v[0]=c->timeout_ms;out->v[1]=c->require_prior_idle_ms;
    out->v[2]=c->slow_release;out->v[3]=(int32_t)c->layer_mask;
    out->v[6]=c->key_position_len;
    for(unsigned j=0;j<c->key_position_len;j++){
        unsigned p=c->key_positions[j];if(p>=64)return -ERANGE;
        out->v[4+p/32]=(int32_t)((uint32_t)out->v[4+p/32]|(1u<<(p%32)));
    }
    if(set){
        if(set[0]<1||set[0]>5000||set[1]<-1||set[1]>5000||set[2]<0||set[2]>1||set[6]!=c->key_position_len)return -ERANGE;
        unsigned count=0;uint32_t layers=(uint32_t)set[3];
        for(unsigned l=ZMK_KEYMAP_LAYERS_LEN;l<32;l++)if(layers&(1u<<l))return -ERANGE;
        for(unsigned p=0;p<64;p++)if((uint32_t)set[4+p/32]&(1u<<(p%32))){if(p>=ZMK_KEYMAP_LEN)return -ERANGE;count++;}
        if(count!=(unsigned)c->key_position_len)return -EINVAL;
        c->timeout_ms=set[0];c->require_prior_idle_ms=set[1];c->slow_release=set[2];c->layer_mask=layers;
        /* Keep original order when position set is unchanged. Equal-length
         * replacement preserves stock shortest-first priority and virtual IDs. */
        if(set[4]!=out->v[4]||set[5]!=out->v[5]){
            unsigned j=0;
            for(unsigned p=0;p<64;p++)if((uint32_t)set[4+p/32]&(1u<<(p%32)))c->key_positions[j++]=p;
        }
    }
    return 0;
}
void corne_combo_refresh(void){
    memset(combo_lookup,0,sizeof(combo_lookup));
    for(unsigned i=0;i<ARRAY_SIZE(combos);i++)initialize_combo(i);
}
