/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <zmk/behavior.h>
#include <zmk/endpoints_types.h>

/* Getter only, in the original keymap implementation. */
const struct zmk_behavior_binding *corne_encoder_stock_binding(uint32_t layer,
                                                               uint32_t sensor);
/* Called after the stock encoder selects its direction and default binding.
 * No new timer, workqueue, sensor event, device, or behavior local ID. */
void corne_encoder_apply_override(const struct zmk_behavior_binding *sensor_binding,
    uint32_t layer, uint32_t sensor, bool clockwise,
    struct zmk_behavior_binding *triggered, uint32_t *tap_ms);

/* Read-only views of the already existing state. */
enum zmk_transport corne_preferred_transport(void);
bool corne_split_peer_connected(void);

/* Scoped V21 reset: private UI labels only, not Bluetooth bonds. */
int corne_v21_ble_labels_reset(void);
