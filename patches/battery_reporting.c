/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/bluetooth/services/bas.h>
#include <zephyr/sys/atomic.h>
#include <hal/nrf_power.h>
#include "corne_battery_percent/battery_percent.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/event_manager.h>
#include <zmk/battery.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/activity.h>
#include <zmk/workqueue.h>

/* CORNE_BATTERY_PERCENT_V7: -1 means no successful local sample yet.
 * One atomic snapshot is shared by ZMK/BAS and the indicator widget. */
static atomic_t last_state_of_charge = ATOMIC_INIT(-1);

int corne_battery_read_percent(void);
int corne_battery_read_percent(void) { return (int)atomic_get(&last_state_of_charge); }

uint8_t zmk_battery_state_of_charge(void) {
    int pct = corne_battery_read_percent();
    return pct < 0 ? 0 : (uint8_t)pct;
}

/* Corne policy, independently implemented. The existing battery-percent
 * library supplies the LiPo curve, exponential filter and stabilizer.
 * Inspired by the voltage-only features documented by esphome-li-battery;
 * no ESPHome source or platform-specific persistence is imported.
 * All state is local RAM. This runs only on existing successful samples.
 */
#define CORNE_BP_FILTER_SHIFT 2U
#define CORNE_BP_HYSTERESIS 2U
#define CORNE_BP_RATE_MS 0U
#define CORNE_BP_EMPTY_MV 3450U
#define CORNE_BP_FAST_CHANGE_MV 100U
#define CORNE_BP_FULL_START_MV 4177U
#define CORNE_BP_FULL_MIN_MV 4140U
#define CORNE_BP_FULL_HOLD_MS INT64_C(1200000)

#ifdef CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL
#define CORNE_BP_CRITICAL CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL
#else
#define CORNE_BP_CRITICAL 15U
#endif

static battery_percent_filter_t corne_voltage_filter;
static battery_percent_stabilizer_t corne_display_stabilizer;
static struct {
    bool valid;
    bool usb;
    uint16_t confirmed_mv;
    uint16_t last_mv;
    uint16_t filtered_mv;
    int64_t full_until_ms;
} corne_battery_session;

static uint16_t corne_middle_voltage(uint16_t a, uint16_t b, uint16_t c) {
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (b > c) { uint16_t t = b; b = c; c = t; }
    return a > b ? a : b;
}

static uint8_t corne_curve_percent(uint16_t mv) {
    return mv <= CORNE_BP_EMPTY_MV ? 0 :
        battery_percent_from_millivolts(&battery_percent_curve_lipo, mv);
}

