#!/bin/sh
set -eu
: "${BASE_DIR:?missing BASE_DIR}"
: "${SHIELD:?missing SHIELD}"
: "${GITHUB_WORKSPACE:?missing GITHUB_WORKSPACE}"

# Apply QDEC per-sample FIFO fix (left half only)
case "$SHIELD" in
  *eyelash_corne_left*)
    (
      set -eu
      zephyr_dir="${BASE_DIR}/zephyr"
      zmk_dir="${BASE_DIR}/zmk"
      driver_file="$zephyr_dir/drivers/sensor/qdec_nrfx/qdec_nrfx.c"
      zmk_sensors="$zmk_dir/app/src/sensors.c"

      test -f "${GITHUB_WORKSPACE}/patches/patch_qdec_sample_fifo.py"
      test -f "${GITHUB_WORKSPACE}/patches/patch_zmk_sensor_fifo.py"
      test -f "$driver_file"
      test -f "$zmk_sensors"

      # Preserve the user's per-sample encoder fix, but only in the left build
      # where the physical encoder exists.
      git -C "$zephyr_dir" restore --source=HEAD -- drivers/sensor/qdec_nrfx/qdec_nrfx.c
      git -C "$zmk_dir" restore --source=HEAD -- app/src/sensors.c

      python3 "${GITHUB_WORKSPACE}/patches/patch_qdec_sample_fifo.py" "$zephyr_dir"
      python3 "${GITHUB_WORKSPACE}/patches/patch_zmk_sensor_fifo.py" "$zmk_dir"

      grep -Fq 'QDEC_SAMPLE_FIFO_PATCH_V1' "$driver_file"
      grep -Fq '.sample_inten = true,' "$driver_file"
      grep -Fq '.reportper_inten = false,' "$driver_file"
      grep -Fq 'ZMK_SENSOR_TRIGGER_FIFO_PATCH_V1' "$zmk_sensors"
      grep -Fq 'k_msgq_put(&pending_sensor_indices, &queued_index, K_NO_WAIT)' "$zmk_sensors"
      echo "Left-half QDEC per-sample FIFO patch verified."
    )
    ;;
esac

# Apply RGB16 underglow patch
case "$SHIELD" in
  *eyelash_corne*)
    (
      set -eu

      test -f "${GITHUB_WORKSPACE}/patches/rgb_underglow.c"
      test -f "${BASE_DIR}/zmk/app/src/rgb_underglow.c"

      cp "${GITHUB_WORKSPACE}/patches/rgb_underglow.c" \
         "${BASE_DIR}/zmk/app/src/rgb_underglow.c"

      grep -q "UNDERGLOW_EFFECT_COLUMN_RAINBOW" \
          "${BASE_DIR}/zmk/app/src/rgb_underglow.c"
      grep -q "UNDERGLOW_EFFECT_MATRIX" \
          "${BASE_DIR}/zmk/app/src/rgb_underglow.c"

      echo "RGB16 patch verification passed."
    )
    ;;
esac

