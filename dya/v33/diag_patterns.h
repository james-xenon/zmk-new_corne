/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_DIAG_MASK 0x1fffffu
#define CORNE_DIAG_TAG 0x80000000u
#define CORNE_DIAG_PAGE 146u
#define CORNE_DIAG_QUEUED 1
#define CORNE_DIAG_RUNNING 2
#define CORNE_DIAG_DONE 3
#define CORNE_DIAG_FAILED 4
/* 0: full 21; 1: blank + >=5ms + repeated full frame;
 * 2: blank + >=5ms + short frame of first seven addresses. */
static inline bool corne_diag_valid(uint32_t mask,unsigned palette,unsigned mode,unsigned token){
    return mask<=CORNE_DIAG_MASK&&palette<=4u&&mode<=2u&&token>0u&&token<=65535u&&
           (mode!=2u||mask<=127u);
}
static inline uint32_t corne_diag_pack(unsigned palette,unsigned mode,unsigned token){
    return CORNE_DIAG_TAG|((uint32_t)token<<8)|((uint32_t)palette<<2)|mode;
}
static inline bool corne_diag_unpack(uint32_t param,uint32_t mask,unsigned *palette,unsigned *mode,unsigned *token){
    if((param&0xff0000e0u)!=CORNE_DIAG_TAG)return false;
    *palette=(param>>2)&7u;*mode=param&3u;*token=(param>>8)&65535u;
    return corne_diag_valid(mask,*palette,*mode,*token);
}
/* Keep each channel at <= 48/255, even for full-strip tests. */
static inline uint32_t corne_diag_rgb(unsigned palette,unsigned index){
    static const uint32_t colors[]={0x303030u,0x300000u,0x003000u,0x000030u};
    return colors[palette==4u?1u+index%3u:palette];
}
