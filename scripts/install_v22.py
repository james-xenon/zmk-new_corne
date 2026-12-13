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
def restore_startup_order(s):
    return once(s,'    settings_subsys_init();\n    settings_load();',
                '    if (!settings_subsys_init()) {\n'
                '        corne_factory_before_settings_load();\n'
                '    }\n'
                '    settings_load();')

def ble_startup_retry(s):
    # Pinned ZMK v0.3.0: zmk_ble_ready ignores an error from the initial
    # update_advertising(). Retry only failures, no continuous radio task.
    old="""static void zmk_ble_ready(int err) {
    LOG_DBG("ready? %d", err);
    if (err) {
        LOG_ERR("Bluetooth init failed (err %d)", err);
        return;
    }

    update_advertising();
}"""
    new="""static unsigned corne_adv_retries;
static void corne_adv_retry(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(corne_adv_retry_work, corne_adv_retry);
static void corne_adv_retry(struct k_work *work) {
    ARG_UNUSED(work);
    if (update_advertising() && corne_adv_retries) {
        corne_adv_retries--;
        if (corne_adv_retries) {
            k_work_reschedule(&corne_adv_retry_work, K_MSEC(500));
        }
    }
}

static void zmk_ble_ready(int err) {
    LOG_DBG("ready? %d", err);
    if (err) {
        LOG_ERR("Bluetooth init failed (err %d)", err);
        return;
    }

    /* A corrupt active-profile index must not access profiles out of bounds.
     * Valid profile addresses and existing bonds are left untouched. */
    if (active_profile >= ZMK_BLE_PROFILE_COUNT) {
        active_profile = 0;
    }
    if (update_advertising()) {
        corne_adv_retries = 4;
        k_work_reschedule(&corne_adv_retry_work, K_MSEC(500));
    }
}"""
    return once(s,old,new)

def extend_v22_plan(base,role,edits,cm):
    src=base/'zmk/app/src'
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,s):edits[p]=s.encode() if isinstance(s,str) else s
    def copy(n,p):
        if p in edits or p.exists():raise RuntimeError('V22 unexpected existing file '+str(p))
        put(p,(SRC/n).read_bytes())
    copy('corne_v22.h',src/'corne_v22.h')
    copy('resources.c',src/'corne_resources.c')
    # Preserve the normal settings initialization order on both halves.
    p=src/'main.c'
    put(p,restore_startup_order(read(p)))
    if role=='left':
        p=src/'ble.c'
        put(p,ble_startup_retry(read(p)))
    p=src/'behaviors/behavior_rgb_underglow.c'
    s=once(read(p),'#include "../corne_final_api.h"','#include "../corne_final_api.h"\n#include "../corne_v22.h"')
    s=once(s,'    if (binding->param1 == CORNE_V21_POLICY_TAG) {','''    if ((binding->param1&0xffff0000u)==CORNE_FLASH_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if(!corne_activity_remote_allowed())return -EBUSY;
        return corne_flash_remote((binding->param1>>4)&7u,binding->param1&15u,(binding->param1>>7)&511u,(int32_t)binding->param2);
    }
    if (binding->param1 == CORNE_V21_POLICY_TAG) {''')
    put(p,s)
    widget=base/'zmk-ws2812-driver/src/widget.c'
    put(widget,flash_widget(read(widget)))
    copy('flash_profiles.inc',widget.parent/'corne_flash_profiles.inc')
    copy('corne_v22.h',widget.parent/'corne_v22.h')
    return cm+'target_sources(app PRIVATE src/corne_resources.c)\n'
