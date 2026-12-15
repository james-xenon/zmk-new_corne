"""V28.2 layer flash assignments on existing GLOBAL layer-sync behavior."""
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21/v28'
def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError('V28.2 unexpected anchor: '+a[:100])
    return s.replace(a,b,1)
def patch_widget(s,role):
    # Both halves define the global profile invocation. Central owns routing.
    anchor='void ws2812_apply_layer_sync(bool enabled) {'
    s=once(s,anchor,'#include "corne_layer_flash.inc"\n#include "corne_layer_glow.inc"\n\n'+anchor)
    s=once(s,'static bool persistent_slot_active(',"""static atomic_t corne_glow_color;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static void corne_glow_schedule(void);
static void corne_glow_resync(void);
#else
static void corne_glow_disconnect(void);
#endif
static bool persistent_slot_active(""")
    s=once(s,'if (persistent_layer_cyan_enabled && any_persistent_layer_active())',
           'if (persistent_layer_cyan_enabled && (atomic_get(&corne_glow_color)||any_persistent_layer_active()))')
    s=once(s,'/* Persistent cyan layer color is independently switchable. */',
           'if(persistent_layer_cyan_enabled&&atomic_get(&corne_glow_color))buffer_fill(hex_to_rgb((uint32_t)atomic_get(&corne_glow_color)&0xffffffu));\n\t/* Persistent cyan layer color is independently switchable. */')
    s=once(s,'corne_right_apply_layer_snapshot(0);','corne_right_apply_layer_snapshot(0);\n        corne_glow_disconnect();')
    s=once(s,'int rc = corne_send_right_snapshot();','int rc = corne_send_right_snapshot();\n    corne_glow_resync();')
    s=once(s,'static int persistent_layer_listener_cb(const zmk_event_t *eh) {',
           'static int persistent_layer_listener_cb(const zmk_event_t *eh) {\n    corne_glow_schedule();')
    s=once(s,'initialized = true;', 'initialized = true;\n#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\n    corne_glow_schedule();\n#endif')
    s=once(s,'static bool layer_should_trigger(uint8_t layer) {',
           'static bool layer_should_trigger(uint8_t layer,bool state) {\n'
           '    unsigned route=corne_layer_flash_route(layer,state);\n'
           '    if(route!=CORNE_LAYER_FLASH_INHERIT)return corne_layer_flash_trigger(route,false);')
    s=once(s,'if (!layer_should_trigger(ev->layer)) {','if (!layer_should_trigger(ev->layer,ev->state)) {')
    s=once(s,'bool state = pending_layer_state;\n\tpending_layer_valid = false;',
           'bool state = pending_layer_state;\n\tpending_layer_valid = false;\n'
           '    unsigned route=corne_layer_flash_route(pending_layer,state);\n'
           '    if(route==CORNE_LAYER_FLASH_DISABLED)return;')
    s=once(s,'.param1 = state ? 1 : 0,','.param1 = corne_layer_flash_param(route,state),')
    s=once(s,'#include "corne_layer_glow.inc"','#include "corne_layer_glow.inc"\n#include "corne_event_flash.inc"')
    s=once(s,'static int key_activity_listener_cb(const zmk_event_t *eh) {\n\tconst struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);',
           'static int key_activity_listener_cb(const zmk_event_t *eh) {\n\tconst struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);\n#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\n    if(ev&&ev->position<48u)corne_event_flash(ev->state?1u:2u,ev->position);\n#endif')
    from install_v31_lighting import patch_caps_widget
    s=patch_caps_widget(s)
    from install_v33_diag import patch_diag_widget
    s=patch_diag_widget(s)
    from install_v34_columns import patch_columns_widget
    return patch_columns_widget(s)
