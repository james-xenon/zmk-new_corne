/*
 * Copyright (c) 2020 The ZMK Contributors
 * SPDX-License-Identifier: MIT
 * CORNE_ACTIVITY_SLEEP_V8: preserve activity-based sleep and heartbeat.
 * CORNE_UNIFIED_SLEEP_V13: one path for both shields and both sleep triggers.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/settings/settings.h>
#include <zmk/corne_v18_limits.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/poweroff.h>
#include <hal/nrf_power.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/sensor_event.h>
#include <zmk/pm.h>
#include <zmk/activity.h>
#if IS_ENABLED(CONFIG_ZMK_POINTING)
#include <zephyr/input/input.h>
#endif

#if !IS_ENABLED(CONFIG_SOC_NRF52840) || !IS_ENABLED(CONFIG_ZMK_SLEEP)
#error "Corne unified sleep requires nRF52840 and CONFIG_ZMK_SLEEP"
#endif

/* Same physical VBUS test as battery_reporting.c on both halves.
 * The peripheral does not have a USB stack. */
bool is_usb_power_present(void) {
    return (NRF_POWER->USBREGSTATUS & 0x01U) != 0U;
}

static atomic_t activity_state;
static atomic_t activity_last_uptime;
static atomic_t activity_epoch;
static atomic_t manual_pending;
static atomic_t manual_sequence;
static atomic_t sleep_transition;
static const struct device *const kscan = DEVICE_DT_GET(DT_CHOSEN(zmk_kscan));
int corne_kscan_sleep_idle(const struct device *dev);
int corne_kscan_prepare_system_off(const struct device *dev);
int corne_rgb_flush_settings(void);
int corne_widget_flush_settings(void);

#include "corne_v18_activity.inc"
#define MANUAL_MAX_ATTEMPTS 3U
#define AUTO_SETTINGS_MAX_ATTEMPTS 3U
#define RETRY_BUSY_MS 1000
#define RETRY_FAULT_MS 15000

/* Only the system workqueue writes these retry variables. No extra timer. */
static int64_t retry_after;
static atomic_val_t retry_epoch;
static atomic_val_t retry_sequence;
static unsigned int manual_attempts;
static unsigned int settings_failures;

/* Read-only reset evidence, captured before app initialization. Bootloader
 * may have cleared RESETREAS; bits can also be cumulative. Never write a
 * retention register, retain RAM through OFF, flash, or send BLE diagnostics.
 * These symbols can be read by a debugger; not published through BAS. */
enum corne_sleep_stage {
    CORNE_SLEEP_NONE = 0, CORNE_SLEEP_MATRIX = 1, CORNE_SLEEP_EVENT = 2,
    CORNE_SLEEP_WAKE = 3, CORNE_SLEEP_PM = 4, CORNE_SLEEP_FINAL = 5,
    CORNE_SLEEP_OFF = 6, CORNE_SLEEP_CANCELLED = 7, CORNE_SLEEP_SETTINGS = 8,
};
volatile uint32_t corne_boot_resetreas;
volatile struct corne_sleep_evidence {
    uint32_t attempts;
    uint32_t stage;
    int error;
    uint32_t manual;
    uint32_t rail_out;
    uint32_t rail_dir;
    uint32_t spim3_enable;
    int settings_error;
} corne_sleep_evidence;

static int corne_capture_reset_reason(void) {
    corne_boot_resetreas = NRF_POWER->RESETREAS;
    return 0;
}
SYS_INIT(corne_capture_reset_reason, PRE_KERNEL_1, 0);

bool corne_activity_sleep_transition(void);
bool corne_activity_sleep_transition(void) {
    return atomic_get(&sleep_transition) != 0;
}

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
    return k_uptime_get_32() - (uint32_t)atomic_get(&activity_last_uptime);
}

/* Update time and cancel manual sleep together. IRQ locking is short and
 * never surrounds event dispatch or a blocking device operation. */
