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
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    return zmk_usb_is_powered();
#else
    return false;
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */
}

/* CORNE_ACTIVITY_SLEEP_V8: no new timer or periodic traffic. */
static atomic_t activity_state;
static atomic_t activity_last_uptime;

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
    atomic_set(&activity_last_uptime, (atomic_val_t)k_uptime_get_32());
    return set_state(ZMK_ACTIVITY_ACTIVE);
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
/* Called only by the existing explicit WS2812 activity heartbeat.
 * Battery warnings, RGB frames and BLE connection events never call this. */
void corne_activity_note_remote(void);
void corne_activity_note_remote(void) { (void)note_activity(); }
#endif

static int activity_event_listener(const zmk_event_t *eh) { return note_activity(); }

#if IS_ENABLED(CONFIG_ZMK_SLEEP)
static bool sleep_still_due(void) {
    return inactive_ms() > MAX_SLEEP_MS && !is_usb_power_present() &&
           zmk_activity_get_state() == ZMK_ACTIVITY_SLEEP;
}

static void recover_aborted_sleep(void) {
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
    if (inactive_time > MAX_SLEEP_MS && !is_usb_power_present()) {
        /* Listeners synchronously stop the RGB and battery work before PM. */
        int rc = set_state(ZMK_ACTIVITY_SLEEP);
        if (rc < 0 || !sleep_still_due()) {
            recover_aborted_sleep();
            return;
        }

        rc = zmk_pm_suspend_devices();
        if (rc < 0 || !sleep_still_due()) {
            if (rc < 0) {
                LOG_ERR("Failed to suspend all the devices");
            }
            zmk_pm_resume_devices();
            recover_aborted_sleep();
            return;
        }

        sys_poweroff();
    } else
#endif /* IS_ENABLED(CONFIG_ZMK_SLEEP) */
        if (inactive_time > MAX_IDLE_MS && inactive_ms() > MAX_IDLE_MS) {
            set_state(ZMK_ACTIVITY_IDLE);
        }
}

K_WORK_DEFINE(activity_work, activity_work_handler);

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
