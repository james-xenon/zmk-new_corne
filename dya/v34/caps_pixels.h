/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_CAPS_PIXELS 21u
#define CORNE_CAPS_MASK 0x1fffffu
#define CORNE_CAPS_TAG 0x70000000u
#define CORNE_LED_TEST_TAG 0x60000000u
struct corne_caps_config {
    uint32_t color,left,right;
    uint8_t brightness,mode,reserved[2];
};
struct corne_caps_v31 {uint32_t color;uint8_t left,right,brightness,mode;};
static inline uint32_t corne_caps_expand(uint32_t groups){
    return groups|(groups<<7)|(groups<<14);
}
static inline struct corne_caps_config corne_caps_defaults(void){
    /* Original pre-V31 buffer_range(start=0,count=2). */
    return (struct corne_caps_config){.color=0x8000ffu,.left=3,.brightness=50};
}
static inline bool corne_caps_valid(struct corne_caps_config c){
    return c.color<=0xffffffu&&c.left<=CORNE_CAPS_MASK&&c.right<=CORNE_CAPS_MASK&&
           c.brightness<=100u&&c.mode<=3u&&!c.reserved[0]&&!c.reserved[1];
}
static inline bool corne_caps_migrate(struct corne_caps_v31 old,struct corne_caps_config *out){
    if(old.left>127u||old.right>127u||old.color>0xffffffu||old.brightness>100u||old.mode>3u)return false;
    *out=(struct corne_caps_config){.color=old.color,.left=corne_caps_expand(old.left),
        .right=corne_caps_expand(old.right),.brightness=old.brightness,.mode=old.mode};
    return true;
}
/* One existing split behavior message. 21 mask bits, 24 RGB bits,
 * 7 brightness bits, 2 effect bits, 6 sequence bits and 4 tag bits. */
static inline uint32_t corne_caps_wire(uint32_t mask,uint8_t mode,uint8_t seq){
    return CORNE_CAPS_TAG|((uint32_t)(mode>>1)<<27)|((uint32_t)(seq&63u)<<21)|mask;
}
static inline uint32_t corne_caps_wire_color(uint32_t color,uint8_t brightness,uint8_t mode){
    return color|((uint32_t)brightness<<24)|((uint32_t)(mode&1u)<<31);
}
static inline bool corne_caps_wire_valid(uint32_t param,uint32_t payload){
    return (param&0xf0000000u)==CORNE_CAPS_TAG&&((payload>>24)&127u)<=100u;
}
static inline bool corne_caps_newer(uint8_t seq,uint8_t prior){
    unsigned delta=(seq-prior)&63u;return delta&&delta<32u;
}
static inline uint8_t corne_caps_level(unsigned mode,unsigned pixel,uint32_t elapsed){
    if(mode==1){unsigned p=elapsed%1600u;if(p>800u)p=1600u-p;unsigned x=p*1000u/800u;unsigned e=x*x*(3000u-2u*x)/1000000u;return 15u+85u*e/1000u;}
    if(mode==2)return elapsed%1000u<500u?100u:0u;
    if(mode==3){unsigned p=(elapsed/8u+1200u-(pixel%6u)*200u)%1200u;
        unsigned d=p>600u?1200u-p:p;unsigned x=d>=400u?0u:1000u-d*1000u/400u;unsigned e=x*x*(3000u-2u*x)/1000000u;return 12u+88u*e/1000u;}
    return 100u;
}