# Apply SAADC, SPIM3 and WS2812 idle-power fixes
case "$SHIELD" in
  *eyelash_corne*)
    (
      set -eu
      zephyr_dir="${BASE_DIR}/zephyr"
      hal_nordic_dir="${BASE_DIR}/modules/hal/nordic"
      widget_module="${BASE_DIR}/zmk-ws2812-driver"
      saadc_file="$zephyr_dir/drivers/adc/adc_nrfx_saadc.c"
      spim_file="$hal_nordic_dir/nrfx/drivers/src/nrfx_spim.c"
      widget_file="$widget_module/src/widget.c"

      test -f "${GITHUB_WORKSPACE}/patches/patch_firmware_power.py"
      test -f "${GITHUB_WORKSPACE}/patches/ws2812_widget.c"
      test -f "$saadc_file"
      test -f "$spim_file"
      test -f "$widget_file"

      # The widget source is intentionally pinned in config/west.yml.
      # Fail clearly if the manifest and this deterministic patch ever diverge.
      test "$(git -C "$widget_module" rev-parse --short=7 HEAD)" = "a8674a9"

      # Reset cached dependency sources before applying deterministic patches.
      git -C "$zephyr_dir" restore --source=HEAD -- drivers/adc/adc_nrfx_saadc.c
      git -C "$hal_nordic_dir" restore --source=HEAD -- nrfx/drivers/src/nrfx_spim.c
      git -C "$widget_module" restore --source=HEAD -- src/widget.c
      rm -f "$saadc_file.before_power_patch.bak" \
            "$spim_file.before_power_patch.bak" \
            "$widget_file.before_power_patch.bak"

      python3 "${GITHUB_WORKSPACE}/patches/patch_firmware_power.py" \
        "$saadc_file" "$spim_file" "$widget_file"

      grep -Fq 'ZMK_SAADC_STOP_CONFIRMED_V3' "$saadc_file"
      grep -Fq 'ZMK_SPIM3_ANOMALY_195_AFTER_EACH_DISABLE_V1' "$spim_file"
      grep -Fq 'ZMK_WS2812_IDLE_EXT_POWER_PATCH_V5' "$widget_file"
      grep -Fq 'CORNE_WS2812_POWER_V8' "$widget_file"
      grep -Fq 'acquire_widget_strip_locked' "$widget_file"
      grep -Fq 'release_widget_strip_locked' "$widget_file"
      grep -Fq 'ZMK_CORNE_RGB_RAIL_ARBITER_V5' "${BASE_DIR}/zmk/app/src/rgb_underglow.c"
      echo "SAADC STOP V3, SPIM3 Anomaly 195 and WS2812 idle-power V5 fixes verified."
    )
    ;;
esac

# Restore upstream EXT_POWER source (all builds)
(
  set -eu
  zmk_dir="${BASE_DIR}/zmk"
  git -C "$zmk_dir" restore --source=HEAD -- app/src/ext_power_generic.c
  git -C "$zmk_dir" diff --exit-code -- app/src/ext_power_generic.c
)

# Apply Corne EXT_POWER V8 to both halves
case "$SHIELD" in
  *eyelash_corne*)
    (
      set -eu
      zmk_dir="${BASE_DIR}/zmk"
      python3 "${GITHUB_WORKSPACE}/patches/patch_right_ext_power_pm.py" "$zmk_dir"
      cmp "${GITHUB_WORKSPACE}/patches/ext_power_generic.c" "$zmk_dir/app/src/ext_power_generic.c"
      grep -Fq 'CORNE_EXT_POWER_PM_V8' "$zmk_dir/app/src/ext_power_generic.c"
      grep -Fq 'CORNE_RGB_BLACK_IDLE_V3' "$zmk_dir/app/src/rgb_underglow.c"
      echo "Unified EXT_POWER driver installed for this Corne build."
    )
    ;;
esac

# Install the integrated Corne activity, remote synchronization and runtime limits
case "$SHIELD" in
  *eyelash_corne*)
    (
      set -eu
      zmk_dir="${BASE_DIR}/zmk"
      widget_module="${BASE_DIR}/zmk-ws2812-driver"
      git -C "$zmk_dir" restore --source=HEAD -- app/src/activity.c
      git -C "$widget_module" restore --source=HEAD -- src/behaviors/behavior_ws2812_activity_sync.c
      python3 "${GITHUB_WORKSPACE}/patches/patch_activity_sleep_v8.py" "$zmk_dir" "$widget_module"
      # These are the same V18.5 limits sources used by Studio RPC.
      # Install them now, with the final activity translation unit.
      for rel in app/src/corne_v18_activity.inc app/include/zmk/corne_v18_limits.h; do
        source="${GITHUB_WORKSPACE}/dya/v18/$(basename "$rel")"
        test -s "$source"
        if [ -e "$zmk_dir/$rel" ]; then
          cmp "$source" "$zmk_dir/$rel"
        else
          cp "$source" "$zmk_dir/$rel"
        fi
        cmp "$source" "$zmk_dir/$rel"
      done
      cmp "${GITHUB_WORKSPACE}/patches/activity_v8.c" "$zmk_dir/app/src/activity.c"
      cmp "${GITHUB_WORKSPACE}/patches/behavior_ws2812_activity_sync_v8.c" "$widget_module/src/behaviors/behavior_ws2812_activity_sync.c"
      grep -Fq 'CORNE_ACTIVITY_SLEEP_V8' "$zmk_dir/app/src/activity.c"
      grep -Fq 'CORNE_REMOTE_ACTIVITY_V8' "$widget_module/src/behaviors/behavior_ws2812_activity_sync.c"
    )
    ;;
