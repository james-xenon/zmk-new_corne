"""V39.1: select only a Runtime Combo belonging to the current layer.

The candidate scan already checks the layer. The final scan used to omit it,
so a different slot with identical positions could win. Do not modify the
static engine, prior-idle clock, timeouts, deferred-combo or release logic.
"""
from pathlib import Path

OLD='''        if (read_enabled_combo(i, combo) < 0 || combo->key_position_len != pending_count ||
            !combo_matches_pending(combo, global, pending_keys[pending_count - 1].data.timestamp)) {'''
NEW='''        if (read_enabled_combo(i, combo) < 0 || combo->key_position_len != pending_count ||
            !combo_active_on_layer(combo, zmk_keymap_highest_layer_active()) ||
            !combo_matches_pending(combo, global, pending_keys[pending_count - 1].data.timestamp)) {'''

def patch_runtime(source):
    if source.count(OLD)!=1:
        raise RuntimeError('V39.1: unexpected pinned Runtime Combo completion scan')
    return source.replace(OLD,NEW,1)

def extend_combo_plan(base,role,edits):
    if role!='left':return
    p=base/'modules/zmk-feature-runtime-combo/src/runtime_combo/runtime_combo.c'
    # The V30 installer has already verified the pinned module's SHA256.
    if p not in edits:raise RuntimeError('V39.1: missing verified V30 Runtime Combo source')
    edits[p]=patch_runtime(edits[p].decode()).encode()
