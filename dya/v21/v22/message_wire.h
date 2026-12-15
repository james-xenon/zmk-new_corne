/* SPDX-License-Identifier: MIT. V27 split message envelope. */
#pragma once
#include "corne_control_wire.h"
#define CORNE_MSG_UUID BT_UUID_128_ENCODE(0x6d2ae621,0x4ca0,0x46ae,0x9a33,0x2c6e21000100ULL)
#define CORNE_MSG_UUID_PTR BT_UUID_DECLARE_128(CORNE_MSG_UUID)
#define CORNE_MSG_REQUEST 0xc7u
#define CORNE_MSG_RESPONSE 0xd7u
#define CORNE_MSG_READ 0u
#define CORNE_MSG_RGB_PAGE 74u
#define CORNE_MSG_FLASH_PAGE 75u
#define CORNE_MSG_LAST_PAGE (CORNE_MSG_FLASH_PAGE + CORNE_FLASH_PROFILES - 1u)
static inline bool corne_msg_page_valid(unsigned page){
    return (page>=146u&&page<=218u)||page<=13||(page>=16&&page<=CORNE_MSG_LAST_PAGE&&page!=59);
}
/* The last two bytes of every existing control record are reserved zero.
 * Reuse them for a nonzero sequence number. No reset command on this lane. */
static inline int corne_msg_request(uint8_t *out,const uint8_t *packet,unsigned page,uint16_t seq){
    if(!seq)return -EINVAL;
    if(packet){
        if(packet[0]!=0xc4||packet[1]<=CORNE_CONTROL_RESET||packet[1]>CORNE_CONTROL_COLUMNS||
           packet[18]||packet[19])return -EINVAL;
        memcpy(out,packet,20);
    }else{
        if(!corne_msg_page_valid(page))return -ERANGE;
        memset(out,0,20);out[2]=page;
    }
    out[0]=CORNE_MSG_REQUEST;sys_put_le16(seq,out+18);
    return 0;
}
static inline int corne_msg_decode(const uint8_t *p,struct corne_control_record *r){
    if(p[0]!=CORNE_MSG_REQUEST||!sys_get_le16(p+18))return -EINVAL;
    if(p[1]==CORNE_MSG_READ){
        uint8_t canonical[20];
        int rc=corne_msg_request(canonical,NULL,p[2],sys_get_le16(p+18));
        return rc?rc:memcmp(p,canonical,20)?-EINVAL:0;
    }
    if(p[1]==CORNE_CONTROL_RESET)return -ENOTSUP;
    uint8_t canonical[20];memcpy(canonical,p,20);
    canonical[0]=0xc4;canonical[18]=canonical[19]=0;
    return corne_control_decode(canonical,r);
}
static inline void corne_msg_response(uint8_t *out,uint16_t seq,int rc,const int32_t *v){
    memset(out,0,20);out[0]=CORNE_MSG_RESPONSE;
    out[1]=rc==0?0:(rc<0&&rc>=-255)?-rc:EIO;
    sys_put_le16(seq,out+2);
    if(!rc&&v)for(unsigned i=0;i<4;i++)sys_put_le32((uint32_t)v[i],out+4+4*i);
}
static inline int corne_msg_reply(const uint8_t *p,uint16_t seq,int32_t *v){
    if(p[0]!=CORNE_MSG_RESPONSE||!seq||sys_get_le16(p+2)!=seq)return -EINVAL;
    if(p[1])return -(int)p[1];
    for(unsigned i=0;i<4;i++)v[i]=(int32_t)sys_get_le32(p+4+4*i);
    return 0;
}
static inline void corne_msg_payload_words(const uint8_t *packet,int32_t *v){
    for(unsigned i=0;i<4;i++)v[i]=(int32_t)sys_get_le32(packet+4+4*i);
}
static inline bool corne_msg_matches_write(const uint8_t *packet,const int32_t *v){
    /* Restore-default operations are independently verified on the right. */
    if(packet[1]==CORNE_CONTROL_FLASH_RESET||
       (packet[1]==CORNE_CONTROL_STYLE&&packet[2]==255))return true;
    uint8_t actual[16];
    for(unsigned i=0;i<4;i++)sys_put_le32((uint32_t)v[i],actual+4*i);
    return !memcmp(actual,packet+4,sizeof(actual));
}
