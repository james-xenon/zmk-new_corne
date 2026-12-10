/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/poweroff.h>
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
#include <hal/nrf_power.h>
#endif

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/sensor_event.h>

#include <zmk/pm.h>

#include <zmk/activity.h>

#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
#include <zmk/usb.h>
#endif

#if IS_ENABLED(CONFIG_ZMK_POINTING)
#include <zephyr/input/input.h>
#endif

bool is_usb_power_present(void) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    /* The peripheral has no USB stack; use its own physical VBUS. */
    return (NRF_POWER->USBREGSTATUS & 0x01U) != 0U;
#elif IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    return zmk_usb_is_powered();
#else
    return false;
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */
}

/* CORNE_ACTIVITY_SLEEP_V8: no new timer or periodic traffic. */
static atomic_t activity_state;
static atomic_t activity_last_uptime;
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
/* CORNE_ACTIVITY_SLEEP_V9: manual sleep is serialized with automatic sleep,
 * never from the Bluetooth GATT receive callback. */
static atomic_t right_activity_epoch;
static atomic_t right_manual_epoch;
static atomic_t right_manual_pending;
static atomic_t right_manual_in_progress;
static atomic_t right_sleep_transition;
/* CORNE_SLEEP_RETRY_V10: only the existing one-second activity work retries.
 * No additional timer, no forced poweroff after a failed PM operation. */
#define CORNE_MANUAL_MAX_ATTEMPTS 3U
static unsigned int right_manual_attempts;
static int64_t right_auto_retry_after_ms;
/* CORNE_SLEEP_BACKOFF_V11: time-bounded manual retries, exponential
 * backoff for a persistent automatic-suspend fault. The stock 1 s work
 * remains the sole periodic activity source. */
static int64_t right_manual_retry_after_ms;
static unsigned int right_auto_failures;
static atomic_val_t right_backoff_epoch;

bool corne_activity_sleep_transition(void);
bool corne_activity_sleep_transition(void) {
    return atomic_get(&right_sleep_transition) != 0;
}
#endif

#define MAX_IDLE_MS CONFIG_ZMK_IDLE_TIMEOUT

#if IS_ENABLED(CONFIG_ZMK_SLEEP)
#define MAX_SLEEP_MS CONFIG_ZMK_IDLE_SLEEP_TIMEOUT
#endif

enum zmk_activity_state zmk_activity_get_state(void) {
    return (enum zmk_activity_state)atomic_get(&activity_state);
}

int raise_event(void) {
    return raise_zmk_activity_state_changed(
        (struct zmk_activity_state_changed){.state = zmk_activity_get_state()});
}

int set_state(enum zmk_activity_state state) {
    if (atomic_set(&activity_state, (atomic_val_t)state) == (atomic_val_t)state) {
        return 0;
    }
    return raise_event();
}

static uint32_t inactive_ms(void) {
    /* Unsigned subtraction remains valid across the 32-bit uptime wrap. */
    return k_uptime_get_32() - (uint32_t)atomic_get(&activity_last_uptime);
}

static int note_activity(void) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    atomic_inc(&right_activity_epoch);
#endif
    atomic_set(&activity_last_uptime, (atomic_val_t)k_uptime_get_32());
    return set_state(ZMK_ACTIVITY_ACTIVE);
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
/* Called only by the existing explicit WS2812 activity heartbeat.
 * Battery warnings, RGB frames and BLE connection events never call this. */
bool corne_activity_remote_allowed(void);
bool corne_activity_remote_allowed(void) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    /* Delayed central messages must not undo an explicit sleep request. */
    return !atomic_get(&right_manual_pending) && !atomic_get(&right_manual_in_progress);
#else
    return true;
#endif
}
bool corne_activity_note_remote(void);
bool corne_activity_note_remote(void) {
    if (!corne_activity_remote_allowed()) {
        return false;
    }
    (void)note_activity();
    return true;
}
#endif

static int activity_event_listener(const zmk_event_t *eh) { return note_activity(); }

#if IS_ENABLED(CONFIG_ZMK_SLEEP)
static bool sleep_still_due(bool manual, atomic_val_t epoch) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    if (manual) {
        return atomic_get(&right_activity_epoch) == epoch && !is_usb_power_present() &&
               zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP;
    }
#else
    ARG_UNUSED(manual);
    ARG_UNUSED(epoch);
#endif
    return inactive_ms() > MAX_SLEEP_MS && !is_usb_power_present() &&
           zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP;
}

static void recover_aborted_sleep(bool manual, atomic_val_t epoch) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    /* Keep a manual request alive through a transient listener/PM failure.
     * The same physical-activity epoch must still be valid. */
    bool retry = manual && atomic_get(&right_activity_epoch) == epoch &&
                 !is_usb_power_present() &&
                 right_manual_attempts < CORNE_MANUAL_MAX_ATTEMPTS;
    atomic_set(&right_manual_in_progress, retry);
    if (retry) {
        right_manual_retry_after_ms = k_uptime_get() + 1000;
    } else if (!manual) {
        /* Do not hammer a failing peripheral indefinitely. Keep eventual
         * recovery possible if the transient condition disappears. */
        static const uint32_t delay_ms[] = {5000, 15000, 60000, 300000};
        unsigned int idx = right_auto_failures;
        if (idx >= sizeof(delay_ms) / sizeof(delay_ms[0])) {
            idx = sizeof(delay_ms) / sizeof(delay_ms[0]) - 1;
        }
        right_auto_retry_after_ms = k_uptime_get() + delay_ms[idx];
        if (right_auto_failures < sizeof(delay_ms) / sizeof(delay_ms[0])) {
            right_auto_failures++;
        }
    } else {
        /* A failed manual request must not immediately turn into an
         * automatic attempt in the same work invocation. */
        right_auto_retry_after_ms = k_uptime_get() + 5000;
    }
    atomic_set(&right_sleep_transition, 0);
