/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_ext_power_generic

#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/pm/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <hal/nrf_gpio.h>

#include <drivers/ext_power.h>

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || \
    !(IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT) || IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT))
#error "CORNE_EXT_POWER_PM_V8 must only be compiled for the Eyelash Corne split"
#endif

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct ext_power_generic_config {
    const struct gpio_dt_spec *control;
    const size_t control_gpios_count;
};

/* CORNE_EXT_POWER_PM_V8 (historical installer marker)
 * CORNE_RGB_RAIL_POLICY_V14: this board's P0.13 is dedicated to LEDs.
 * Boot and PM resume are OFF. Only the RGB manager can request ON/OFF.
 * GPIO output latch is checked, not confused with measured LED voltage.
 */
struct ext_power_generic_data {
    bool status;
    bool suspended;
    uint32_t generation;
    int64_t rail_started_ms;
    uint64_t rail_total_ms;
    struct k_spinlock rail_lock;
};

int ext_power_save_state(void) {
    return 0;
}

/* Both shields share the active-high P0.13 rail. Read the output latch
 * rather than gpio_pin_get_dt() on an output with its input disconnected. */
static int corne_rail_read_locked(struct ext_power_generic_data *data) {
    if (!(NRF_P0->DIR & (1UL << 13))) {
        return -EIO;
    }
    bool on = (NRF_P0->OUT & (1UL << 13)) != 0;
    if (data->status != on) {
        int64_t now=k_uptime_get();
        if(data->status) data->rail_total_ms+=(uint64_t)(now-data->rail_started_ms);
        else data->rail_started_ms=now;
        data->generation++;
        data->status = on;
    }
    return on;
}

static int corne_rail_apply_locked(const struct device *dev, bool on) {
    struct ext_power_generic_data *data = dev->data;
    const struct ext_power_generic_config *config = dev->config;
    for (size_t i = 0; i < config->control_gpios_count; i++) {
        int rc = gpio_pin_set_dt(&config->control[i], on ? 1 : 0);
        if (rc != 0) {
            return rc;
        }
    }
    int actual = corne_rail_read_locked(data);
    return actual == (int)on ? 0 : -EIO;
}

/* Private board-specific entry point: called under rgb_rail_mutex only.
 * An unrelated &ext_power behavior cannot bypass the demand arbiter. */
bool corne_activity_sleep_transition(void);
int corne_ext_power_set_rgb(const struct device *dev, bool on);
int corne_ext_power_set_rgb(const struct device *dev, bool on) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    int rc = (on && (data->suspended || corne_activity_sleep_transition())) ?
                 -EBUSY : corne_rail_apply_locked(dev, on);
    k_spin_unlock(&data->rail_lock, key);
    return rc;
}

/* No raw &ext_power binding exists in the supplied keymap. Reject both
 * raw commands so a third-party caller cannot race a live SPI transfer. */
static int ext_power_generic_enable(const struct device *dev) {
    ARG_UNUSED(dev);
    return -EPERM;
}
static int ext_power_generic_disable(const struct device *dev) {
    ARG_UNUSED(dev);
    return -EPERM;
}
static int ext_power_generic_get(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    int on = corne_rail_read_locked(data);
    k_spin_unlock(&data->rail_lock, key);
    return on;
}

/* The RGB renderer uses this to invalidate cached frames after any
 * physical rail transition, including PM cycles outside its mutex. */
uint32_t corne_ext_power_generation(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    (void)corne_rail_read_locked(data);
    uint32_t generation = data->generation;
    k_spin_unlock(&data->rail_lock, key);
    return generation;
}

static int ext_power_generic_init(const struct device *dev) {
    const struct ext_power_generic_config *config = dev->config;

    for (size_t i = 0; i < config->control_gpios_count; i++) {
        const struct gpio_dt_spec *gpio = &config->control[i];
        if (gpio_pin_configure_dt(gpio, GPIO_OUTPUT_INACTIVE)) {
            LOG_ERR("Failed to configure ext-power control pin %zu", i);
            return -EIO;
        }
    }

    /* gpio_pin_configure_dt(... INACTIVE) is the first rail action.
     * Do not turn LEDs on just to wait for settings/widget init. */
    return corne_ext_power_set_rgb(dev, false);
}

#ifdef CONFIG_PM_DEVICE
static int ext_power_generic_pm_action(const struct device *dev, enum pm_device_action action) {
    struct ext_power_generic_data *data = dev->data;
    if (action != PM_DEVICE_ACTION_RESUME && action != PM_DEVICE_ACTION_SUSPEND) {
        return -ENOTSUP;
    }
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    /* PM resume must not restore a historical LED request. Fresh policy
     * reconciliation after an aborted sleep is the only way back ON. */
    bool suspending = action == PM_DEVICE_ACTION_SUSPEND;
    int rc = corne_rail_apply_locked(dev, false);
    if (rc == 0) {
        data->suspended = suspending;
    }
    k_spin_unlock(&data->rail_lock, key);
    return rc;
}
#endif /* CONFIG_PM_DEVICE */

BUILD_ASSERT(DT_INST_PROP_LEN(0, control_gpios) == 1, "Dedicated Corne LED rail");
BUILD_ASSERT(DT_INST_GPIO_PIN(0, control_gpios) == 13, "Corne P0.13 LED rail");

static const struct gpio_dt_spec ext_power_control_gpios[DT_INST_PROP_LEN(0, control_gpios)] = {
    DT_INST_FOREACH_PROP_ELEM_SEP(0, control_gpios, GPIO_DT_SPEC_GET_BY_IDX, (, ))};

static const struct ext_power_generic_config config = {
    .control = ext_power_control_gpios,
    .control_gpios_count = DT_INST_PROP_LEN(0, control_gpios)};

static struct ext_power_generic_data data = {
    .status = false,
};

/* Read-only diagnostic. GPIO latch, not a current/voltage measurement. */
void corne_ext_power_audit(int32_t *out);
void corne_ext_power_audit(int32_t *out) {
    k_spinlock_key_t key=k_spin_lock(&data.rail_lock);
    int on=corne_rail_read_locked(&data);
    uint64_t ms=data.rail_total_ms;
    if(data.status)ms+=(uint64_t)(k_uptime_get()-data.rail_started_ms);
    uint64_t seconds=ms/1000u;
    out[0]=on;
    out[1]=seconds>INT32_MAX?INT32_MAX:(int32_t)seconds;
    out[2]=data.generation>INT32_MAX?INT32_MAX:(int32_t)data.generation;
    k_spin_unlock(&data.rail_lock,key);
}

static const struct ext_power_api api = {.enable = ext_power_generic_enable,
                                         .disable = ext_power_generic_disable,
                                         .get = ext_power_generic_get};

#define ZMK_EXT_POWER_INIT_PRIORITY 81

PM_DEVICE_DT_INST_DEFINE(0, ext_power_generic_pm_action);
DEVICE_DT_INST_DEFINE(0, ext_power_generic_init, PM_DEVICE_DT_INST_GET(0), &data, &config,
                      POST_KERNEL, ZMK_EXT_POWER_INIT_PRIORITY, &api);

#endif /* DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) */
