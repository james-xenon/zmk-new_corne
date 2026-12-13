/* SPDX-License-Identifier: MIT
 * On-demand logical position counters (not electrical debounce statistics).
 * Central receives local and remote key positions through the normal keymap.
 * No timer, logging or flash writes. Capture disabled until explicitly started.
 */
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include "corne_v21.h"
static struct k_spinlock diag_lock;
static atomic_t capture;
static uint32_t counts[64][2];
void corne_v21_diag_event(uint32_t position,bool pressed) {
    if (position>=64 || !atomic_get(&capture)) return;
    k_spinlock_key_t k=k_spin_lock(&diag_lock);
    if (atomic_get(&capture) && counts[position][pressed?0:1]<INT32_MAX)
        counts[position][pressed?0:1]++;
    k_spin_unlock(&diag_lock,k);
}
void corne_v21_diag_capture(bool enable,bool clear) {
    k_spinlock_key_t k=k_spin_lock(&diag_lock);
    if (clear) for (unsigned i=0;i<64;i++) counts[i][0]=counts[i][1]=0;
    atomic_set(&capture,enable);
    k_spin_unlock(&diag_lock,k);
}
int corne_v21_diag_get(unsigned position,int32_t *out) {
    if (position>=64) return -ERANGE;
    k_spinlock_key_t k=k_spin_lock(&diag_lock);
    out[0]=counts[position][0]; out[1]=counts[position][1]; out[2]=atomic_get(&capture);
    k_spin_unlock(&diag_lock,k); return 0;
}