static uint8_t corne_estimate(uint16_t mv, bool usb, int64_t now_ms) {
    bool new_session = !corne_battery_session.valid || usb != corne_battery_session.usb;
    if (new_session) {
        battery_percent_filter_init(&corne_voltage_filter, CORNE_BP_FILTER_SHIFT);
        battery_percent_stabilizer_init(&corne_display_stabilizer,
                                       CORNE_BP_HYSTERESIS, CORNE_BP_RATE_MS);
        corne_battery_session.confirmed_mv = mv;
        corne_battery_session.last_mv = mv;
        corne_battery_session.filtered_mv = mv;
        /* Start the bounded top-of-charge hold only on an actual high
         * battery-powered reading, never solely on USB VBUS. */
        corne_battery_session.full_until_ms = !usb && mv >= CORNE_BP_FULL_START_MV ?
            now_ms + CORNE_BP_FULL_HOLD_MS : 0;
        corne_battery_session.valid = true;
        corne_battery_session.usb = usb;
    }
    /* Retain history through ordinary IDLE, even if samples are far apart.
     * A hidden recharge or recovered voltage can still be accepted after
     * confirmation. System OFF resets this volatile history at reboot. */
    /* Median of the accepted voltage and two consecutive raw readings.
     * Unlike a rolling three-sample median, alternating high/low readings
     * cannot repeatedly force a large step in opposite directions. */
    uint16_t middle = corne_middle_voltage(corne_battery_session.confirmed_mv,
                                           corne_battery_session.last_mv, mv);
    corne_battery_session.confirmed_mv = middle;
    corne_battery_session.last_mv = mv;
    uint8_t confirmed = corne_curve_percent(middle);
    uint8_t current = corne_curve_percent(mv);
    uint16_t previous_mv = corne_battery_session.filtered_mv;
    unsigned change = middle >= previous_mv ? middle - previous_mv : previous_mv - middle;

    /* An isolated excursion from the accepted value never reaches the EMA. For a confirmed large voltage
     * change, or entry into the critical range, bypass slow settling so
     * a genuine discharge or recovery is not hidden for many minutes. */
    if (change >= CORNE_BP_FAST_CHANGE_MV ||
        (confirmed <= CORNE_BP_CRITICAL && corne_curve_percent(previous_mv) > CORNE_BP_CRITICAL)) {
        battery_percent_filter_init(&corne_voltage_filter, CORNE_BP_FILTER_SHIFT);
    }
    uint16_t smoothed = battery_percent_filter_update(&corne_voltage_filter, middle);
    corne_battery_session.filtered_mv = smoothed;
    uint8_t percent = corne_curve_percent(smoothed);

    /* Keep the legacy immediate low-voltage warning even for a single
     * severe sample. The median protects the estimator itself from that
     * sample; a confirmed low voltage is reflected in its state. */
    if (mv <= CORNE_BP_EMPTY_MV) {
        corne_battery_session.full_until_ms = 0;
        if (confirmed == 0) {
            battery_percent_stabilizer_init(&corne_display_stabilizer,
                                           CORNE_BP_HYSTERESIS, CORNE_BP_RATE_MS);
            (void)battery_percent_stabilizer_update(&corne_display_stabilizer, 0,
                                                    false, (uint32_t)now_ms);
        }
        return 0;
    }

    if (usb) {
        /* VBUS is not a charger-status signal. Preserve V6's reporting
         * policy on USB; a source transition resets the filter. */
        return percent;
    }

    if (corne_battery_session.full_until_ms != 0) {
        if (now_ms < corne_battery_session.full_until_ms &&
            middle >= CORNE_BP_FULL_MIN_MV && current > CORNE_BP_CRITICAL) {
            return battery_percent_stabilizer_update(&corne_display_stabilizer, 100,
                                                     true, (uint32_t)now_ms);
        }
        corne_battery_session.full_until_ms = 0;
    }

    /* The library's boolean selects which direction is allowed; it is
     * not a physical charging assertion here. Both the confirmed voltage
     * and the latest reading must support that direction. This permits
     * recovery after load removal instead of V6's permanently low latch. */
    if (!corne_display_stabilizer.primed) {
        return battery_percent_stabilizer_update(&corne_display_stabilizer, percent,
                                                 false, (uint32_t)now_ms);
    }
    uint8_t shown = corne_display_stabilizer.value;
    if (confirmed <= CORNE_BP_CRITICAL && current <= CORNE_BP_CRITICAL &&
        percent <= CORNE_BP_CRITICAL && shown > CORNE_BP_CRITICAL) {
        battery_percent_stabilizer_init(&corne_display_stabilizer,
                                       CORNE_BP_HYSTERESIS, CORNE_BP_RATE_MS);
        return battery_percent_stabilizer_update(&corne_display_stabilizer, percent,
                                                 false, (uint32_t)now_ms);
    }
    if (percent > shown && confirmed > shown && current > shown) {
        return battery_percent_stabilizer_update(&corne_display_stabilizer, percent,
                                                 true, (uint32_t)now_ms);
    }
    if (percent < shown && confirmed < shown && current < shown) {
        return battery_percent_stabilizer_update(&corne_display_stabilizer, percent,
                                                 false, (uint32_t)now_ms);
    }
    return shown;
}

#if DT_HAS_CHOSEN(zmk_battery)
static const struct device *const battery = DEVICE_DT_GET(DT_CHOSEN(zmk_battery));
#else
#warning                                                                                           \
    "Using a node labeled BATTERY for the battery sensor is deprecated. Set a zmk,battery chosen node instead. (Ignore this if you don't have a battery sensor.)"
static const struct device *battery;
#endif

/* This replacement is intentionally restricted to the confirmed nRF52840
 * VDDH gauge configuration. Other sensor modes must use upstream battery.c. */
#if !IS_ENABLED(CONFIG_ZMK_BATTERY_NRF_VDDH) || \
    !IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING_FETCH_MODE_STATE_OF_CHARGE) || \
    !defined(CONFIG_SOC_NRF52840)
#error "Corne battery patch requires the pinned nRF52840 VDDH gauge"
#endif

static bool corne_usb_present(void) {
    /* Same local hardware check as the RGB widget; works on either half.
     * VBUS means USB present, not that the charger is necessarily charging. */
    return (NRF_POWER->USBREGSTATUS & 0x01U) != 0U;
}

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
bool corne_activity_sleep_transition(void);
/* CORNE_BATTERY_DRAIN_V9: serialize only ADC access, not BLE notifications. */
K_MUTEX_DEFINE(corne_battery_adc_mutex);
#endif

static int corne_battery_fetch_voltage(const struct device *battery, struct sensor_value *voltage) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    int rc = k_mutex_lock(&corne_battery_adc_mutex, K_FOREVER);
    if (rc != 0) {
        return rc;
    }
    if (corne_activity_sleep_transition() || zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE) {
        k_mutex_unlock(&corne_battery_adc_mutex);
        return -EAGAIN;
    }
#else
    int rc;
