/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_EVENT_ROUTES 64u
#define CORNE_EVENT_BYTES 6u
#define CORNE_EVENT_PAGE_ROWS 5u
enum corne_event_kind {
    CORNE_EVENT_NONE=0, CORNE_EVENT_KEY_DOWN=1, CORNE_EVENT_KEY_UP=2,
    CORNE_EVENT_MACRO=3, CORNE_EVENT_COMBO_DOWN=4, CORNE_EVENT_COMBO_UP=5,
    CORNE_EVENT_TAP_SINGLE=6, CORNE_EVENT_TAP_DOUBLE=7, CORNE_EVENT_TAP_TRIPLE=8
};
static inline uint32_t corne_event_id(const uint8_t *row){
    return (uint32_t)row[2]|((uint32_t)row[3]<<8)|((uint32_t)row[4]<<16)|((uint32_t)row[5]<<24);
}
static inline bool corne_event_valid(unsigned kind,uint32_t id,unsigned profile){
    if(!kind)return id==0&&profile==0;
    return kind<=8u&&id<=0x7ffffffeu&&((kind!=1u&&kind!=2u)||id<46u)&&profile<=70u&&profile!=6u;
}
static inline void corne_event_pack(uint8_t *row,unsigned kind,uint32_t id,unsigned profile){
    row[0]=(uint8_t)kind;row[1]=(uint8_t)profile;
    for(unsigned i=0;i<4;i++)row[i+2]=(uint8_t)(id>>(8u*i));
}
static inline int corne_event_find(const uint8_t *table,unsigned kind,uint32_t id){
    if(!kind)return -1;
    for(unsigned i=0;i<CORNE_EVENT_ROUTES;i++){
        const uint8_t *row=table+i*CORNE_EVENT_BYTES;
        if(row[0]==kind&&corne_event_id(row)==id)return (int)i;
    }
    return -1;
}
static inline bool corne_event_table_valid(const uint8_t *table){
    for(unsigned i=0;i<CORNE_EVENT_ROUTES;i++){
        const uint8_t *row=table+i*CORNE_EVENT_BYTES;
        if(!corne_event_valid(row[0],corne_event_id(row),row[1]))return false;
        if(row[0]&&corne_event_find(table,row[0],corne_event_id(row))!=(int)i)return false;
    }
    return true;
}
