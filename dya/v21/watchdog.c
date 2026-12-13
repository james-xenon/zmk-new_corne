/* SPDX-License-Identifier: MIT
 * Software watchdog: reports a stalled system work queue, never arms NRF WDT.
 * Active-only; no flash logging, no periodic work during idle/deep sleep.
 * No automatic reboot: preserving access to a working keyboard comes first.
 */
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/sys/atomic.h>
#include <zmk/activity.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include "corne_v21.h"
static atomic_t enabled, pending, reported, incidents, since;
extern bool corne_activity_sleep_transition(void);
static void heartbeat(struct k_work *work) {
    (void)work;
    atomic_set(&reported,0); atomic_set(&pending,0);
}
K_WORK_DEFINE(corne_v21_heartbeat,heartbeat);
static void tick(struct k_timer *timer) {
    (void)timer;
    if (!atomic_get(&enabled) || corne_activity_sleep_transition()) return;
    uint32_t now=k_uptime_get_32();
    if (atomic_cas(&pending,0,1)) {
        atomic_set(&since,(atomic_val_t)now);
        if (k_work_submit(&corne_v21_heartbeat)<0) atomic_set(&pending,0);
    } else if (now-(uint32_t)atomic_get(&since)>=8000u && atomic_cas(&reported,0,1)) {
        atomic_inc(&incidents);
    }
}
K_TIMER_DEFINE(corne_v21_monitor,tick,NULL);
static void update(void) {
    if (zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE && !corne_activity_sleep_transition()) {
        if (atomic_cas(&enabled,0,1)) {
            atomic_set(&pending,0); atomic_set(&reported,0);
            k_timer_start(&corne_v21_monitor,K_SECONDS(2),K_SECONDS(2));
        }
    } else if (atomic_cas(&enabled,1,0)) {
        k_timer_stop(&corne_v21_monitor);
    }
}
static int listener(const zmk_event_t *eh) { (void)eh; update(); return ZMK_EV_EVENT_BUBBLE; }
ZMK_LISTENER(corne_v21_watchdog,listener);
ZMK_SUBSCRIPTION(corne_v21_watchdog,zmk_activity_state_changed);
static int start(void) { update(); return 0; }
SYS_INIT(start,APPLICATION,99);
uint32_t corne_v21_watchdog_incidents(void) { return (uint32_t)atomic_get(&incidents); }
bool corne_v21_watchdog_enabled(void) { return atomic_get(&enabled)!=0; }
