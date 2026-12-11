#!/usr/bin/env python3
"""Corne V11: pinned split reliability, manual-sleep delivery and #3522."""
import hashlib
from pathlib import Path
import sys

def digest(data):
    return hashlib.sha256(data).hexdigest()

def normalize(data):
    return data.replace(b"\r\n", b"\n")

def transform(data, edits):
    text = data.decode()
    for old, new in edits:
        if text.count(old) != 1:
            raise RuntimeError("Unexpected pinned split patch anchor")
        text = text.replace(old, new, 1)
    return text.encode()

CENTRAL_V9_SHA256 = 'edfc36aedeb98b26f88f9bee2e9663944bbcea04c9c260d450281b09ae10d6ae'
CENTRAL_V10_SHA256 = 'af9c4ef57b19d7c80f4a27ea51a6c0f55c7c29d666b4ba1f0549453854370ab4'
CENTRAL_V11_SHA256 = 'cbbdc01732a77d3fc0cbe7b50921805523d7c29e3c390867cfcc048b00d589c0'
HANDLER_UPSTREAM_SHA256 = 'ec39904d28420f5cfd72a6814d97d137e4ba03ca6d17be76cda91e9c14e61f28'
HANDLER_V11_SHA256 = 'ad919d49490e18077c49a37a0fe4aecca55ab4707a027815bd79cd18d92a3147'
SLEEP_ALL_UPSTREAM_SHA256 = 'abe9318872c1869cc38263b39aa131e93da565fb0204b7153c3db4b31b900baa'
SLEEP_ALL_V10_SHA256 = 'c483d8717bd3871293e07cc5596b12b0182bb5c2ecbecdb246d8b4526c0d6b04'
SLEEP_ALL_V11_SHA256 = '88991b2b0ac8924214732336477125b495117e0a184f311621b094eb0bfe0901'
SLEEP_ALL_V13_SHA256 = '5eece7dfcfbd51f319a800951e7854395c3087496de442cbca3d6f3447f4350f'
EDITS_V10 = [('#include <zephyr/sys/byteorder.h>', '#include <zephyr/sys/byteorder.h>\n#include <zephyr/sys/atomic.h>'), ('void split_central_split_run_callback(struct k_work *work) {', '#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)\n/* CORNE_SLEEP_TX_STATUS_V10: track acceptance by the local BLE stack,\n * not execution or System OFF on the peer. A single packed atomic prevents\n * a late queued result from completing a different manual request. */\nstatic atomic_t corne_sleep_tx_state;\nbool corne_split_sleep_begin(uint32_t ticket);\nint corne_split_sleep_status(uint32_t ticket);\nvoid corne_split_sleep_cancel(uint32_t ticket);\n\nbool corne_split_sleep_begin(uint32_t ticket) {\n    if (peripherals[0].state != PERIPHERAL_SLOT_STATE_CONNECTED) {\n        return false;\n    }\n    atomic_set(&corne_sleep_tx_state, (atomic_val_t)((ticket << 2) | 1U));\n    return true;\n}\n\nint corne_split_sleep_status(uint32_t ticket) {\n    uint32_t packed = (uint32_t)atomic_get(&corne_sleep_tx_state);\n    if ((packed >> 2) != ticket) {\n        return -1;\n    }\n    switch (packed & 3U) {\n    case 1: return 0; /* pending */\n    case 2: return 1; /* accepted by BLE host */\n    default: return -1;\n    }\n}\n\nstatic void corne_split_sleep_finish(uint32_t ticket, bool sent) {\n    if (ticket != 0) {\n        (void)atomic_cas(&corne_sleep_tx_state, (atomic_val_t)((ticket << 2) | 1U),\n                         (atomic_val_t)((ticket << 2) | (sent ? 2U : 3U)));\n    }\n}\n\nvoid corne_split_sleep_cancel(uint32_t ticket) {\n    corne_split_sleep_finish(ticket, false);\n}\n#endif\n\nvoid split_central_split_run_callback(struct k_work *work) {'), ('    while (k_msgq_get(&zmk_split_central_split_run_msgq, &payload_wrapper, K_NO_WAIT) == 0) {\n        if (peripherals[payload_wrapper.source].state != PERIPHERAL_SLOT_STATE_CONNECTED) {\n            LOG_ERR("Source not connected");\n            continue;\n        }', '    while (k_msgq_get(&zmk_split_central_split_run_msgq, &payload_wrapper, K_NO_WAIT) == 0) {\n#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)\n        uint32_t sleep_ticket = 0;\n        if (payload_wrapper.source == 0 &&\n            payload_wrapper.cmd.type == ZMK_SPLIT_TRANSPORT_CENTRAL_CMD_TYPE_INVOKE_BEHAVIOR &&\n            !payload_wrapper.cmd.data.invoke_behavior.state &&\n            strcmp(payload_wrapper.cmd.data.invoke_behavior.behavior_dev, "slpsrc") == 0) {\n            sleep_ticket = payload_wrapper.cmd.data.invoke_behavior.param2;\n            if (sleep_ticket != 0 && corne_split_sleep_status(sleep_ticket) != 0) {\n                continue; /* request timed out or was superseded */\n            }\n        }\n#endif\n        if (peripherals[payload_wrapper.source].state != PERIPHERAL_SLOT_STATE_CONNECTED) {\n            LOG_ERR("Source not connected");\n#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)\n            corne_split_sleep_finish(sleep_ticket, false);\n#endif\n            continue;\n        }'), ('            if (!peripherals[payload_wrapper.source].run_behavior_handle) {\n                LOG_ERR("Run behavior handle not found");\n                continue;\n            }', '            if (!peripherals[payload_wrapper.source].run_behavior_handle) {\n                LOG_ERR("Run behavior handle not found");\n#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)\n                corne_split_sleep_finish(sleep_ticket, false);\n#endif\n                continue;\n            }'), ('            if (err) {\n                LOG_ERR("Failed to write the behavior characteristic (err %d)", err);\n            }\n            break;', '#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)\n            corne_split_sleep_finish(sleep_ticket, err == 0);\n#endif\n            if (err) {\n                LOG_ERR("Failed to write the behavior characteristic (err %d)", err);\n            }\n            break;')]
EDITS_V11 = [('#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)\n    struct peripheral_event_wrapper ev = {\n        .source = peripheral_slot_index_for_conn(conn),\n        .event = {.type = ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT,\n                  .data = {.battery_event = {\n                               .level = 0,\n                           }}}};\n\n    k_msgq_put(&peripheral_event_msgq, &ev, K_NO_WAIT);\n    k_work_submit(&peripheral_event_work);\n    // struct zmk_peripheral_battery_state_changed ev = {\n    //     .source = peripheral_slot_index_for_conn(conn), .state_of_charge = 0};\n    // k_msgq_put(&peripheral_batt_lvl_msgq, &ev, K_NO_WAIT);\n    // k_work_submit(&peripheral_batt_lvl_work);\n#endif // IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)', '#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)\n    /* CORNE_SPLIT_BATTERY_SOURCE_V11: #3522. A host disconnect has no\n     * peripheral slot; never narrow a negative index into a uint8_t. */\n    int source = peripheral_slot_index_for_conn(conn);\n    if (source >= 0 && source < ZMK_SPLIT_BLE_PERIPHERAL_COUNT) {\n        struct peripheral_event_wrapper ev = {\n            .source = (uint8_t)source,\n            .event = {.type = ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT,\n                      .data = {.battery_event = {.level = 0}}}};\n        if (k_msgq_put(&peripheral_event_msgq, &ev, K_NO_WAIT) == 0) {\n            k_work_submit(&peripheral_event_work);\n        }\n    }\n#endif // IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)'), ('void corne_split_sleep_cancel(uint32_t ticket);\n\nbool corne_split_sleep_begin', 'void corne_split_sleep_cancel(uint32_t ticket);\nbool corne_split_sleep_peer_absent(void);\n\n/* CORNE_SLEEP_LINK_V11: no new BLE service. The existing slot is OPEN\n * after the stack has observed link loss, not just after queuing a write.\n * A connecting/reserved slot is not treated as an absent peripheral. */\nbool corne_split_sleep_peer_absent(void) {\n    return peripherals[0].state == PERIPHERAL_SLOT_STATE_OPEN;\n}\n\nbool corne_split_sleep_begin'), ('    while (k_msgq_get(&zmk_split_central_split_run_msgq, &payload_wrapper, K_NO_WAIT) == 0) {\n#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)', '    while (k_msgq_get(&zmk_split_central_split_run_msgq, &payload_wrapper, K_NO_WAIT) == 0) {\n        if (payload_wrapper.source >= ARRAY_SIZE(peripherals)) {\n            continue;\n        }\n#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)')]
EDITS_HANDLER = [('    case ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT: {\n        struct zmk_peripheral_battery_state_changed battery_ev = {', '    case ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT: {\n        /* CORNE_SPLIT_BATTERY_BOUNDS_V11: backport of the bounds check\n         * proposed in zmkfirmware/zmk#3556, for the pinned v0.3.0 source. */\n        if (source >= ARRAY_SIZE(peripheral_battery_levels)) {\n            return -EINVAL;\n        }\n        struct zmk_peripheral_battery_state_changed battery_ev = {')]

