#!/usr/bin/env python3
"""Add V22 resources, independent profiles and remote RGB support.
All anchors match the pinned V21.5 pipeline; refuse unknown layouts."""
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21/v22'
def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError('V22 unexpected anchor: '+a[:100])
    return s.replace(a,b,1)
def flash_widget(s):
    s=once(s,'#include "corne_widget_style.inc"','#include "corne_widget_style.inc"\n#include "corne_flash_profiles.inc"')
    s=once(s,'static bool critical_warning_allowed(void) {','''static bool corne_low_battery_enabled(void);
static int32_t corne_low_battery_threshold(void);
static bool critical_warning_allowed(void) {
    if(!corne_low_battery_enabled())return false;''')
    s=once(s,'pct <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL &&','pct <= corne_low_battery_threshold() &&')
    s=once(s,'static void enqueue_indicator(struct indicator_request request, bool periodic) {','static void enqueue_indicator(struct indicator_request request, bool periodic) {\n    if(!request.repeat_count)return;')
    s=once(s,'return corne_style_request(enabled ? INDICATOR_KIND_LAYER_ON : INDICATOR_KIND_LAYER_OFF,enabled?4:5);','return corne_flash_apply(enabled?0:1,corne_style_request(enabled ? INDICATOR_KIND_LAYER_ON : INDICATOR_KIND_LAYER_OFF,enabled?4:5));')
    s=once(s,'static void indicate_manual_layer_with_color(uint32_t color_hex) {','static void indicate_manual_layer_with_color(uint32_t color_hex,unsigned profile) {')
    s=once(s,'enqueue_indicator(make_manual_layer_request_with_color(color_hex), false);','enqueue_indicator(corne_flash_apply(profile,make_manual_layer_request_with_color(color_hex)), false);')
    for flag,i in [('false',2),('true',3)]:
        s=once(s,f'indicate_manual_layer_with_color(corne_style_manual_color({flag}));',f'indicate_manual_layer_with_color(corne_style_manual_color({flag}),{i});')
    s=once(s,'static bool battery_reminder_needed(void) {','static bool battery_reminder_needed(void) {\n    if(!corne_low_battery_reminder_enabled())return false;')
    s=once(s,'static void refresh_battery_reminder(void) {\n',"""static void reschedule_battery_reminder(void) {
    /* Only an explicit policy write replaces the current deadline. */
    if(battery_reminder_needed())
        k_work_reschedule(&battery_reminder_work,K_MSEC(corne_low_battery_interval()));
    else k_work_cancel_delayable(&battery_reminder_work);
}
static void refresh_battery_reminder(void) {\n""")
    s=once(s,"static void refresh_battery_reminder(void) {}", "static void refresh_battery_reminder(void) {}\nstatic void reschedule_battery_reminder(void) {}")
    s=once(s,'return battery_level <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL;','return battery_level <= corne_low_battery_threshold();')
    if s.count('K_MSEC(CONFIG_WS2812_WIDGET_BATTERY_REMINDER_INTERVAL_MS)')!=2:raise RuntimeError('V22 reminder anchor')
    s=s.replace('K_MSEC(CONFIG_WS2812_WIDGET_BATTERY_REMINDER_INTERVAL_MS)','K_MSEC(corne_low_battery_interval())')
    s=once(s,'if (ev->state_of_charge <= CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL &&','if (corne_low_battery_enabled() && ev->state_of_charge <= corne_low_battery_threshold() &&')
    for marker,i in [('CONFIG_WS2812_WIDGET_BATTERY_REMINDER_COLOR',5),('CONFIG_WS2812_WIDGET_BATTERY_COLOR_CRITICAL',4)]:
        # Find only the existing critical/reminder request, not color bands.
        end=s.index('INDICATOR_KIND_BATTERY_CRITICAL),',s.index('static void battery_reminder_work_cb(struct k_work *work) {') if i==5 else s.index('static int battery_listener_cb('))
        start=s.rindex('enqueue_indicator(make_battery_request(',0,end)
        snippet=s[start:end+len('INDICATOR_KIND_BATTERY_CRITICAL),')]
        if marker not in snippet:raise RuntimeError('V22 wrong battery request')
        s=s[:start]+snippet.replace('enqueue_indicator(make_battery_request(',f'enqueue_indicator(corne_flash_apply({i},make_battery_request(').replace('INDICATOR_KIND_BATTERY_CRITICAL),','INDICATOR_KIND_BATTERY_CRITICAL)),')+s[start+len(snippet):]
    return s
def extend_v22_plan(base,role,edits,cm):
    src=base/'zmk/app/src'
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,s):edits[p]=s.encode() if isinstance(s,str) else s
    def copy(n,p):
        if p in edits or p.exists():raise RuntimeError('V22 unexpected existing file '+str(p))
        put(p,(SRC/n).read_bytes())
    copy('corne_v22.h',src/'corne_v22.h')
    copy('control_wire.h',src/'corne_control_wire.h')
    copy('resources.c',src/'corne_resources.c')
    # Validate stored indexes on the existing settings-load path only.
    if role=='left':
        from port_v22_settings import guard_keymap, guard_ble
        keymap=src/'keymap.c'
        ble=src/'ble.c'
        put(keymap,guard_keymap(read(keymap)))
        put(ble,guard_ble(read(ble)))
    p=src/'behaviors/behavior_rgb_underglow.c'
    s=once(read(p),'#include "../corne_final_api.h"','#include "../corne_final_api.h"\n#include "../corne_v22.h"')
    s=once(s,'    if (binding->param1 == CORNE_V21_POLICY_TAG) {','''    if ((binding->param1&0xffff0000u)==CORNE_FLASH_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if(!corne_activity_remote_allowed())return -EBUSY;
        return -ENOTSUP; /* V24 requires a complete acknowledged record. */
    }
    if (binding->param1 == CORNE_V21_POLICY_TAG) {''')
    put(p,s)
    widget=base/'zmk-ws2812-driver/src/widget.c'
    put(widget,flash_widget(read(widget)))
    copy('flash_profiles.inc',widget.parent/'corne_flash_profiles.inc')
    copy('corne_v22.h',widget.parent/'corne_v22.h')
    return cm+'target_sources(app PRIVATE src/corne_resources.c)\n'
