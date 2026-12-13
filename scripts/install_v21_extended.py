#!/usr/bin/env python3
"""Strict source port for the pinned ZMK 0.3.0. No periodic work added."""
import re
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
EXT=ROOT/'dya/v21/extended'

def once(s,a,b):
    if s.count(a)!=1: raise RuntimeError('V21.3 unexpected anchor: '+a[:100])
    return s.replace(a,b,1)

def hook(s,name):
    pattern=r'(static int '+name+r'\([^;{}]*?\)\s*\{)'
    s,n=re.subn(pattern,r'\1\n    corne_static_note_input();',s)
    if n!=1: raise RuntimeError('V21.3 missing binding hook '+name)
    return s

def extend_macro(s):
    s=once(s,'#include <zmk/keymap.h>','#include <zmk/keymap.h>\n#include "corne_static_api.h"')
    for name in ('on_macro_binding_pressed','on_macro_binding_released'): s=hook(s,name)
    return once(s,'DT_FOREACH_STATUS_OKAY(zmk_behavior_macro_two_param, MACRO_INST)','DT_FOREACH_STATUS_OKAY(zmk_behavior_macro_two_param, MACRO_INST)\n#include "corne_static_macro.inc"')

def extend_dance(s):
    s=once(s,'#define DT_DRV_COMPAT zmk_behavior_tap_dance','#define DT_DRV_COMPAT zmk_behavior_tap_dance\n#include "corne_static_api.h"')
    for name in ('on_tap_dance_binding_pressed','on_tap_dance_binding_released'):s=hook(s,name)
    return once(s,'DT_INST_FOREACH_STATUS_OKAY(KP_INST)','DT_INST_FOREACH_STATUS_OKAY(KP_INST)\n#include "corne_static_dance.inc"')

def extend_combo(s):
    s=once(s,'#include <zmk/keymap.h>','#include <zmk/keymap.h>\n#include "corne_static_api.h"')
    s=once(s,'struct combo_cfg {','struct combo_cfg {\n    const char *corne_name;')
    s,n=re.subn(r'(?m)^(\s*)\.timeout_ms = DT_PROP\(n, timeout_ms\),[^\n]*\\$',lambda m:m[1]+'.corne_name = DT_NODE_FULL_NAME(n), \\\n'+m[0],s)
    if n!=1: raise RuntimeError('V21.3 missing combo initializer')
    s=once(s,'static const struct combo_cfg combos[]','static struct combo_cfg combos[]')
    s=once(s,'int behavior_combo_listener(const zmk_event_t *eh) {','int behavior_combo_listener(const zmk_event_t *eh) {\n    if (as_zmk_position_state_changed(eh) != NULL) corne_static_note_input();')
    return once(s,'SYS_INIT(combo_init, APPLICATION, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);','SYS_INIT(combo_init, APPLICATION, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);\n#include "corne_static_combo.inc"')

def extend_pointer(s):
    s=once(s,'uint8_t acceleration_exponent;','uint8_t acceleration_exponent;\n    uint16_t corne_scale_percent;')
    s=once(s,'#if CONFIG_MINIMAL_LIBC','#include "corne_pointer.inc"\n#if CONFIG_MINIMAL_LIBC')
    s=once(s,'    uint8_t accel_exp = get_acceleration_exponent(config, code);','    if (config->corne_scale_percent && config->corne_scale_percent != 100)\n        max_speed *= config->corne_scale_percent / 100.0f;\n    uint8_t accel_exp = get_acceleration_exponent(config, code);')
    return once(s,'    const struct behavior_input_two_axis_config *cfg = dev->config;\n\n    uint64_t timestamp', '    struct behavior_input_two_axis_config corne_copy;\n    const struct behavior_input_two_axis_config *cfg = pointer_snapshot(dev, &corne_copy);\n\n    uint64_t timestamp')

