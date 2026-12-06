#!/usr/bin/env python3
"""Right-only Corne rail ownership fix for ZMK v0.3.0 + RGB rail arbiter V5.

The raw rail is derived from the RGB/widget policy, not a second persistent
user preference. Preserve the boot power-up and delay. Keep the requested
rail state separate from the physical GPIO state during suspend/resume.
Validate both source files before changing either. Run only in the right job.
"""
from __future__ import annotations

import argparse
import os
import stat
import tempfile
from pathlib import Path

DRIVER_MARKER = "CORNE_RIGHT_EXT_POWER_PM_V2"
RGB_MARKER = "CORNE_RIGHT_RAIL_CANCEL_REQUEST_V2"

OLD_DATA = """struct ext_power_generic_data {
    bool status;
#if IS_ENABLED(CONFIG_SETTINGS)
    bool settings_init;
#endif
};"""

NEW_DATA = """/* CORNE_RIGHT_EXT_POWER_PM_V2
 * status: physical GPIO state, requested: most recent successful policy
 * request. Suspend only changes the former; resume restores the latter.
 */
struct ext_power_generic_data {
    bool status;
    bool requested;
    struct k_spinlock rail_lock;
};"""

OLD_API = """static int ext_power_generic_enable(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    const struct ext_power_generic_config *config = dev->config;
    for (int i = 0; i < config->control_gpios_count; i++) {
        const struct gpio_dt_spec *gpio = &config->control[i];
        if (gpio_pin_set_dt(gpio, 1)) {
            LOG_WRN("Failed to set ext-power control pin %d", i);
            return -EIO;
        }
    }
    data->status = true;
    return ext_power_save_state();
}
static int ext_power_generic_disable(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    const struct ext_power_generic_config *config = dev->config;
    for (int i = 0; i < config->control_gpios_count; i++) {
        const struct gpio_dt_spec *gpio = &config->control[i];
        if (gpio_pin_set_dt(gpio, 0)) {
            LOG_WRN("Failed to clear ext-power control pin %d", i);
            return -EIO;
        }
    }
    data->status = false;
    return ext_power_save_state();
}

static int ext_power_generic_get(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    return data->status;
}
"""

NEW_API = """/* Caller holds rail_lock. GPIO0 is a local nRF GPIO controller, not
 * a sleeping bus expander. No sleeps, settings writes or work submission
 * inside this critical section.
 */
static int right_rail_apply_locked(const struct device *dev, bool on) {
    struct ext_power_generic_data *data = dev->data;
    const struct ext_power_generic_config *config = dev->config;
    for (size_t i = 0; i < config->control_gpios_count; i++) {
        int rc = gpio_pin_set_dt(&config->control[i], on ? 1 : 0);
        if (rc != 0) {
            return rc;
        }
    }
    data->status = on;
    return 0;
}

static int right_rail_request(const struct device *dev, bool on) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    int rc = right_rail_apply_locked(dev, on);
    if (rc == 0) {
        data->requested = on;
    }
    k_spin_unlock(&data->rail_lock, key);
    return rc;
}

static int ext_power_generic_enable(const struct device *dev) {
    return right_rail_request(dev, true);
}

static int ext_power_generic_disable(const struct device *dev) {
    return right_rail_request(dev, false);
}

static int ext_power_generic_get(const struct device *dev) {
    struct ext_power_generic_data *data = dev->data;
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    bool on = data->status;
    k_spin_unlock(&data->rail_lock, key);
    return on;
}
"""

OLD_PM = """static int ext_power_generic_pm_action(const struct device *dev, enum pm_device_action action) {
    switch (action) {
    case PM_DEVICE_ACTION_RESUME:
        ext_power_generic_enable(dev);
        return 0;
    case PM_DEVICE_ACTION_SUSPEND:
        ext_power_generic_disable(dev);
        return 0;
    default:
        return -ENOTSUP;
    }
}"""

NEW_PM = """static int ext_power_generic_pm_action(const struct device *dev, enum pm_device_action action) {
    struct ext_power_generic_data *data = dev->data;
    if (action != PM_DEVICE_ACTION_RESUME && action != PM_DEVICE_ACTION_SUSPEND) {
        return -ENOTSUP;
    }
    k_spinlock_key_t key = k_spin_lock(&data->rail_lock);
    /* Do not manufacture an ON request on resume. In particular, an
     * RGB OFF during suspend must be allowed to cancel an earlier ON.
     * Keep the logical request intact across a temporary PM suspension.
     */
    bool on = action == PM_DEVICE_ACTION_RESUME && data->requested;
    int rc = right_rail_apply_locked(dev, on);
    k_spin_unlock(&data->rail_lock, key);
    return rc;
}"""

