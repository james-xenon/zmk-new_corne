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
