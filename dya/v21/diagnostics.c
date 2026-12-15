/* SPDX-License-Identifier: MIT
 * On-demand logical position counters (not raw electrical debounce traces).
 * No background timer or flash logging. Expired capture ignores events,
 * even if Studio crashed without sending the explicit stop command.
 */
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include "corne_v21.h"
#include "corne_v21_monitor_policy.h"
static struct k_spinlock diag_lock;
static atomic_t capture;
static int64_t capture_until;
static struct {
    uint32_t counts[2];
    uint32_t last_ms, min_gap, rapid, repeated;
    bool seen, last_pressed;
} rows[64];

static bool capture_live_locked(int64_t now) {
    if (atomic_get(&capture) && now>=capture_until) atomic_clear(&capture);
    return atomic_get(&capture)!=0;
}
void corne_v21_diag_event(uint32_t position,bool pressed) {
    if (position>=64 || !atomic_get(&capture)) return;
    k_spinlock_key_t k=k_spin_lock(&diag_lock);
    int64_t now=k_uptime_get();
    if (capture_live_locked(now)) {
        unsigned edge=pressed?0:1;
        if (rows[position].counts[edge]<INT32_MAX) rows[position].counts[edge]++;
        uint32_t ms=(uint32_t)now;
        if (rows[position].seen) {
            uint32_t gap=ms-rows[position].last_ms;
            if (gap<rows[position].min_gap) rows[position].min_gap=gap;
            if (gap<=5 && rows[position].rapid<INT32_MAX) rows[position].rapid++;
            if (rows[position].last_pressed==pressed && rows[position].repeated<INT32_MAX)
                rows[position].repeated++;
        } else {
            rows[position].min_gap=UINT32_MAX;
        }
        rows[position].seen=true;
        rows[position].last_pressed=pressed;
        rows[position].last_ms=ms;
    }
    k_spin_unlock(&diag_lock,k);
}
void corne_v21_diag_capture(bool enable,bool clear) {
    k_spinlock_key_t k=k_spin_lock(&diag_lock);
    int64_t now=k_uptime_get();
    bool was_live=capture_live_locked(now);
    if (clear) {
        for (unsigned i=0;i<64;i++) {
            rows[i].counts[0]=rows[i].counts[1]=rows[i].rapid=rows[i].repeated=0;
            rows[i].seen=false;
        }
    }
    /* A new session cannot compare the first edge with a previous session. */
    if (enable && !was_live) for (unsigned i=0;i<64;i++) rows[i].seen=false;
    capture_until=enable?now+CORNE_SESSION_LEASE_MS:0;
    atomic_set(&capture,enable);
    k_spin_unlock(&diag_lock,k);
}
int corne_v21_diag_get(unsigned position,int32_t *out) {
    if (position>=64) return -ERANGE;
    k_spinlock_key_t k=k_spin_lock(&diag_lock);
    out[0]=rows[position].counts[0]; out[1]=rows[position].counts[1];
    out[2]=capture_live_locked(k_uptime_get());
    out[3]=rows[position].seen && rows[position].min_gap<=INT32_MAX?
        (int32_t)rows[position].min_gap:-1;
    out[4]=rows[position].rapid; out[5]=rows[position].repeated;
    k_spin_unlock(&diag_lock,k); return 0;
}


/* V35 diagnostic stream: capture for at most 15 s without renewal. */
#include "corne_trace.h"
static struct corne_trace_ring trace_ring;
static struct k_spinlock trace_lock;
static atomic_t trace_enabled;
static int64_t trace_until;
static bool trace_live_locked(void){
 if(atomic_get(&trace_enabled)&&k_uptime_get()>=trace_until)atomic_clear(&trace_enabled);
 return atomic_get(&trace_enabled)!=0;
}
void corne_trace_note(unsigned kind,uint32_t pos,unsigned layer,bool pressed,uint32_t p1,uint32_t p2,int result,const char *name,int64_t timestamp){
 if(!atomic_get(&trace_enabled))return;
 struct corne_trace_row row={.v={(int32_t)timestamp,(int32_t)((kind&15u)|((unsigned)pressed<<4)|((pos&0xffffu)<<5)|((layer&63u)<<21)),(int32_t)p1,(int32_t)p2,result}};
 if(name)for(unsigned i=0;i<CORNE_TRACE_NAME-1u&&name[i];i++)row.name[i]=name[i];
 k_spinlock_key_t k=k_spin_lock(&trace_lock);
 if(trace_live_locked())corne_trace_push(&trace_ring,row);
 k_spin_unlock(&trace_lock,k);
}
void corne_trace_control(unsigned mode){
 k_spinlock_key_t k=k_spin_lock(&trace_lock);
 if(mode==2){trace_ring.head=trace_ring.count=trace_ring.dropped=0;}
 else {atomic_set(&trace_enabled,mode==1);trace_until=mode==1?k_uptime_get()+15000:0;}
 k_spin_unlock(&trace_lock,k);
}
unsigned corne_trace_read(int32_t *v,uint8_t *names,uint32_t *remaining,uint32_t *dropped){
 k_spinlock_key_t k=k_spin_lock(&trace_lock);
 (void)trace_live_locked();
 unsigned n=corne_trace_pop(&trace_ring,v,names);
 *remaining=trace_ring.count;*dropped=trace_ring.dropped;
 k_spin_unlock(&trace_lock,k);return n;
}
