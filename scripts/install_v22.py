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
def factory_commit_hook(s):
    if 'corne_factory_before_settings_commit' in s:raise RuntimeError('V22 factory hook already installed')
    # Zephyr 3.5 settings_store.c: ordinary full load already has the
    # settings_lock held here. The app hook reads the loaded record.
    s=once(s,'int settings_load(void)',
        'extern void corne_factory_before_settings_commit(void);\n\nint settings_load(void)')
    return once(s,'\trc = settings_commit_subtree(subtree);',
        '\tif (subtree == NULL) {\n'
        '\t\tcorne_factory_before_settings_commit();\n'
        '\t}\n'
        '\trc = settings_commit_subtree(subtree);')

def stable_runtime_ids(s):
    if 'corne_runtime_fixed_id' in s:raise RuntimeError('V22 ID hook already installed')
    # Stock ZMK saves every previously unknown behavior ID at boot.
    # Reserve a deterministic ID only for the new corneht0..31 devices.
    # Honor any existing loaded ID and avoid collisions; all other
    # behaviors retain the normal settings-table allocator.
    helper="""#define CORNE_RHT_ID_BASE 0xf100u
#define CORNE_RHT_ID_COUNT 32u
static zmk_behavior_local_id_t corne_runtime_fixed_id(const char *name) {
    static const char prefix[] = "corneht";
    if (!name || strncmp(name, prefix, sizeof(prefix)-1)) return 0;
    const char *p = name + sizeof(prefix)-1;
    if (*p < '0' || *p > '9') return 0;
    unsigned slot = (unsigned)(*p++ - '0');
    if (*p) {
        if (!slot || *p < '0' || *p > '9') return 0;
        slot = slot * 10u + (unsigned)(*p++ - '0');
    }
    if (*p || slot >= CORNE_RHT_ID_COUNT) return 0;
    return (zmk_behavior_local_id_t)(CORNE_RHT_ID_BASE + slot);
}

"""
    s=once(s,'static int behavior_handle_commit(void) {',
        helper+'static int behavior_handle_commit(void) {')
    return once(s,'        item->local_id = ++largest_local_id;',
        """        zmk_behavior_local_id_t fixed = corne_runtime_fixed_id(item->device->name);
        if (fixed) {
            bool taken = false;
            STRUCT_SECTION_FOREACH(zmk_behavior_local_id_map, other) {
                if (other->local_id == fixed) {
                    taken = true;
                    break;
                }
            }
            if (!taken) {
                item->local_id = fixed;
                continue; /* stable across boots; no new flash record */
            }
        }
        /* Never allocate a normal sequential ID from the reserved range. */
        if (largest_local_id >= CORNE_RHT_ID_BASE - 1u &&
            largest_local_id < CORNE_RHT_ID_BASE + CORNE_RHT_ID_COUNT - 1u) {
            largest_local_id = CORNE_RHT_ID_BASE + CORNE_RHT_ID_COUNT - 1u;
        }
        if (largest_local_id >= UINT16_MAX - 1u) {
            /* Invalid/full stored ID namespace: never wrap to zero. */
            continue;
        }
        item->local_id = ++largest_local_id;""")

def extend_v22_plan(base,role,edits,cm):
    src=base/'zmk/app/src'
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,s):edits[p]=s.encode() if isinstance(s,str) else s
    def copy(n,p):
        if p in edits or p.exists():raise RuntimeError('V22 unexpected existing file '+str(p))
        put(p,(SRC/n).read_bytes())
    copy('corne_v22.h',src/'corne_v22.h')
    copy('resources.c',src/'corne_resources.c')
    # The normal main.c and ble.c startup is preserved. A single callback
    # at the existing full settings commit replaces the extra NVS scan.
    p=base/'zephyr/subsys/settings/src/settings_store.c'
    put(p,factory_commit_hook(read(p)))
    if role=='left':
        p=src/'behavior.c'
        put(p,stable_runtime_ids(read(p)))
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
