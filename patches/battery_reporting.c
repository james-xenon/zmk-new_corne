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
/* V38 passive evidence, RAM only. No extra sensor reads or timer. */
static struct k_spinlock corne_battery_audit_lock;
static int32_t corne_last_mv = -1;
static int64_t corne_last_sample_ms;
static uint32_t corne_sample_count;
static bool corne_last_sample_usb;

int corne_battery_read_percent(void);
int corne_battery_read_percent(void) { return (int)atomic_get(&last_state_of_charge); }

uint8_t zmk_battery_state_of_charge(void) {
    int pct = corne_battery_read_percent();
    return pct < 0 ? 0 : (uint8_t)pct;
}

/* CORNE_BATTERY_PERCENT_V12: stateless, nearest integer SOC from the
 * current oversampled voltage. No history, hold, deadband or rate limiter.
 * Retain the established nonlinear LiPo curve and 3450 mV empty endpoint;
 * interpolate the lower segment continuously instead of jumping at cutoff.
 * This is a voltage estimate, not a coulomb counter. */
#define CORNE_BP_EMPTY_MV 3450U
#define CORNE_BP_FIRST_POINT_MV 3675U

static uint8_t corne_estimate(uint16_t mv) {
    if (mv <= CORNE_BP_EMPTY_MV) {
        return 0;
    }
    if (mv < CORNE_BP_FIRST_POINT_MV) {
        const unsigned span = CORNE_BP_FIRST_POINT_MV - CORNE_BP_EMPTY_MV;
        return (uint8_t)(((mv - CORNE_BP_EMPTY_MV) * 5U + span / 2U) / span);
    }
    return battery_percent_from_millivolts(&battery_percent_curve_lipo, mv);
}

/* A failed event must not permanently suppress the next report of the same
 * measured percent. Keep published and locally measured values separate. */
static int last_event_state_of_charge = -1;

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

bool corne_activity_sleep_transition(void);
/* CORNE_BATTERY_DRAIN_V9 / V13: same ADC drain on both halves. */
K_MUTEX_DEFINE(corne_battery_adc_mutex);

static int corne_battery_fetch_voltage(const struct device *battery, struct sensor_value *voltage) {
    int rc = k_mutex_lock(&corne_battery_adc_mutex, K_FOREVER);
    if (rc != 0) {
        return rc;
    }
    if (corne_activity_sleep_transition() || zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE) {
        k_mutex_unlock(&corne_battery_adc_mutex);
        return -EAGAIN;
    }

    rc = sensor_sample_fetch_chan(battery, SENSOR_CHAN_GAUGE_VOLTAGE);
    if (rc != 0) {
        LOG_DBG("Failed to fetch battery values: %d", rc);
    } else {
        rc = sensor_channel_get(battery, SENSOR_CHAN_GAUGE_VOLTAGE, voltage);
        if (rc != 0) {
            LOG_DBG("Failed to get battery voltage: %d", rc);
        }
    }
    k_mutex_unlock(&corne_battery_adc_mutex);
    return rc;
}

static int zmk_battery_update(const struct device *battery) {
    struct sensor_value voltage;
    bool usb_before = corne_usb_present();
    int rc = corne_battery_fetch_voltage(battery, &voltage);
    if (rc != 0) {
        return rc;
    }
    if (corne_activity_sleep_transition()) {
        return -EAGAIN;
    }
    if (zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE) {
        return -EAGAIN;
    }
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

    uint8_t pct = corne_estimate((uint16_t)mv);
    k_spinlock_key_t audit_key=k_spin_lock(&corne_battery_audit_lock);
    atomic_set(&last_state_of_charge, pct);
    corne_last_mv=mv;
    corne_last_sample_ms=k_uptime_get();
    corne_last_sample_usb=usb;
    if(corne_sample_count<INT32_MAX)++corne_sample_count;
    k_spin_unlock(&corne_battery_audit_lock,audit_key);
    int event_rc = 0;
    if (last_event_state_of_charge != pct) {
        event_rc = raise_zmk_battery_state_changed(
            (struct zmk_battery_state_changed){.state_of_charge = pct});
        if (event_rc == 0) {
            last_event_state_of_charge = pct;
        } else {
            LOG_ERR("Failed to raise battery state changed event: %d", event_rc);
        }
    }
#if IS_ENABLED(CONFIG_BT_BAS)
    /* Still update the readable GATT value if another listener failed. */
    if (bt_bas_get_battery_level() != pct) {
        rc = bt_bas_set_battery_level(pct);
        if (rc != 0) {
            LOG_WRN("Failed to set BAS GATT battery level (err %d)", rc);
            return rc;
        }
    }
#endif
    return event_rc;
}

/* CORNE_BATTERY_IDLE_V8: discard work queued just before IDLE/SLEEP. */
static void zmk_battery_work(struct k_work *work) {
    if (corne_activity_sleep_transition()) {
        return;
    }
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
    if (zmk_activity_get_state() != ZMK_ACTIVITY_ACTIVE) {
        return;
    }
    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &battery_work);
}

K_TIMER_DEFINE(battery_timer, zmk_battery_timer, NULL);

static void zmk_battery_start_reporting() {
    if (corne_activity_sleep_transition()) {
        return;
    }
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

/* V38: on-demand power audit; same implementation on both halves.
 * No sampling, radio control, display changes or activity refresh here. */
extern void corne_ext_power_audit(int32_t *out);
int corne_power_audit_page(unsigned page,int32_t *out);
int corne_power_audit_page(unsigned page,int32_t *out){
    if(page==0){
        k_spinlock_key_t key=k_spin_lock(&corne_battery_audit_lock);
        int64_t age=(k_uptime_get()-corne_last_sample_ms)/1000;
        out[0]=corne_last_mv;
        out[1]=corne_battery_read_percent();
        out[2]=corne_last_mv<0?-1:age>INT32_MAX?INT32_MAX:(int32_t)age;
        out[3]=(int32_t)corne_sample_count;
        k_spin_unlock(&corne_battery_audit_lock,key);
    }else if(page==1){
        corne_ext_power_audit(out);
        out[3]=(int32_t)NRF_SPIM3->ENABLE;
    }else if(page==2){
        int64_t uptime=k_uptime_get()/1000;
        out[0]=uptime>INT32_MAX?INT32_MAX:(int32_t)uptime;
        out[1]=(int32_t)zmk_activity_get_state();
        k_spinlock_key_t key=k_spin_lock(&corne_battery_audit_lock);
        int sample_flags=(corne_last_mv>=0?8:0)|(corne_last_sample_usb?4:0);
        k_spin_unlock(&corne_battery_audit_lock,key);
        /* V39.2: bit4 announces SPIM0 evidence; bit5 is the actual ENABLE.
         * Existing Studio exports the full raw flags unchanged. */
        out[2]=(corne_usb_present()?1:0)|(corne_activity_sleep_transition()?2:0)|sample_flags|
               16|(NRF_SPIM0->ENABLE?32:0);
        out[3]=(int32_t)NRF_SAADC->ENABLE;
    }else return -ERANGE;
    return 0;
}
