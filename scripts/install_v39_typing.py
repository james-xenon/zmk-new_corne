"""V39 typing guard for the two confirmed physical pairs on base layer 0."""
from pathlib import Path
GUARD = '    /* V39: protect Russian typing on layer 0, even with saved combo masks. */\n    if (layer == 0 && combo->key_position_len == 2) {\n        int a=combo->key_positions[0], b=combo->key_positions[1];\n        if (a>b) {int t=a;a=b;b=t;}\n        if ((a==3 && b==4) || (a==16 && b==17)) return false;\n    }\n'
def once(s,a,b):
    if s.count(a)!=1: raise RuntimeError("V39 combo anchor mismatch: "+a[:100])
    return s.replace(a,b,1)
def guard_static(s):
    a="static bool combo_active_on_layer(const struct combo_cfg *combo, uint8_t layer) {\n"
    return once(s,a,a+GUARD)
def guard_runtime(s):
    a="static bool combo_active_on_layer(const struct zmk_runtime_combo_config *combo, uint8_t layer) {\n"
    s=once(s,a,a+GUARD)
    a="static bool combo_matches_pending(const struct zmk_runtime_combo_config *combo,"
    s=once(s,a,"static bool is_quick_tap(const struct zmk_runtime_combo_config *combo,\n                         const struct zmk_runtime_combo_global_settings *global, int64_t timestamp);\n\n"+a)
    a="    if (!combo->enabled || pending_count == 0) {"
    s=once(s,a,"    if (!combo->enabled || pending_count == 0 ||\n        !combo_active_on_layer(combo, zmk_keymap_highest_layer_active()) ||\n        is_quick_tap(combo, global, pending_keys[0].data.timestamp)) {")
    a="is_quick_tap(&combo, &global, timestamp)) {"
    s=once(s,a,"is_quick_tap(&combo, &global, pending_count ? pending_keys[0].data.timestamp : timestamp)) {")
    a="is_quick_tap(&combo, global, timestamp)) {"
    s=once(s,a,"is_quick_tap(&combo, global, pending_count ? pending_keys[0].data.timestamp : timestamp)) {")
    a="    if (runtime_combo_cache_read(combo_idx, &combo) < 0 || combo.key_position_len > pending_count) {"
    s=once(s,a,"    if (read_enabled_combo(combo_idx, &combo) < 0 || combo.key_position_len > pending_count ||\n        !combo_active_on_layer(&combo, zmk_keymap_highest_layer_active())) {")
    return s
def extend_typing_plan(base,role,edits):
    if role!="left":return
    p=base/"zmk/app/src/combo.c"
    edits[p]=guard_static(edits[p].decode()).encode()
    p=base/"modules/zmk-feature-runtime-combo/src/runtime_combo/runtime_combo.c"
    edits[p]=guard_runtime((edits[p] if p in edits else p.read_bytes()).decode()).encode()