def patch_behavior(s):
    s=once(s,'#include <zmk_ws2812_widget/widget.h>',
           '#include <zmk_ws2812_widget/widget.h>\n'
           'extern void corne_apply_flash_profile(unsigned profile);\n#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\nextern void corne_glow_receive(uint32_t param,uint32_t color);\n#endif')
    s=once(s,'    if (binding->param1 >= 2) {',
           '    if((binding->param1&0xffff0000u)==0x40000000u){\n'
           '#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\n'
           '        corne_glow_receive(binding->param1,binding->param2);\n'
           '#endif\n'
           '    }else if(binding->param1>=0x100u&&binding->param1<0x147u){\n'
           '        corne_apply_flash_profile(binding->param1-0x100u);\n'
           '    }else if (binding->param1 >= 2 && binding->param1 < 256u) {')
    s=once(s,'    } else {\n        /* Legacy behavior: 0 = off blink, 1 = on blink */', '    } else if(binding->param1<=1u) {\n        /* Legacy behavior: 0 = off blink, 1 = on blink */')
    s=once(s,'static const struct behavior_driver_api behavior_ws2812_lsync_driver_api = {',"""#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
static const struct behavior_parameter_value_metadata flash_values[]={
    {.display_name="Legacy off",.type=BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE,.value=0},
    {.display_name="Legacy on",.type=BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE,.value=1},
    {.display_name="Flash profile 0..5 (256..261)",.type=BEHAVIOR_PARAMETER_VALUE_TYPE_RANGE,.range={.min=256,.max=261}},
    {.display_name="Custom profile 1..64 (263..326)",.type=BEHAVIOR_PARAMETER_VALUE_TYPE_RANGE,.range={.min=263,.max=326}}
};
static const struct behavior_parameter_metadata_set flash_set={.param1_values=flash_values,.param1_values_len=ARRAY_SIZE(flash_values)};
static const struct behavior_parameter_metadata flash_metadata={.sets_len=1,.sets=&flash_set};
#endif
static const struct behavior_driver_api behavior_ws2812_lsync_driver_api = {""")
    s=once(s,'.get_parameter_metadata = zmk_behavior_get_empty_param_metadata,','.parameter_metadata = &flash_metadata,')
    from install_v31_lighting import patch_caps_behavior
    s=patch_caps_behavior(s)
    from install_v33_diag import patch_diag_behavior
    return patch_diag_behavior(s)
def extend_layer_flash_plan(base,role,edits):
    module=base/'zmk-ws2812-driver/src'
    widget=module/'widget.c'
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,data):edits[p]=data.encode() if isinstance(data,str) else data
    put(widget,patch_widget(read(widget),role))
    behavior=module/'behaviors/behavior_ws2812_layer_sync.c'
    put(behavior,patch_behavior(read(behavior)))
    for source,name in [('layer_flash_map.h','corne_layer_flash_map.h'),
                        ('layer_flash.inc','corne_layer_flash.inc'),('layer_glow.inc','corne_layer_glow.inc')]:
        target=module/name
        if target.exists() or target in edits:raise RuntimeError('V28.2 existing file: '+str(target))
        put(target,(SRC/source).read_bytes())
    for name in ('event_flash.h','event_flash.inc'):
        target=module/('corne_'+name)
        if target.exists() or target in edits:raise RuntimeError('V30 existing file: '+str(target))
        put(target,(ROOT/'dya/v30'/name).read_bytes())
    for name in ('caps_columns.h','caps_columns.inc'):
        target=module/('corne_'+name)
        if target.exists() or target in edits:raise RuntimeError('V31 existing file: '+str(target))
        put(target,(ROOT/'dya/v34'/name.replace('caps_columns','caps_pixels')).read_bytes())
    for name in ('diag_patterns.h','diag_patterns.inc'):
        target=module/('corne_'+name)
        if target.exists() or target in edits:raise RuntimeError('V33 existing file: '+str(target))
        put(target,(ROOT/'dya/v33'/name).read_bytes())
    for name in ('columns.h','columns.inc'):
        target=module/('corne_'+name)
        if target.exists() or target in edits:raise RuntimeError('V34 existing file: '+str(target))
        put(target,(ROOT/'dya/v34'/name).read_bytes())