def extend_widget(s):
    s=once(s,'/* Take the mutex; if a blink is running, cut it short instead of sitting', '#include "corne_widget_style.inc"\n\n/* Take the mutex; if a blink is running, cut it short instead of sitting')
    s=once(s,'buffer_range(persistent_layers[i].color,','buffer_range(corne_style_color(persistent_layers[i].layer,persistent_layers[i].color),')
    for name,body in [('make_layer_request(bool enabled)','return corne_style_request(enabled ? INDICATOR_KIND_LAYER_ON : INDICATOR_KIND_LAYER_OFF,enabled?4:5);'),('make_manual_layer_request(void)','return corne_style_request(INDICATOR_KIND_MANUAL_LAYER,6);')]:
        a='static struct indicator_request '+name+' {'
        start=s.index(a)+len(a);end=s.index('\n}',start)
        s=s[:start]+'\n    '+body+s[end:]
    s=once(s,'indicate_manual_layer_with_color(CONFIG_WS2812_WIDGET_LAYER_COLOR_MANUAL);','indicate_manual_layer_with_color(corne_style_manual_color(false));')
    s=once(s,'indicate_manual_layer_with_color(WS2812_WIDGET_LAYER_COLOR_MANUAL_ORANGE);','indicate_manual_layer_with_color(corne_style_manual_color(true));')
    return s+'\n#include "corne_widget_policy.inc"\n'

def extend_plan(base,role,edits,cm):
    src=base/'zmk/app/src'; bh=src/'behaviors'
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,s):edits[p]=s.encode() if isinstance(s,str) else s
    def copy(a,b):
        if b.exists() or b in edits:raise RuntimeError('V21.3 unexpected file '+str(b))
        put(b,(EXT/a).read_bytes())
    widget=base/'zmk-ws2812-driver/src/widget.c'
    put(widget,extend_widget(read(widget)))
    copy('widget_style.inc',widget.parent/'corne_widget_style.inc')
    copy('widget_policy.inc',widget.parent/'corne_widget_policy.inc')
    scan=base/'zmk/app/module/drivers/kscan/kscan_gpio_matrix.c'
    s=read(scan);a='            zmk_debounce_update(&data->matrix_state[index], active, config->debounce_scan_period_ms,'
    s=once(s,a,'            corne_raw_sample(index,active,zmk_debounce_is_pressed(&data->matrix_state[index]));\n'+a)
    put(scan,'#include <stdbool.h>\nextern void corne_raw_sample(unsigned i,bool active,bool debounced);\n'+s)
    copy('raw_matrix.c',src/'corne_raw_matrix.c')
    copy('peer.c',src/'corne_peer.c')
    copy('stack.c',src/'corne_stack.c')
    cm+='target_sources(app PRIVATE src/corne_raw_matrix.c src/corne_peer.c src/corne_stack.c)\n'
    if role=='left':
        for name,fn in [('behavior_macro.c',extend_macro),('behavior_tap_dance.c',extend_dance),('behavior_input_two_axis.c',extend_pointer)]:
            p=bh/name;put(p,fn(read(p)))
        p=src/'combo.c';put(p,extend_combo(read(p)))
        p=src/'main.c';s=once(read(p),'#include <zephyr/settings/settings.h>','#include <zephyr/settings/settings.h>\n#include "corne_static_api.h"')
        put(p,once(s,'    settings_load();','    settings_load();\n    corne_static_boot_apply();'))
        p=src/'keymap.c';s=once(read(p),'#include "corne_v21.h"','#include "corne_v21.h"\n#include "corne_static_api.h"')
        put(p,once(s,'    corne_v21_diag_event(position,pressed);','    corne_static_note_input();\n    corne_v21_diag_event(position,pressed);'))
        for a,b in [('static_api.h',src/'corne_static_api.h'),('static_api.h',bh/'corne_static_api.h'),('static_records.c',src/'corne_static_records.c'),('static_macro.inc',bh/'corne_static_macro.inc'),('static_dance.inc',bh/'corne_static_dance.inc'),('static_combo.inc',src/'corne_static_combo.inc'),('pointer.inc',bh/'corne_pointer.inc'),('extended_api.h',src/'corne_extended_api.h')]:copy(a,b)
        cm+='target_sources(app PRIVATE src/corne_static_records.c)\n'
    return cm
