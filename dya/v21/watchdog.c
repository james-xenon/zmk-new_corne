/* SPDX-License-Identifier: MIT
 * Software workqueue monitor, NOT a reset watchdog.
 * OFF at boot. Session leases expire without Studio, including after a crash.
 * Continuous mode is explicit and boot-local; both modes pause in idle/sleep.
 * No settings writes, no polling when disabled, no periodic BLE in this file.
 */
#include <zephyr/kernel.h>
#include <zmk/activity.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include "corne_v21.h"
#include "corne_v21_monitor_policy.h"

static struct k_spinlock monitor_lock;
static struct corne_monitor_policy policy;
static bool running, pending, reported;
static uint32_t incidents;
static int64_t since;
extern bool corne_activity_sleep_transition(void);

static void heartbeat(struct k_work *work) {
    (void)work;
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    pending=false; reported=false;
    k_spin_unlock(&monitor_lock,k);
}
K_WORK_DEFINE(corne_v21_heartbeat,heartbeat);

static void tick(struct k_timer *timer);
K_TIMER_DEFINE(corne_v21_monitor,tick,NULL);

/* The timer and state transitions are serialized by one short spinlock.
 * nRF52840 is single-core. k_timer_start/stop are ISR-safe. No blocking
 * I/O or flash operations inside this lock. */
static void update_locked(int64_t now) {
    bool want=corne_monitor_should_run(&policy,now,
        zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE,corne_activity_sleep_transition());
    if (want==running) return;
    running=want; pending=false; reported=false;
    if (want) k_timer_start(&corne_v21_monitor,K_SECONDS(2),K_SECONDS(2));
    else k_timer_stop(&corne_v21_monitor);
}

static void tick(struct k_timer *timer) {
    (void)timer;
    int64_t now=k_uptime_get();
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    update_locked(now);
    if (running) {
        if (!pending) {
            pending=true; since=now;
            if (k_work_submit(&corne_v21_heartbeat)<0) pending=false;
        } else if (!reported && now-since>=8000) {
            if (incidents<INT32_MAX) incidents++;
            reported=true;
        }
    }
    k_spin_unlock(&monitor_lock,k);
}

int corne_v21_watchdog_configure(unsigned mode) {
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    int64_t now=k_uptime_get();
    if (!corne_monitor_set(&policy,mode,now)) {
        k_spin_unlock(&monitor_lock,k); return -EINVAL;
    }
    update_locked(now);
    k_spin_unlock(&monitor_lock,k);
    return 0;
}
static int listener(const zmk_event_t *eh) {
    (void)eh;
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    update_locked(k_uptime_get());
    k_spin_unlock(&monitor_lock,k);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(corne_v21_watchdog,listener);
ZMK_SUBSCRIPTION(corne_v21_watchdog,zmk_activity_state_changed);

uint32_t corne_v21_watchdog_incidents(void) {
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    uint32_t v=incidents;
    k_spin_unlock(&monitor_lock,k); return v;
}
bool corne_v21_watchdog_enabled(void) {
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    bool v=running;
    k_spin_unlock(&monitor_lock,k); return v;
}
unsigned corne_v21_watchdog_mode(void) {
    k_spinlock_key_t k=k_spin_lock(&monitor_lock);
    update_locked(k_uptime_get());
    unsigned v=policy.mode;
    k_spin_unlock(&monitor_lock,k); return v;
}
