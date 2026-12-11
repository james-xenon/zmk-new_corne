#!/usr/bin/env python3
"""V13 shared matrix guard and V12 precision changes to the v0.3.0 matrix and VDDH drivers.
CI restores both files from the pinned manifest before calling this script.
All edit anchors must match exactly once; validate both files before writes.
"""
from pathlib import Path
import sys

MATRIX_REL = 'app/module/drivers/kscan/kscan_gpio_matrix.c'
VDDH_REL = 'app/module/drivers/sensor/battery/battery_nrf_vddh.c'
MATRIX_MARK = 'CORNE_KSCAN_SYSTEM_OFF_V13'
VDDH_MARK = 'CORNE_VDDH_PRECISION_V12'
MATRIX_ANCHOR = 'static void kscan_matrix_read_end(const struct device *dev) {'
MATRIX_ADD = '''#if IS_ENABLED(CONFIG_ZMK_SLEEP) && (IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT) || IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT))
#if !USE_INTERRUPTS
#error "Corne V13 wakeup requires interrupt-driven matrix scanning"
#endif
/* CORNE_KSCAN_SYSTEM_OFF_V13
 * Called by activity work, on the same system queue as the matrix work.
 * Caller holds irq_lock during the final check and sys_poweroff.
 * Never power off with an active debounce, queued scan, or asserted row.
 * Restore ordinary level interrupts through the driver, not raw SENSE hacks.
 */
int corne_kscan_sleep_idle(const struct device *dev);
int corne_kscan_prepare_system_off(const struct device *dev);
int corne_kscan_sleep_idle(const struct device *dev) {
    if (!device_is_ready(dev)) {
        return -EIO;
    }
    const struct kscan_matrix_data *data = dev->data;
    const struct kscan_matrix_config *config = dev->config;
    if (k_work_delayable_busy_get(&data->work) != 0) {
        return -EBUSY;
    }
    for (size_t i = 0; i < config->rows * config->cols; ++i) {
        if (zmk_debounce_is_active(&data->matrix_state[i])) {
            return -EBUSY;
        }
    }
    return 0;
}

int corne_kscan_prepare_system_off(const struct device *dev) {
    const struct kscan_matrix_data *data = dev->data;
    int rc = corne_kscan_sleep_idle(dev);
    if (rc != 0) {
        return rc;
    }
    enum pm_device_state state;
    if (!pm_device_wakeup_is_enabled(dev) ||
        pm_device_state_get(dev, &state) != 0 || state != PM_DEVICE_STATE_ACTIVE) {
        return -EIO;
    }
    rc = kscan_matrix_interrupt_enable(dev);
    if (rc != 0) {
        return rc;
    }
    for (size_t i = 0; i < data->inputs.len; ++i) {
        int active = gpio_pin_get_dt(&data->inputs.gpios[i].spec);
        if (active != 0) {
            return active < 0 ? active : -EBUSY;
        }
    }
    return 0;
}
#endif

'''
VDDH_EDITS = (
    ('    int32_t val = drv_data->value.adc_raw;\n',
     '    /* CORNE_VDDH_PRECISION_V12: scale BEFORE integer mV conversion.\n'
     '     * The 12-bit signed sample times five fits int32_t, including\n'
     '     * the gain/reference conversion. Keep existing 16x oversampling. */\n'
     '    int32_t val = (int32_t)drv_data->value.adc_raw * VDDHDIV;\n'),
    ('    drv_data->value.millivolts = val * VDDHDIV;',
     '    drv_data->value.millivolts = val;'),
)

def once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError('Unexpected pinned source anchor: ' + old[:100])
    return text.replace(old, new, 1)

def matrix_patch(text):
    if "CORNE_KSCAN_SYSTEM_OFF_V12" in text:
        raise RuntimeError("Restore pinned matrix source before applying V13")
    if MATRIX_MARK in text:
        if text.count(MATRIX_ADD) != 1:
            raise RuntimeError('Incomplete existing matrix V13 patch')
        return text
    # Also verify the driver still has the expected level-wakeup and debounce flow.
    for anchor in ('GPIO_INT_LEVEL_ACTIVE', 'continue_scan = continue_scan || zmk_debounce_is_active(state);',
                   'static int kscan_matrix_interrupt_enable(const struct device *dev)',
                   'struct k_work_delayable work;'):
        if text.count(anchor) != 1:
            raise RuntimeError('Unexpected matrix driver: ' + anchor)
    return once(text, MATRIX_ANCHOR, MATRIX_ADD + MATRIX_ANCHOR)

def vddh_patch(text):
    if VDDH_MARK in text:
        if not all(text.count(new) == 1 for _, new in VDDH_EDITS):
            raise RuntimeError('Incomplete existing VDDH V12 patch')
        return text
    for anchor in ('#define VDDHDIV (5)', '.oversampling = 4,', 'drv_data->as.resolution = 12;'):
        if text.count(anchor) != 1:
            raise RuntimeError('Unexpected VDDH driver: ' + anchor)
    for old, new in VDDH_EDITS:
        text = once(text, old, new)
    return text

def main(root):
    pending = []
    for rel, patch in ((MATRIX_REL, matrix_patch), (VDDH_REL, vddh_patch)):
        path = root / rel
        old = path.read_bytes()
        new = patch(old.decode('utf-8').replace('\r\n','\n')).encode('utf-8')
        pending.append((path, old, new))
    written = []
    try:
        for path, old, new in pending:
            if old != new:
                path.write_bytes(new)
                written.append((path, old))
    except Exception:
        for path, old in written:
            path.write_bytes(old)
        raise
    print('V13 shared matrix wakeup and V12 VDDH precision installed')

if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: patch_sleep_battery_v12.py ZMK_DIR')
    main(Path(sys.argv[1]))
