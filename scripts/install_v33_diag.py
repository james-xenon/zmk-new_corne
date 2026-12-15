"""Add raw diagnostic patterns after the verified V32.1 widget transform."""
def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError("V33 unexpected anchor: "+a[:110])
    return s.replace(a,b,1)
def patch_diag_widget(s):
    s=once(s,"    INDICATOR_KIND_LED_TEST,\n};","    INDICATOR_KIND_LED_TEST,\n    INDICATOR_KIND_LED_PATTERN,\n};")
    s=once(s,"    uint8_t test_pixel;\n","    uint8_t test_pixel;\n    uint8_t diag_palette,diag_mode;\n    uint16_t diag_token;\n    uint32_t diag_mask;\n")
    s=once(s,"static bool corne_led_test_allowed(void) {",
           '#include "corne_diag_patterns.inc"\nstatic bool corne_led_test_allowed(void) {')
    s=once(s,"    if(request->kind==INDICATOR_KIND_LED_TEST){",
           "    if(request->kind==INDICATOR_KIND_LED_PATTERN){execute_diag_request(request);return;}\n    if(request->kind==INDICATOR_KIND_LED_TEST){")
    return s
def patch_diag_behavior(s):
    s=once(s,"extern int corne_led_test_request(unsigned pixel);","extern int corne_led_test_request(unsigned pixel);\nextern int corne_diag_submit(uint32_t param,uint32_t mask);")
    return once(s,"    }else if(binding->param1==0x60000000u){","""    }else if((binding->param1&0xf0000000u)==0x80000000u){
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
        (void)corne_diag_submit(binding->param1,binding->param2);
#endif
    }else if(binding->param1==0x60000000u){""")
