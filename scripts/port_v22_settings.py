#!/usr/bin/env python3
"""Validate persisted settings before indexing live arrays in ZMK v0.3.0.
Exact anchors checked against actual V22 build audit sources.
No changes to radio timing, settings formats, or boot sequencing.
"""

KEYMAP_REPLACEMENTS = [
    ('static int keymap_handle_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {',
     '/* CORNE_V22_SETTINGS_GUARD */\nstatic int keymap_handle_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {'),
    ("        zmk_keymap_layer_id_t layer = strtoul(next, &endptr, 10);\n\n        if (*endptr != '\\0') {",
     "        unsigned long layer = strtoul(next, &endptr, 10);\n\n        if (*next < '0' || *next > '9' || *endptr != '\\0') {"),
    ('        if (layer >= ZMK_KEYMAP_LAYERS_LEN) {\n            LOG_WRN("Found layer name for invalid layer ID %d", layer);\n        }\n\n        int ret = read_cb(cb_arg, zmk_keymap_layer_names[layer],\n                          MIN(len, CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN - 1));\n        if (ret <= 0) {\n            LOG_ERR("Failed to handle keymap layer name from settings (err %d)", ret);\n            return ret;\n        }\n\n        zmk_keymap_layer_names[layer][ret] = 0;',
     '        if (layer >= ZMK_KEYMAP_LAYERS_LEN) {\n            LOG_WRN("Ignoring saved name for invalid layer ID %lu", layer);\n            return -EINVAL;\n        }\n\n        char saved_name[CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN] = {0};\n        size_t count = MIN(len, sizeof(saved_name) - 1);\n        int ret = read_cb(cb_arg, saved_name, count);\n        if (ret < 0 || (size_t)ret != count) {\n            return ret < 0 ? ret : -EINVAL;\n        }\n        saved_name[count] = \'\\0\';\n        memcpy(zmk_keymap_layer_names[layer], saved_name, sizeof(saved_name));'),
    ("        uint8_t layer = strtoul(next, &endptr, 10);\n        if (*endptr != '/') {",
     "        unsigned long layer = strtoul(next, &endptr, 10);\n        if (*next < '0' || *next > '9' || *endptr != '/') {"),
    ("        uint8_t key_position = strtoul(endptr + 1, &endptr, 10);\n\n        if (*endptr != '\\0') {",
     "        const char *position_text = endptr + 1;\n        unsigned long key_position = strtoul(position_text, &endptr, 10);\n\n        if (*position_text < '0' || *position_text > '9' || *endptr != '\\0') {"),
    ('LOG_WRN("Layer %d is larger than max of %d", layer, ZMK_KEYMAP_LAYERS_LEN);',
     'LOG_WRN("Layer %lu is larger than max of %d", layer, ZMK_KEYMAP_LAYERS_LEN);'),
    ('LOG_WRN("Key position %d is larger than max of %d", key_position, ZMK_KEYMAP_LEN);',
     'LOG_WRN("Key position %lu is larger than max of %d", key_position, ZMK_KEYMAP_LEN);'),
    ('        if (len > sizeof(struct zmk_behavior_binding_setting)) {',
     '        if (len != sizeof(struct zmk_behavior_binding_setting) &&\n            len != sizeof(struct zmk_behavior_binding_setting) - sizeof(uint32_t) &&\n            len != sizeof(struct zmk_behavior_binding_setting) - 2 * sizeof(uint32_t)) {'),
    ('        int err = read_cb(cb_arg, &binding_setting, len);\n        if (err <= 0) {\n            LOG_ERR("Failed to handle keymap binding from settings (err %d)", err);\n            return err;\n        }',
     '        int err = read_cb(cb_arg, &binding_setting, len);\n        if (err < 0 || (size_t)err != len) {\n            return err < 0 ? err : -EINVAL;\n        }'),
    ('        int err =\n            read_cb(cb_arg, settings_layer_orders, MIN(len, ARRAY_SIZE(settings_layer_orders)));\n        if (err <= 0) {\n            LOG_ERR("Failed to handle keymap layer orders from settings (err %d)", err);\n            return err;\n        }\n\n        LOG_HEXDUMP_DBG(settings_layer_orders, ARRAY_SIZE(settings_layer_orders),\n                        "Settings Layer Order");\n\n        memcpy(keymap_layer_orders, settings_layer_orders,\n               MIN(len, ARRAY_SIZE(settings_layer_orders)));',
     '        /* Validate a candidate before changing the live ordering. */\n        uint8_t saved_order[ZMK_KEYMAP_LAYERS_LEN];\n        memcpy(saved_order, keymap_layer_orders, sizeof(saved_order));\n        size_t count = MIN(len, sizeof(saved_order));\n        if (count == 0) {\n            return -EINVAL;\n        }\n        int err = read_cb(cb_arg, saved_order, count);\n        if (err < 0 || (size_t)err != count) {\n            return err < 0 ? err : -EINVAL;\n        }\n        bool ended = false;\n        for (size_t i = 0; i < ARRAY_SIZE(saved_order); i++) {\n            uint8_t id = saved_order[i];\n            if (id == ZMK_KEYMAP_LAYER_ID_INVAL) {\n                ended = true;\n                continue;\n            }\n            if (ended || id >= ZMK_KEYMAP_LAYERS_LEN) {\n                return -EINVAL;\n            }\n            for (size_t j = 0; j < i; j++) {\n                if (saved_order[j] == id) {\n                    return -EINVAL;\n                }\n            }\n        }\n        if (saved_order[0] == ZMK_KEYMAP_LAYER_ID_INVAL) {\n            return -EINVAL;\n        }\n        memcpy(settings_layer_orders, saved_order, sizeof(saved_order));\n        memcpy(keymap_layer_orders, saved_order, sizeof(saved_order));'),
]