def main():
    zmk, widget = map(Path, sys.argv[1:3])
    central = zmk / "app/src/split/bluetooth/central.c"
    handler = zmk / "app/src/split/central.c"
    sleep_all = widget / "src/behavior_sleep_all.c"
    old_central = normalize(central.read_bytes())
    old_handler = normalize(handler.read_bytes())
    old_sleep = normalize(sleep_all.read_bytes())
    new_sleep = normalize(Path(__file__).with_name("behavior_sleep_all_v10.c").read_bytes())

    if digest(old_central) == CENTRAL_V9_SHA256:
        new_central = transform(old_central, EDITS_V10 + EDITS_V11)
    elif digest(old_central) == CENTRAL_V10_SHA256:
        new_central = transform(old_central, EDITS_V11)
    elif digest(old_central) == CENTRAL_V11_SHA256:
        new_central = old_central
    else:
        raise RuntimeError("Expected pinned V9/V10/V11 BLE central source")
    if digest(new_central) != CENTRAL_V11_SHA256:
        raise RuntimeError("Unexpected resulting BLE central source")
    if digest(old_handler) == HANDLER_UPSTREAM_SHA256:
        new_handler = transform(old_handler, EDITS_HANDLER)
    elif digest(old_handler) == HANDLER_V11_SHA256:
        new_handler = old_handler
    else:
        raise RuntimeError("Unexpected pinned split event handler")
    if digest(new_handler) != HANDLER_V11_SHA256:
        raise RuntimeError("Unexpected resulting split event handler")
    if digest(old_sleep) not in (SLEEP_ALL_UPSTREAM_SHA256, SLEEP_ALL_V10_SHA256, SLEEP_ALL_V11_SHA256, SLEEP_ALL_V13_SHA256):
        raise RuntimeError("Unexpected pinned sleep-all behavior")
    if digest(new_sleep) != SLEEP_ALL_V13_SHA256:
        raise RuntimeError("Unexpected V13 sleep-all replacement")

    # Validate every input before modifying any of these dependency files.
    originals = [(central, central.read_bytes()), (handler, handler.read_bytes()),
                 (sleep_all, sleep_all.read_bytes())]
    try:
        for path, data in ((central, new_central), (handler, new_handler), (sleep_all, new_sleep)):
            if normalize(path.read_bytes()) != data:
                path.write_bytes(data)
    except Exception:
        for path, data in originals:
            path.write_bytes(data)
        raise
    print("Corne V11 split reliability and battery bounds; V13 sleep-all verified.")

if __name__ == "__main__":
    main()