OLD_RGB_OFF = """    } else if (!need_power && powered) {
        /* Latch black while the strip is still powered. Never clock a frame
         * into an intentionally unpowered strip. GPIO OFF is still attempted
         * even when the SPI write fails. */
        memset(pixels, 0, sizeof(pixels));
        memset(smoothed_pixels, 0, sizeof(smoothed_pixels));
        smoothed_pixels_initialized = true;
        int rc = led_strip_update_rgb(led_strip, smoothed_pixels, STRIP_NUM_PIXELS);
        if (rc < 0) {
            LOG_WRN("WS2812 black frame failed: %d", rc);
        }
        rc = ext_power_disable(ext_power);
        if (rc != 0) {
            return rc;
        }
    }"""

NEW_RGB_OFF = """    } else if (!need_power) {
        /* CORNE_RIGHT_RAIL_CANCEL_REQUEST_V2
         * PM may already have physically lowered the rail. Still cancel
         * the logical power request, so a later resume cannot resurrect it.
         * Only transmit a black frame if the rail is physically on.
         */
        if (powered) {
            memset(pixels, 0, sizeof(pixels));
            memset(smoothed_pixels, 0, sizeof(smoothed_pixels));
            smoothed_pixels_initialized = true;
            int rc = led_strip_update_rgb(led_strip, smoothed_pixels, STRIP_NUM_PIXELS);
            if (rc < 0) {
                LOG_WRN("WS2812 black frame failed: %d", rc);
            }
        }
        int rc = ext_power_disable(ext_power);
        if (rc != 0) {
            return rc;
        }
    }"""

GUARD = """#if !IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT) || !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#error "CORNE_RIGHT_EXT_POWER_PM_V2 must only be compiled for the right peripheral"
#endif

"""

def once(src: str, old: str, new: str, label: str) -> str:
    if src.count(old) != 1:
        raise RuntimeError(f"{label}: expected exactly one anchor, got {src.count(old)}")
    return src.replace(old, new, 1)

def patch_driver(src: str) -> str:
    if DRIVER_MARKER in src:
        if (NEW_DATA not in src or NEW_API not in src or NEW_PM not in src
                or GUARD not in src or "#if IS_ENABLED(CONFIG_SETTINGS)" in src):
            raise RuntimeError("Incomplete or modified right power patch")
        return src
    src = once(src, OLD_DATA, NEW_DATA, "ZMK v0.3.0 driver data")
    src = once(src, OLD_API, NEW_API, "ZMK v0.3.0 driver API")
    src = once(src, OLD_PM, NEW_PM, "ZMK v0.3.0 PM callback")
    src = once(src, "#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)\n",
               "#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)\n" + GUARD,
               "right-only guard")
    # All remaining SETTINGS blocks belong exclusively to this raw rail.
    # Disable them only in this right-only translation unit. The RGB and
    # widget settings handlers in their own files are entirely unchanged.
    settings = "#if IS_ENABLED(CONFIG_SETTINGS)"
    if src.count(settings) != 5:
        raise RuntimeError("Unexpected external-power settings layout")
    src = src.replace(settings,
                      "#if 0 /* Right rail state is derived, not persistent. */")
    return src

def patch_rgb(src: str) -> str:
    if "ZMK_CORNE_RGB_RAIL_ARBITER_V5" not in src:
        raise RuntimeError("Expected the existing V5 RGB rail arbiter")
    if RGB_MARKER in src:
        if NEW_RGB_OFF not in src:
            raise RuntimeError("Incomplete or modified right RGB power patch")
        return src
    return once(src, OLD_RGB_OFF, NEW_RGB_OFF, "V5 reconcile OFF branch")

def atomic_write(path: Path, data: bytes, mode: int) -> None:
    fd, tmp = tempfile.mkstemp(prefix=path.name + ".", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.chmod(tmp, mode)
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)

def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zmk_dir", type=Path, help="ZMK v0.3.0 checkout")
    args = parser.parse_args()
    paths = (args.zmk_dir / "app/src/ext_power_generic.c",
             args.zmk_dir / "app/src/rgb_underglow.c")
    originals = [path.read_bytes() for path in paths]
    sources = [data.decode("utf-8").replace("\r\n", "\n") for data in originals]
    updated = [patch_driver(sources[0]), patch_rgb(sources[1])]
    modes = [stat.S_IMODE(path.stat().st_mode) for path in paths]
    # Both transforms must succeed before writing. Preserve source modes.
    written = []
    try:
        for i, (path, source) in enumerate(zip(paths, updated)):
            data = source.encode("utf-8")
            if data != originals[i]:
                atomic_write(path, data, modes[i])
                written.append(i)
    except Exception:
        for i in reversed(written):
            atomic_write(paths[i], originals[i], modes[i])
        raise
    print("Right rail PM V2: source guards passed; raw rail settings disabled; "
          "physical OFF and logical OFF reconciled; left source untouched.")

if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, UnicodeError) as exc:
        raise SystemExit(f"right rail patch: {exc}")