#endif
    rc = sensor_sample_fetch_chan(battery, SENSOR_CHAN_GAUGE_VOLTAGE);
    if (rc != 0) {
        LOG_DBG("Failed to fetch battery values: %d", rc);
    } else {
        rc = sensor_channel_get(battery, SENSOR_CHAN_GAUGE_VOLTAGE, voltage);
        if (rc != 0) {
            LOG_DBG("Failed to get battery voltage: %d", rc);
        }
    }
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    k_mutex_unlock(&corne_battery_adc_mutex);
#endif
    return rc;
}

static int zmk_battery_update(const struct device *battery) {
    struct sensor_value voltage;
    bool usb_before = corne_usb_present();
    int rc = corne_battery_fetch_voltage(battery, &voltage);
    if (rc != 0) {
        return rc;
    }
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    if (corne_activity_sleep_transition()) {
        return -EAGAIN;
    }
#endif
    int32_t mv = voltage.val1 * 1000 + voltage.val2 / 1000;
    bool usb = corne_usb_present();
    if (usb_before != usb) {
        /* Discard a sample taken across a power-source transition. */
        return -EAGAIN;
    }
    if (mv < 1000 || mv > 5500) {
        LOG_WRN("Invalid VDDH battery sample: %d mV", mv);
        return -ERANGE;
    }

    uint8_t pct = corne_estimate((uint16_t)mv, usb, k_uptime_get());
    if (corne_battery_read_percent() != pct) {
        atomic_set(&last_state_of_charge, pct);
        rc = raise_zmk_battery_state_changed(
            (struct zmk_battery_state_changed){.state_of_charge = pct});
        if (rc != 0) {
            LOG_ERR("Failed to raise battery state changed event: %d", rc);
            return rc;
        }
    }
#if IS_ENABLED(CONFIG_BT_BAS)
    if (bt_bas_get_battery_level() != pct) {
        rc = bt_bas_set_battery_level(pct);
        if (rc != 0) {
            LOG_WRN("Failed to set BAS GATT battery level (err %d)", rc);
            return rc;
        }
    }
#endif
    return 0;
}

/* CORNE_BATTERY_IDLE_V8: discard work queued just before IDLE/SLEEP. */
static void zmk_battery_work(struct k_work *work) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    if (corne_activity_sleep_transition()) {
        return;
    }
#endif
    if (zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE) {
        return;
    }
    int rc = zmk_battery_update(battery);

    if (rc != 0) {
        LOG_DBG("Failed to update battery value: %d.", rc);
    }
}

K_WORK_DEFINE(battery_work, zmk_battery_work);

static void zmk_battery_timer(struct k_timer *timer) {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    if (zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE) {
        return;
    }
#endif
    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &battery_work);
}

K_TIMER_DEFINE(battery_timer, zmk_battery_timer, NULL);

static void zmk_battery_start_reporting() {
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
    if (corne_activity_sleep_transition()) {
        return;
    }
#endif
    if (device_is_ready(battery)) {
        k_timer_start(&battery_timer, K_NO_WAIT, K_SECONDS(CONFIG_ZMK_BATTERY_REPORT_INTERVAL));
    }
}

static int zmk_battery_init(void) {
#if !DT_HAS_CHOSEN(zmk_battery)
    battery = device_get_binding("BATTERY");

    if (battery == NULL) {
        return -ENODEV;
    }

    LOG_WRN("Finding battery device labeled BATTERY is deprecated. Use zmk,battery chosen node.");
#endif

    if (!device_is_ready(battery)) {
        LOG_ERR("Battery device \"%s\" is not ready", battery->name);
        return -ENODEV;
    }

    zmk_battery_start_reporting();
    return 0;
}

static int battery_event_listener(const zmk_event_t *eh) {

    if (as_zmk_activity_state_changed(eh)) {
        switch (zmk_activity_get_state()) {
        case ZMK_ACTIVITY_ACTIVE:
            zmk_battery_start_reporting();
            return 0;
        case ZMK_ACTIVITY_SLEEP:
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)
            k_timer_stop(&battery_timer);
            (void)k_work_cancel(&battery_work);
            /* Bound the ADC drain. Never wait for a BLE notification on the
             * low-priority queue from the system workqueue. */
            {
                int rc = k_mutex_lock(&corne_battery_adc_mutex, K_MSEC(250));
                if (rc == 0) {
                    k_mutex_unlock(&corne_battery_adc_mutex);
                }
                return rc;
            }
#endif
            /* fall through */
        case ZMK_ACTIVITY_IDLE:
            k_timer_stop(&battery_timer);
            (void)k_work_cancel(&battery_work);
            return 0;
        default:
            break;
        }
    }
    return -ENOTSUP;
}

ZMK_LISTENER(battery, battery_event_listener);

ZMK_SUBSCRIPTION(battery, zmk_activity_state_changed);

SYS_INIT(zmk_battery_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
