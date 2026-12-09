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
    const uint16_t init_delay_ms;
};

/* CORNE_EXT_POWER_PM_V8
 * status: physical GPIO state, requested: most recent successful policy
 * request. Suspend only changes the former; resume restores the latter.
 */
struct ext_power_generic_data {
    bool status;
    bool requested;
    bool suspended;
    uint32_t generation;
    struct k_spinlock rail_lock;
};

int ext_power_save_state(void) {
    return 0;
}

/* Caller holds rail_lock. GPIO0 is a local nRF GPIO controller, not
 * a sleeping bus expander. No sleeps, settings writes or work submission
 * inside this critical section.
 */
static int corne_rail_apply_locked(const struct device *dev, bool on) {
    struct ext_power_generic_data *data = dev->data;
    const struct ext_power_generic_config *config = dev->config;
    for (size_t i = 0; i < config->control_gpios_count; i++) {
        int rc = gpio_pin_set_dt(&config->control[i], on ? 1 : 0);
        if (rc != 0) {
            return rc;
        }
    }
    if (data->status != on) {
        data->generation++;
    }
    data->status = on;
    return 0;
}

static int corne_rail_request(const struct device *dev, bool on) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    /* Reject an ON request during PM suspension. In particular, do not
     * return success and let the RGB manager start SPI on an unpowered rail.
     * OFF remains legal and cancels any previously requested ON. */
    int rc = (on && data->suspended) ? -EBUSY : corne_rail_apply_locked(dev, on);
    if (rc == 0) {
        data->requested = on;
    }
    k_spin_unlock(&data->rail_lock, key);
    return rc;
}

static int ext_power_generic_enable(const struct device *dev) {
    return corne_rail_request(dev, true);
}

static int ext_power_generic_disable(const struct device *dev) {
    return corne_rail_request(dev, false);
}

static int ext_power_generic_get(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    bool on = data->status;
    k_spin_unlock(&data->rail_lock, key);
    return on;
}

/* The RGB renderer uses this to invalidate cached frames after any
 * physical rail transition, including PM cycles outside its mutex. */
uint32_t corne_ext_power_generation(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    uint32_t generation = data->generation;
    k_spin_unlock(&data->rail_lock, key);
    return generation;
}

static int ext_power_generic_init(const struct device *dev) {
    const struct ext_power_generic_config *config = dev->config;

    for (int i = 0; i < config->control_gpios_count; i++) {
        const struct gpio_dt_spec *gpio = &config->control[i];
        if (gpio_pin_configure_dt(gpio, GPIO_OUTPUT_INACTIVE)) {
            LOG_ERR("Failed to configure ext-power control pin %d", i);
            return -EIO;
        }
    }

    /* Preserve the original power-up and startup delay. Once settings
     * are loaded the RGB manager is the sole owner of the rail. */
    int rc = ext_power_enable(dev);
    if (rc != 0) {
        return rc;
    }

    if (config->init_delay_ms) {
        k_msleep(config->init_delay_ms);
    }

    return 0;
}

#ifdef CONFIG_PM_DEVICE
static int ext_power_generic_pm_action(const struct device *dev, enum pm_device_action action) {
    struct ext_power_generic_data *data = dev->data;
    if (action != PM_DEVICE_ACTION_RESUME && action != PM_DEVICE_ACTION_SUSPEND) {
        return -ENOTSUP;
    }
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    /* Do not manufacture an ON request on resume. In particular, an
     * RGB OFF during suspend must be allowed to cancel an earlier ON.
     * Keep the logical request intact across a temporary PM suspension.
     */
    bool suspending = action == PM_DEVICE_ACTION_SUSPEND;
    int rc = corne_rail_apply_locked(dev, !suspending && data->requested);
    if (rc == 0) {
        data->suspended = suspending;
    }
    k_spin_unlock(&data->rail_lock, key);
    return rc;
}
#endif /* CONFIG_PM_DEVICE */

static const struct gpio_dt_spec ext_power_control_gpios[DT_INST_PROP_LEN(0, control_gpios)] = {
    DT_INST_FOREACH_PROP_ELEM_SEP(0, control_gpios, GPIO_DT_SPEC_GET_BY_IDX, (, ))};

static const struct ext_power_generic_config config = {
    .control = ext_power_control_gpios,
    .control_gpios_count = DT_INST_PROP_LEN(0, control_gpios),
    .init_delay_ms = DT_INST_PROP_OR(0, init_delay_ms, 0)};

static struct ext_power_generic_data data = {
    .status = false,
};

static const struct ext_power_api api = {.enable = ext_power_generic_enable,
                                         .disable = ext_power_generic_disable,
                                         .get = ext_power_generic_get};

#define ZMK_EXT_POWER_INIT_PRIORITY 81

PM_DEVICE_DT_INST_DEFINE(0, ext_power_generic_pm_action);
DEVICE_DT_INST_DEFINE(0, ext_power_generic_init, PM_DEVICE_DT_INST_GET(0), &data, &config,
                      POST_KERNEL, ZMK_EXT_POWER_INIT_PRIORITY, &api);

#endif /* DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) */
