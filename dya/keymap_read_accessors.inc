
/* CORNE_DYA_READ_ONLY_ACCESSORS_V16: use the same position mapping as the
 * existing ZMK getters/setter; expose actual pending bits, not guessed state.
 * This code is installed only in the DYA central candidate. */
static int corne_dya_storage_position(zmk_keymap_layer_id_t layer_id, uint16_t binding_idx) {
    if (layer_id >= ZMK_KEYMAP_LAYERS_LEN || binding_idx >= ZMK_KEYMAP_LEN) {
        return -EINVAL;
    }
    const uint32_t *pos_map = NULL;
    int ret = zmk_physical_layouts_get_selected_to_stock_position_map(&pos_map);
    if (ret < 0) {
        return ret;
    }
    if (!pos_map || binding_idx >= ret || pos_map[binding_idx] >= ZMK_KEYMAP_LEN) {
        return -EINVAL;
    }
    return (int)pos_map[binding_idx];
}

int zmk_keymap_layer_binding_at_idx_is_pending(zmk_keymap_layer_id_t layer_id,
                                               uint16_t binding_idx) {
    int pos = corne_dya_storage_position(layer_id, binding_idx);
    if (pos < 0) {
        return pos;
    }
    return (zmk_keymap_layer_pending_changes[layer_id][pos / 8] >> (pos % 8)) & 1;
}

const struct zmk_behavior_binding *
zmk_stock_keymap_get_layer_binding_at_idx(zmk_keymap_layer_id_t layer_id, uint16_t binding_idx) {
    int pos = corne_dya_storage_position(layer_id, binding_idx);
    return pos < 0 ? NULL : &zmk_stock_keymap[layer_id][pos];
}
