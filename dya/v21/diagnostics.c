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
