/* SPDX-License-Identifier: MIT. V21.5: bounded, versioned service settings. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_SERVICE_SCHEMA 1u
#define CORNE_QUEUE_MIN 8u
#define CORNE_QUEUE_MAX 64u
#define CORNE_LATENCY_MAX 30u
#define CORNE_LATENCY_LEASE_MS 30000u
#define CORNE_RECOVERY_HOLD_MS 5000u
#define CORNE_RECOVERY_LOCAL_MASK (UINT64_C(7)<<42)
#define CORNE_RECOVERY_REMOTE_MASK (UINT64_C(7)<<45)
#define CORNE_RECOVERY_MASK (CORNE_RECOVERY_LOCAL_MASK|CORNE_RECOVERY_REMOTE_MASK)
#define CORNE_PHYSICAL_MASK ((UINT64_C(1)<<48)-1)
struct corne_service_value {uint32_t schema; int32_t value;};
static inline bool corne_queue_valid(int32_t n){return n>=(int32_t)CORNE_QUEUE_MIN&&n<=(int32_t)CORNE_QUEUE_MAX;}
/* Interval is in 1.25 ms, supervision timeout in 10 ms. Strict Bluetooth inequality. */
static inline bool corne_latency_valid(int32_t n,unsigned interval,unsigned timeout){
    return n>=0&&n<=(int32_t)CORNE_LATENCY_MAX&&interval>=6&&interval<=3200&&timeout>=10&&timeout<=3200&&4u*timeout>(unsigned)(n+1)*interval;
}
struct corne_chord {uint64_t down; int64_t since; bool armed;};
/* Called only on physical position changes and their timestamps. No
 * event is captured, swallowed, replayed, or delayed. Require exactly the
 * six thumbs; after 5 s latch until all six are released. */
static inline bool corne_chord_update(struct corne_chord *c,uint64_t down,bool linked,int64_t now){
    down&=CORNE_PHYSICAL_MASK;
    bool held=c->down==CORNE_RECOVERY_MASK;
    if(!linked){c->down=down;c->armed=false;c->since=-1;return false;}
    if(held&&c->since>=0&&now-c->since>=CORNE_RECOVERY_HOLD_MS)c->armed=true;
    if(c->armed){
        if(down&~CORNE_RECOVERY_MASK)c->armed=false;
        else if(!down){c->armed=false;c->down=0;c->since=-1;return true;}
    }
    if(!c->armed){
        if(down==CORNE_RECOVERY_MASK){if(!held||c->since<0)c->since=now; if(now-c->since>=CORNE_RECOVERY_HOLD_MS)c->armed=true;}
        else c->since=-1;
    }
    c->down=down;return false;
}