esac

# Apply V11 split and battery index fixes, V13 sleep commands
case "$SHIELD" in
  *eyelash_corne*)
    (
      set -eu
      zmk_dir="${BASE_DIR}/zmk"
      widget_module="${BASE_DIR}/zmk-ws2812-driver"
      git -C "$zmk_dir" restore --source=HEAD -- app/src/split/bluetooth/central.c app/src/split/central.c app/src/split/peripheral.c
      git -C "$widget_module" restore --source=HEAD -- src/behavior_sleep_source.c src/behavior_sleep_all.c
      python3 "${GITHUB_WORKSPACE}/patches/patch_split_v9.py" "$zmk_dir" "$widget_module"
      python3 "${GITHUB_WORKSPACE}/patches/patch_sleep_delivery_v10.py" "$zmk_dir" "$widget_module"
      cmp "${GITHUB_WORKSPACE}/patches/behavior_sleep_all_v10.c" "$widget_module/src/behavior_sleep_all.c"
      grep -Fq 'CORNE_SLEEP_TX_STATUS_V10' "$zmk_dir/app/src/split/bluetooth/central.c"
      grep -Fq 'CORNE_SLEEP_LINK_V11' "$zmk_dir/app/src/split/bluetooth/central.c"
      grep -Fq 'CORNE_SPLIT_BATTERY_SOURCE_V11' "$zmk_dir/app/src/split/bluetooth/central.c"
      grep -Fq 'CORNE_SPLIT_BATTERY_BOUNDS_V11' "$zmk_dir/app/src/split/central.c"
      grep -Fq 'CORNE_SLEEP_ALL_V13' "$widget_module/src/behavior_sleep_all.c"
      cmp "${GITHUB_WORKSPACE}/patches/behavior_sleep_source_v9.c" "$widget_module/src/behavior_sleep_source.c"
      grep -Fq 'CORNE_RECONNECT_SNAPSHOT_V9' "$zmk_dir/app/src/split/bluetooth/central.c"
      grep -Fq 'CORNE_SPLIT_RETURN_V9' "$zmk_dir/app/src/split/peripheral.c"
    )
    ;;
esac

# Apply Corne battery-percent V12 and shared V13 matrix wake guard
case "$SHIELD" in
  *eyelash_corne*)
    (
      set -eu
      zmk_dir="${BASE_DIR}/zmk"
      git -C "$zmk_dir" restore --source=HEAD -- app/src/battery.c app/CMakeLists.txt
      git -C "$zmk_dir" restore --source=HEAD -- app/module/drivers/kscan/kscan_gpio_matrix.c app/module/drivers/sensor/battery/battery_nrf_vddh.c
      python3 "${GITHUB_WORKSPACE}/patches/patch_sleep_battery_v12.py" "$zmk_dir"
      python3 "${GITHUB_WORKSPACE}/patches/patch_battery_soc.py" "$zmk_dir"
      cmp "${GITHUB_WORKSPACE}/patches/battery_reporting.c" "$zmk_dir/app/src/battery.c"
      grep -Fq 'CORNE_BATTERY_PERCENT_V12' "$zmk_dir/app/src/battery.c"
      grep -Fqx 'target_sources_ifdef(CONFIG_ZMK_BATTERY_REPORTING app PRIVATE src/corne_battery_percent/battery_percent.c)' "$zmk_dir/app/CMakeLists.txt"
      for file in battery_percent.c battery_percent.h LICENSE; do
        cmp "${GITHUB_WORKSPACE}/patches/battery-percent/$file" "$zmk_dir/app/src/corne_battery_percent/$file"
      done
      echo "Vendored battery-percent V12 installed."
    )
    ;;
esac