#else
    ARG_UNUSED(manual);
    ARG_UNUSED(epoch);
#endif
    /* A real ACTIVE event may have arrived while PM was suspending devices.
     * Re-emit ACTIVE after PM resume so a deferred RGB wake can reconcile.
     * Otherwise remain IDLE and let the existing activity timer retry. */
    (void)set_state(ZMK_ACTIVITY_IDLE);
    if (inactive_ms() <= MAX_IDLE_MS) {
        (void)set_state(ZMK_ACTIVITY_ACTIVE);
    }
}
#endif

void activity_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    uint32_t inactive_time = inactive_ms();
#if IS_ENABLED(CONFIG_ZMK_SLEEP)
    bool manual = false;
    atomic_val_t epoch = 0;
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    atomic_val_t current_epoch = atomic_get(&right_activity_epoch);
    if (right_backoff_epoch != current_epoch) {
        right_backoff_epoch = current_epoch;
        right_auto_failures = 0;
        right_auto_retry_after_ms = 0;
    }
    if (atomic_get(&right_manual_pending)) {
        right_manual_attempts = 0;
        right_manual_retry_after_ms = 0;
        atomic_set(&right_manual_in_progress, 1);
        atomic_set(&right_manual_pending, 0);
    }
    if (atomic_get(&right_manual_in_progress)) {
        epoch = atomic_get(&right_manual_epoch);
        manual = atomic_get(&right_activity_epoch) == epoch &&
                 !is_usb_power_present();
        if (!manual) {
            atomic_set(&right_manual_in_progress, 0);
        }
    }
    if (manual && k_uptime_get() < right_manual_retry_after_ms) {
        return;
    }
    bool automatic_due = inactive_time > MAX_SLEEP_MS &&
                         k_uptime_get() >= right_auto_retry_after_ms;
#else
    bool automatic_due = inactive_time > MAX_SLEEP_MS;
#endif
    if ((manual || automatic_due) && !is_usb_power_present()) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
        atomic_set(&right_sleep_transition, 1);
        if (manual) {
            right_manual_attempts++;
        }
#endif
        /* Listeners synchronously stop the RGB and battery work before PM. */
        int rc = set_state(ZMK_ACTIVITY_SLEEP);
        if (rc < 0 || !sleep_still_due(manual, epoch)) {
            recover_aborted_sleep(manual, epoch);
            return;
        }

        rc = zmk_pm_suspend_devices();
        if (rc < 0 || !sleep_still_due(manual, epoch)) {
            if (rc < 0) {
                LOG_ERR("Failed to suspend all the devices");
            }
            zmk_pm_resume_devices();
            recover_aborted_sleep(manual, epoch);
            return;
        }

        sys_poweroff();
        return;
    } else {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
        atomic_set(&right_manual_in_progress, 0);
#endif
    }
#endif /* IS_ENABLED(CONFIG_ZMK_SLEEP) */
        if (inactive_time > MAX_IDLE_MS && inactive_ms() > MAX_IDLE_MS) {
            set_state(ZMK_ACTIVITY_IDLE);
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
            if (inactive_ms() <= MAX_IDLE_MS) {
                (void)set_state(ZMK_ACTIVITY_ACTIVE);
            }
#endif
        }
}

K_WORK_DEFINE(activity_work, activity_work_handler);

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT) && IS_ENABLED(CONFIG_ZMK_SLEEP)
void corne_activity_request_sleep(void);
void corne_activity_request_sleep(void) {
    if (is_usb_power_present() || corne_activity_sleep_transition() ||
        atomic_get(&right_manual_pending) || atomic_get(&right_manual_in_progress)) {
        return;
    }
    atomic_set(&right_manual_epoch, atomic_get(&right_activity_epoch));
    atomic_set(&right_manual_pending, 1);
    k_work_submit(&activity_work);
}
#endif

void activity_expiry_function(struct k_timer *_timer) { k_work_submit(&activity_work); }

K_TIMER_DEFINE(activity_timer, activity_expiry_function, NULL);

static int activity_init(void) {
    atomic_set(&activity_last_uptime, (atomic_val_t)k_uptime_get_32());

    k_timer_start(&activity_timer, K_SECONDS(1), K_SECONDS(1));
    return 0;
}

ZMK_LISTENER(activity, activity_event_listener);
ZMK_SUBSCRIPTION(activity, zmk_position_state_changed);
ZMK_SUBSCRIPTION(activity, zmk_sensor_event);

#if IS_ENABLED(CONFIG_ZMK_POINTING)

static void note_activity_work_cb(struct k_work *_work) { note_activity(); }

K_WORK_DEFINE(note_activity_work, note_activity_work_cb);

static void activity_input_listener(struct input_event *ev) { k_work_submit(&note_activity_work); }

INPUT_CALLBACK_DEFINE(NULL, activity_input_listener);

#endif

SYS_INIT(activity_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
