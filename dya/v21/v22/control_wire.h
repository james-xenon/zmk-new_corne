/* SPDX-License-Identifier: MIT. Single acknowledged ATT write, <= default
 * MTU payload. Canonical encoding, no packed-struct ABI or truncation. */
#pragma once
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include "corne_v21.h"
#include "corne_v22.h"
#include "corne_columns.h"
struct corne_control_record {
    unsigned kind,profile;
    uint32_t reset_id;
    int32_t v[7];
};
static inline int corne_control_encode(uint8_t *p,unsigned kind,unsigned profile,
                                       const int32_t *v,uint32_t reset_id){
    if(kind<CORNE_CONTROL_RESET||kind>CORNE_CONTROL_COLUMNS)return -EINVAL;
    if((kind==CORNE_CONTROL_FLASH||kind==CORNE_CONTROL_FLASH_RESET)&&profile>=CORNE_FLASH_PROFILES)return -EINVAL;
    if(kind!=CORNE_CONTROL_FLASH&&kind!=CORNE_CONTROL_FLASH_RESET&&kind!=CORNE_CONTROL_STYLE&&kind!=CORNE_CONTROL_COLUMNS&&profile)return -EINVAL;
    memset(p,0,CORNE_CONTROL_SIZE);p[0]=0xc4;p[1]=kind;p[2]=profile;
    switch(kind){
    case CORNE_CONTROL_RESET:
        if(profile||!(reset_id&CORNE_FACTORY_ID_MASK)||
           ((reset_id&~CORNE_FACTORY_ID_MASK)!=0&&(reset_id&~CORNE_FACTORY_ID_MASK)!=CORNE_FACTORY_GO))return -EINVAL;
        sys_put_le32(reset_id,p+4);break;
    case CORNE_CONTROL_FLASH:
        if(!v||!corne_flash_valid(profile,v))return -ERANGE;
        if(profile==6){
            p[4]=v[0];p[5]=v[1];p[6]=v[2];sys_put_le32(v[3],p+8);
        }else{
            sys_put_le32(v[0],p+4);
            for(unsigned i=1;i<=4;i++)sys_put_le16(v[i],p+6+2*i);
            p[16]=v[5];p[17]=v[6];
        }
        break;
    case CORNE_CONTROL_FLASH_RESET:
        break;
    case CORNE_CONTROL_STYLE:
        if(!v||((profile!=255)&&(profile>=13||v[0]<0||
            (profile<8?v[0]>0xffffff:profile<12?v[0]>2000:v[0]<1||v[0]>4)))||
            (profile==255&&v[0]!=0))return -ERANGE;
        sys_put_le32(v[0],p+4);break;
    case CORNE_CONTROL_POLICY:
        if(!v||v[0]<0||v[0]>1||v[1]<1||v[1]>60||v[2]<0||v[2]>1)return -ERANGE;
        p[4]=v[0];p[5]=v[1];p[6]=v[2];break;
    case CORNE_CONTROL_COLUMNS:
        if(!v||!corne_columns_valid(profile,v))return -ERANGE;
        for(unsigned i=0;i<3;i++)sys_put_le32((uint32_t)v[i],p+4+i*4);
        break;
    case CORNE_CONTROL_RGB:
        if(profile||!v||!corne_rgb_valid(v))return -ERANGE;
        p[4]=v[0];p[5]=v[1];sys_put_le16(v[2],p+6);
        for(unsigned i=3;i<=6;i++)p[5+i]=v[i];
        break;
    }
    return 0;
}
static inline int corne_control_decode(const uint8_t *p,struct corne_control_record *r){
    if(p[0]!=0xc4)return -EINVAL;
    memset(r,0,sizeof(*r));r->kind=p[1];r->profile=p[2];
    switch(r->kind){
    case CORNE_CONTROL_RESET:r->reset_id=sys_get_le32(p+4);break;
    case CORNE_CONTROL_FLASH:
        if(r->profile==6){r->v[0]=p[4];r->v[1]=p[5];r->v[2]=p[6];r->v[3]=sys_get_le32(p+8);}
        else{
            r->v[0]=sys_get_le32(p+4);
            for(unsigned i=1;i<=4;i++)r->v[i]=sys_get_le16(p+6+2*i);
            r->v[5]=p[16];r->v[6]=p[17];
        }
        break;
    case CORNE_CONTROL_FLASH_RESET:break;
    case CORNE_CONTROL_STYLE:r->v[0]=(int32_t)sys_get_le32(p+4);break;
    case CORNE_CONTROL_POLICY:r->v[0]=p[4];r->v[1]=p[5];r->v[2]=p[6];break;
    case CORNE_CONTROL_COLUMNS:
        for(unsigned i=0;i<3;i++)r->v[i]=(int32_t)sys_get_le32(p+4+i*4);
        break;
    case CORNE_CONTROL_RGB:
        r->v[0]=p[4];r->v[1]=p[5];r->v[2]=sys_get_le16(p+6);
        for(unsigned i=3;i<=6;i++)r->v[i]=p[5+i];
        break;
    default:return -EINVAL;
    }
    uint8_t canonical[CORNE_CONTROL_SIZE];
    int rc=corne_control_encode(canonical,r->kind,r->profile,r->v,r->reset_id);
    return rc?rc:memcmp(canonical,p,sizeof(canonical))?-EINVAL:0;
}
