/* V34: six logical columns, directly mapped to working addresses 0..5. */
static void corne_render_columns(void){
    int brightness=CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN+
        (CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX-CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN)*state.color.b/100;
    for(unsigned i=0;i<EYELASH_LOGICAL_COLUMNS;i++){
        uint32_t rgb=corne_column_color_mode(state.current_effect,state.color.h,state.color.s,brightness,state.animation_step,i,1);
        pixels[i]=(struct led_rgb){.r=rgb>>16,.g=rgb>>8,.b=rgb};
    }
    for(unsigned i=EYELASH_LOGICAL_COLUMNS;i<STRIP_NUM_PIXELS;i++)pixels[i]=(struct led_rgb){0,0,0};
    state.animation_step=(uint16_t)(state.animation_step+corne_column_phase_step(state.animation_speed));
}
