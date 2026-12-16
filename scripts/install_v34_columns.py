"""Six-column widget projection, keeping diagnostic/raw paths intact."""
def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError("V34 unexpected anchor: "+a[:100])
    return s.replace(a,b,1)
def patch_columns_widget(s):
    s=once(s,'#include "corne_widget_style.inc"','#include "corne_columns.inc"\n#include "corne_widget_style.inc"')
    s=once(s,'static uint32_t caps_render_mask;static uint8_t caps_render_brightness;',
        'static uint32_t caps_render_mask;static uint8_t caps_render_brightness[6];')
    s=once(s,'const uint8_t brightness=(caps_render_mask&BIT(i))?caps_render_brightness:default_brightness;',
        'const uint8_t brightness=(i<6&&(caps_render_mask&BIT(i)))?caps_render_brightness[i]:default_brightness;\n        if(i>=6){output_pixels[i]=(struct led_rgb){0,0,0};continue;}')
    s=once(s,'\tuint8_t repeat_count;\n    uint8_t test_pixel;',
        '\tuint8_t repeat_count;\n    uint8_t column_mask;\n    bool column_mask_set;\n    uint8_t test_pixel;')
    s=once(s,'static int set_all_pixels(struct led_rgb color) {\n\tbuffer_fill(color);',
        'static uint8_t active_flash_mask=63;\nstatic int set_all_pixels(struct led_rgb color) {\n\tbuffer_fill((struct led_rgb){0,0,0});\n    for(unsigned i=0;i<6;i++)if(active_flash_mask&BIT(i))pixels[i]=color;')
    s=once(s,'    critical_animation_running = request->kind == INDICATOR_KIND_BATTERY_CRITICAL;',
        '    active_flash_mask=request->column_mask_set?request->column_mask:63u;\n    critical_animation_running = request->kind == INDICATOR_KIND_BATTERY_CRITICAL;')
    s=once(s,'\t/* Use the CURRENT static and normal RGB state, not a stale snapshot. */',
        '    active_flash_mask=63u;\n\t/* Use the CURRENT static and normal RGB state, not a stale snapshot. */')
    s=once(s,'if(persistent_layer_cyan_enabled&&atomic_get(&corne_glow_color))buffer_fill(hex_to_rgb((uint32_t)atomic_get(&corne_glow_color)&0xffffffu));',
        """if(persistent_layer_cyan_enabled&&atomic_get(&corne_glow_color)){
        uint32_t glow=(uint32_t)atomic_get(&corne_glow_color);
        unsigned layer=(glow>>25)&31u;
        int32_t v[3];corne_columns_get(CORNE_COL_LAYER_BASE+layer,v);
        for(unsigned i=0;i<6;i++)if(v[0]&BIT(i))pixels[i]=hex_to_rgb(glow&0xffffffu);
    }""")
    s=once(s,"if (persistent_layer_cyan_enabled && (atomic_get(&corne_glow_color)||any_persistent_layer_active())) {",
           """uint32_t glow=(uint32_t)atomic_get(&corne_glow_color);
    int32_t cols[3]={0};
    if(glow)corne_columns_get(CORNE_COL_LAYER_BASE+((glow>>25)&31u),cols);
    if (persistent_layer_cyan_enabled && ((glow&&cols[0])||any_persistent_layer_active())) {""")
    # Eased flash fades at 25ms, with no extra terminal sleep.
    a=s.index("static uint16_t fade_step_count(")
    b=s.index("/* CORNE_CRITICAL_CANCEL_V15",a)
    s=s[:a]+"""static uint16_t corne_flash_curve(unsigned elapsed,unsigned duration){
        if(!duration||elapsed>=duration)return 1000;
        unsigned x=elapsed*1000u/duration;
        return x*x*(3000u-2u*x)/1000000u;
    }

"""+s[b:]
    a=s.index("static bool fade_from_black_to_color(")
    b=s.index("static bool periodic_indication_allowed(",a)
    s=s[:a]+"""static bool corne_fade(struct led_rgb color,uint16_t duration,bool rising){
        unsigned elapsed=0;
        for(;;){
            if(animation_should_abort())return true;
            unsigned k=corne_flash_curve(elapsed,duration);
            if(!rising)k=1000u-k;
            if(set_all_pixels(scale_rgb(color,k,1000u))<0)return true;
            if(elapsed>=duration)return false;
            unsigned delay=MIN(25u,(unsigned)duration-elapsed);
            if(animation_sleep(delay))return true;
            elapsed+=delay;
        }
    }
    static bool fade_from_black_to_color(struct led_rgb color,uint16_t duration_ms){
        return corne_fade(color,duration_ms,true);
    }
    static bool fade_from_color_to_black(struct led_rgb color,uint16_t duration_ms){
        return corne_fade(color,duration_ms,false);
    }

"""+s[b:]
    # Caps-only composition preserves ordinary RGB on unselected columns.
    s=once(s,'static uint32_t caps_render_mask;static uint8_t caps_render_brightness[6];',
        'static uint32_t caps_render_mask;static uint8_t caps_render_brightness[6];\\nstatic bool caps_rgb_background,caps_background_running;\\nint corne_rgb_widget_caps_write(struct led_rgb *,size_t,uint32_t,bool *);')
    s=once(s,'return corne_rgb_widget_write(output_pixels, WS2812_NUM_PIXELS);',
        'if(caps_rgb_background)return corne_rgb_widget_caps_write(output_pixels,WS2812_NUM_PIXELS,caps_render_mask,&caps_background_running);\\n    return corne_rgb_widget_write(output_pixels, WS2812_NUM_PIXELS);')
    s=once(s,'int rc=flush_pixels();caps_render_mask=0;return rc;',
        """caps_rgb_background=caps_render_mask&&!(persistent_layer_cyan_enabled&&
        (any_persistent_layer_active()||atomic_get(&corne_glow_color)));
    caps_background_running=false;
    int rc=flush_pixels();caps_rgb_background=false;caps_render_mask=0;
    if(!rc&&caps_background_running&&!display_is_idle()&&atomic_get(&activity_active)&&
       zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE)
        (void)k_work_reschedule(&caps_animation_work,K_MSEC(25));
    return rc;""")
    # Persistent legacy indicators keep their existing address start/count.
    return s