BLE_REPLACEMENTS = [
    ('static int ble_profiles_handle_set(const char *name, size_t len, settings_read_cb read_cb,',
     '/* CORNE_V22_BLE_SETTINGS_GUARD */\nstatic int ble_profiles_handle_set(const char *name, size_t len, settings_read_cb read_cb,'),
    ("        uint8_t idx = strtoul(next, &endptr, 10);\n        if (*endptr != '\\0') {",
     "        unsigned long idx = strtoul(next, &endptr, 10);\n        if (*next < '0' || *next > '9' || *endptr != '\\0') {"),
    ('LOG_WRN("Profile address for index %d is larger than max of %d", idx,',
     'LOG_WRN("Profile address for index %lu is larger than max of %d", idx,'),
    ('        int err = read_cb(cb_arg, &profiles[idx], sizeof(struct zmk_ble_profile));\n        if (err <= 0) {\n            LOG_ERR("Failed to handle profile address from settings (err %d)", err);\n            return err;\n        }',
     '        struct zmk_ble_profile saved = {0};\n        int err = read_cb(cb_arg, &saved, sizeof(saved));\n        if (err < 0 || (size_t)err != sizeof(saved)) {\n            return err < 0 ? err : -EINVAL;\n        }\n        profiles[idx] = saved;'),
    ('LOG_DBG("Loaded %s address for profile %d", addr_str, idx);',
     'LOG_DBG("Loaded %s address for profile %lu", addr_str, idx);'),
    ('        int err = read_cb(cb_arg, &active_profile, sizeof(active_profile));\n        if (err <= 0) {\n            LOG_ERR("Failed to handle active profile from settings (err %d)", err);\n            return err;\n        }',
     '        uint8_t saved = 0;\n        int err = read_cb(cb_arg, &saved, sizeof(saved));\n        if (err < 0 || (size_t)err != sizeof(saved)) {\n            return err < 0 ? err : -EINVAL;\n        }\n        if (saved >= ZMK_BLE_PROFILE_COUNT) {\n            return -EINVAL;\n        }\n        active_profile = saved;'),
    ('        int i = atoi(next);\n        if (i < 0 || i >= ZMK_SPLIT_BLE_PERIPHERAL_COUNT) {\n            LOG_ERR("Failed to store peripheral address in memory");\n        } else {\n            int err = read_cb(cb_arg, &peripheral_addrs[i], sizeof(bt_addr_le_t));\n            if (err <= 0) {\n                LOG_ERR("Failed to handle peripheral address from settings (err %d)", err);\n                return err;\n            }\n        }',
     "        char *endptr;\n        unsigned long i = strtoul(next, &endptr, 10);\n        if (*next < '0' || *next > '9' || *endptr != '\\0' ||\n            i >= ZMK_SPLIT_BLE_PERIPHERAL_COUNT) {\n            return -EINVAL;\n        }\n        bt_addr_le_t saved = {0};\n        int err = read_cb(cb_arg, &saved, sizeof(saved));\n        if (err < 0 || (size_t)err != sizeof(saved)) {\n            return err < 0 ? err : -EINVAL;\n        }\n        peripheral_addrs[i] = saved;"),
]

def apply(s, replacements, marker, begin, end):
    if marker in s:
        raise RuntimeError("V22 settings guard already applied: "+marker)
    start=s.index(begin)
    stop=s.index(end,start)
    code=s[start:stop]
    for old,new in replacements:
        if code.count(old)!=1:
            raise RuntimeError("V22 settings guard unexpected anchor: "+old[:100])
        code=code.replace(old,new,1)
    return s[:start]+code+s[stop:]

def guard_keymap(s):
    return apply(s, KEYMAP_REPLACEMENTS, "CORNE_V22_SETTINGS_GUARD",
                 "static int keymap_handle_set(", "static int keymap_handle_commit(")

def guard_ble(s):
    return apply(s, BLE_REPLACEMENTS, "CORNE_V22_BLE_SETTINGS_GUARD",
                 "static int ble_profiles_handle_set(", "static int zmk_ble_complete_startup(void);")
