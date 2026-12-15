/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_CAPS_COLUMNS 7u
#define CORNE_CAPS_MASK 127u
#define CORNE_CAPS_TAG 0x50000000u
#define CORNE_LED_TEST_TAG 0x60000000u
/* Eight-byte persisted record, independent of host state and transport. */
struct corne_caps_config { uint32_t color; uint8_t left,right,brightness,mode; };
static inline struct corne_caps_config corne_caps_defaults(void){
    return (struct corne_caps_config){.color=0x8000ffu,.left=3,.right=0,.brightness=50,.mode=0};
}
static inline bool corne_caps_valid(struct corne_caps_config c){
    return c.color<=0xffffffu&&c.left<=127u&&c.right<=127u&&c.brightness<=100u&&c.mode<=3u;
}
static inline uint32_t corne_caps_wire(uint8_t mask,uint8_t brightness,uint8_t mode,uint16_t seq){
    return CORNE_CAPS_TAG|((uint32_t)(seq&0xfffu)<<16)|((uint32_t)mode<<14)|((uint32_t)brightness<<7)|mask;
}
static inline bool corne_caps_wire_valid(uint32_t param,uint32_t color){
    return (param&0xf0000000u)==CORNE_CAPS_TAG&&((param>>7)&127u)<=100u&&color<=0xffffffu;
}
static inline bool corne_caps_newer(uint16_t seq,uint16_t prior){
    unsigned delta=(seq-prior)&0xfffu;return delta&&delta<0x800u;
}
/* All animation is local. No radio packets are needed for animation frames. */
static inline uint8_t corne_caps_level(unsigned mode,unsigned column,uint32_t elapsed){
    if(mode==1){unsigned p=elapsed%1600u;if(p>800u)p=1600u-p;return 15u+85u*p/800u;}
    if(mode==2)return elapsed%1000u<500u?100u:0u;
    if(mode==3){unsigned p=(elapsed/8u+1400u-column*200u)%1400u;unsigned d=p>700u?1400u-p:p;return d>=400u?12u:100u-88u*d/400u;}
    return 100u;
}