static void record_activity(void) {
    atomic_inc(&activity_epoch);
    atomic_set(&activity_last_uptime, (atomic_val_t)k_uptime_get_32());
    atomic_set(&manual_pending, 0);
}
static int note_activity(void) {
    unsigned int key = irq_lock();
    record_activity();
    irq_unlock(key);
    return set_state(ZMK_ACTIVITY_ACTIVE);
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
/* Only actual activity messages reset the timer. Ignore stale messages
 * during manual sleep, without suppressing local key activity. */
bool corne_activity_remote_allowed(void);
bool corne_activity_remote_allowed(void) {
    return !atomic_get(&manual_pending);
}
bool corne_activity_note_remote(void);
bool corne_activity_note_remote(void) {
    unsigned int key = irq_lock();
    if (atomic_get(&manual_pending)) {
        irq_unlock(key);
        return false;
    }
    record_activity();
    irq_unlock(key);
    (void)set_state(ZMK_ACTIVITY_ACTIVE);
    return true;
}
#endif
static int activity_event_listener(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    return note_activity();
}

/* A snapshot of the request and activity epoch prevents either a new key
 * or a newer manual request from being overwritten by an old attempt. */
static bool sleep_still_due(bool manual, atomic_val_t epoch, atomic_val_t sequence) {
    if (is_usb_power_present() || atomic_get(&corne_limits_writing) || atomic_get(&activity_epoch) != epoch ||
        zmk_activity_get_state() != ZMK_ACTIVITY_SLEEP) {
        return false;
    }
    if (manual) {
        return atomic_get(&manual_pending) && atomic_get(&manual_sequence) == sequence;
    }
    return !atomic_get(&manual_pending) && corne_v18_sleep_due(corne_v18_get_limits(),inactive_ms());
}

static void recover_aborted_sleep(void) {
    atomic_set(&sleep_transition, 0);
    /* Re-emit ACTIVE after PM resume even if an event arrived during sleep.
     * It can restart ADC/RGB which were deliberately blocked in transition. */
    (void)set_state(ZMK_ACTIVITY_IDLE);
    if (!corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
        (void)set_state(ZMK_ACTIVITY_ACTIVE);
    }
}

static void defer_sleep(bool manual, atomic_val_t epoch, atomic_val_t sequence,
                        enum corne_sleep_stage stage, int error) {
    corne_sleep_evidence.stage = stage;
    corne_sleep_evidence.error = error;
    unsigned int key = irq_lock();
    if (manual && atomic_get(&manual_sequence) == sequence &&
        atomic_get(&activity_epoch) == epoch && atomic_get(&manual_pending) &&
        (manual_attempts >= MANUAL_MAX_ATTEMPTS || is_usb_power_present())) {
        atomic_set(&manual_pending, 0);
    }
    irq_unlock(key);
    /* Fixed common retry policy, no role-specific exponential backoff.
     * A fresh activity epoch or manual request resets the deadline. */
    bool matrix_busy = error == -EBUSY &&
                       (stage == CORNE_SLEEP_MATRIX || stage == CORNE_SLEEP_FINAL);
    retry_after = k_uptime_get() + ((manual || matrix_busy) ? RETRY_BUSY_MS : RETRY_FAULT_MS);
}

void activity_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    unsigned int key = irq_lock();
    atomic_val_t epoch = atomic_get(&activity_epoch);
    atomic_val_t sequence = atomic_get(&manual_sequence);
    bool usb = is_usb_power_present();
    if (usb) {
        atomic_set(&manual_pending, 0);
    }
    bool manual = atomic_get(&manual_pending) != 0;
    uint32_t inactivity = inactive_ms();
    struct corne_v18_limits limits=corne_limits;
    bool limits_writing=atomic_get(&corne_limits_writing)!=0;
    irq_unlock(key);
    if (limits_writing) return;

    if (retry_epoch != epoch || retry_sequence != sequence) {
        retry_epoch = epoch;
        retry_sequence = sequence;
        retry_after = 0;
        manual_attempts = 0;
        settings_failures = 0;
    }

    if (!usb && (manual || corne_v18_sleep_due(limits,inactivity)) && k_uptime_get() >= retry_after) {
        if (manual) {
            ++manual_attempts;
        }
        ++corne_sleep_evidence.attempts;
        corne_sleep_evidence.manual = manual;
        corne_sleep_evidence.error = 0;
        corne_sleep_evidence.settings_error = 0;
        corne_sleep_evidence.stage = CORNE_SLEEP_MATRIX;
        int rc = corne_kscan_sleep_idle(kscan);
        if (rc != 0) {
            defer_sleep(manual, epoch, sequence, CORNE_SLEEP_MATRIX, rc);
            return;
        }

        atomic_set(&sleep_transition, 1);
        enum corne_sleep_stage stage = CORNE_SLEEP_EVENT;
        corne_sleep_evidence.stage = stage;
        bool pm_attempted = false;
        rc = set_state(ZMK_ACTIVITY_SLEEP);
        if (rc < 0) {
            goto abort;
        }
        if (!sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
            goto abort;
        }

        /* CORNE_SLEEP_SETTINGS_V15: flush changed RGB preferences before
         * suspending flash. The transition blocks new preference mutations
         * until recovery. Persistent storage faults have a bounded policy. */
        stage = CORNE_SLEEP_SETTINGS;
        corne_sleep_evidence.stage = stage;
        rc = corne_rgb_flush_settings();
        int widget_rc = corne_widget_flush_settings();
        if (rc == 0) {
            rc = widget_rc;
        }
        if (rc != 0) {
            corne_sleep_evidence.settings_error = rc;
            ++settings_failures;
            /* A persistent flash fault must not keep an unattended keyboard
             * awake forever. Manual OFF refuses to discard unsaved changes;
             * automatic OFF permits the last persisted state after 3 tries. */
            if (manual || settings_failures < AUTO_SETTINGS_MAX_ATTEMPTS) {
                goto abort;
            }
            LOG_WRN("RGB settings not saved before automatic OFF: %d", rc);
        } else {
            settings_failures = 0;
        }
        if (!sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
            goto abort;
        }

        stage = CORNE_SLEEP_WAKE;
        corne_sleep_evidence.stage = stage;
        if (!device_is_ready(kscan) || (!pm_device_wakeup_is_enabled(kscan) &&
                                       !pm_device_wakeup_enable(kscan, true))) {
            rc = -EIO;
            goto abort;
        }
        stage = CORNE_SLEEP_PM;
        corne_sleep_evidence.stage = stage;
#if defined(CONFIG_CORNE_DIRECT_DISPLAY) && defined(CONFIG_ZMK_DISPLAY)
        /* V39.2: finish any synchronous display transfer before system PM.
         * sleep_transition prevents queued display work from reopening SPI0. */
        extern int corne_direct_display_prepare_sleep(void);
        rc = corne_direct_display_prepare_sleep();
        if (rc != 0) {
            goto abort;
        }
        if (!sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
            goto abort;
        }
#endif
        pm_attempted = true;
        rc = zmk_pm_suspend_devices();
        if (rc < 0) {
            goto abort;
        }

        /* Same final hardware wake guard on both shields. The matrix and
         * activity handlers share the system queue. Lock only for the final
         * GPIO re-arm and OFF boundary, not for suspend or event handlers. */
        key = irq_lock();
        stage = CORNE_SLEEP_FINAL;
        corne_sleep_evidence.stage = stage;
        rc = corne_kscan_prepare_system_off(kscan);
        if (rc == 0 && !sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
        }
        /* Read actual output latch and peripheral ENABLE, not software
         * RGB preference. Diagnostic only: no new hardware-error gate. */
        corne_sleep_evidence.rail_out = (NRF_P0->OUT >> 13) & 1U;
        corne_sleep_evidence.rail_dir = (NRF_P0->DIR >> 13) & 1U;
        corne_sleep_evidence.spim3_enable = NRF_SPIM3->ENABLE;
        if (rc == 0) {
            corne_sleep_evidence.stage = CORNE_SLEEP_OFF;
            corne_sleep_evidence.error = 0;
            sys_poweroff();
            /* sys_poweroff should not return. Recover if a platform stub does. */
            rc = -EIO;
        }
        irq_unlock(key);
    abort:
        if (pm_attempted) {
            zmk_pm_resume_devices();
        }
        recover_aborted_sleep();
        defer_sleep(manual, epoch, sequence, stage, rc);
        return;
    }
    if (corne_v18_idle_due(limits,inactivity) &&
        corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
        (void)set_state(ZMK_ACTIVITY_IDLE);
        if (!corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
            (void)set_state(ZMK_ACTIVITY_ACTIVE);
        }
    } else if (zmk_activity_get_state()==ZMK_ACTIVITY_IDLE &&
               !corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
        (void)set_state(ZMK_ACTIVITY_ACTIVE);
    }
}
K_WORK_DEFINE(activity_work, activity_work_handler);

/* Both behavior entry points enqueue the same worker; never power off
 * from a GATT callback, key event, or the central split delivery worker. */
void corne_activity_request_sleep(void);
void corne_activity_request_sleep(void) {
    unsigned int key = irq_lock();
    if (is_usb_power_present() || atomic_get(&sleep_transition) || atomic_get(&manual_pending)) {
        irq_unlock(key);
        return;
    }
    atomic_inc(&manual_sequence);
    atomic_set(&manual_pending, 1);
    irq_unlock(key);
    (void)k_work_submit(&activity_work);
}
void activity_expiry_function(struct k_timer *_timer) {
    ARG_UNUSED(_timer);
    (void)k_work_submit(&activity_work);
}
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
static void note_activity_work_cb(struct k_work *_work) {
    ARG_UNUSED(_work);
    (void)note_activity();
}
K_WORK_DEFINE(note_activity_work, note_activity_work_cb);
static void activity_input_listener(struct input_event *ev) {
    ARG_UNUSED(ev);
    (void)k_work_submit(&note_activity_work);
}
INPUT_CALLBACK_DEFINE(NULL, activity_input_listener);
#endif
SYS_INIT(activity_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
