"""V31 column Caps profile and bounded single-address diagnostic."""
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError("V31 unexpected anchor: "+a[:110])
    return s.replace(a,b,1)
def patch_caps_widget(s):
    s=once(s,"static int flush_pixels(void) {",
           "static uint32_t caps_render_mask;static uint8_t caps_render_brightness;\nstatic int flush_pixels(void) {")
    s=once(s,"\tconst uint8_t brightness = (uint8_t)atomic_get(&widget_brightness_percent);\n\tfor (int i = 0; i < WS2812_NUM_PIXELS; i++) {",
           "\tconst uint8_t default_brightness = (uint8_t)atomic_get(&widget_brightness_percent);\n\tfor (int i = 0; i < WS2812_NUM_PIXELS; i++) {\n        const uint8_t brightness=(caps_render_mask&BIT(i))?caps_render_brightness:default_brightness;")
    s=once(s,"static bool static_lighting_needed(void) {",'#include "corne_caps_columns.inc"\n\nstatic bool static_lighting_needed(void) {')
    s=once(s,"#if WS2812_HALF_IS_LEFT\n\tif (caps_lock_active) {\n\t\treturn true;\n\t}\n#endif",
           "    if(corne_caps_visible())return true;")
    s=once(s,"#if WS2812_HALF_IS_LEFT\n\tif (caps_lock_active) {\n\t\tbuffer_range(hex_to_rgb(CAPS_INDICATOR_COLOR),\n\t\t\t     CAPS_INDICATOR_START, CAPS_INDICATOR_COUNT);\n\t}\n#endif\n\n\treturn flush_pixels();",
           "    corne_caps_draw();\n    int rc=flush_pixels();caps_render_mask=0;return rc;")
    s=once(s,"\t\tcaps_lock_active = new_caps_state;\n\t\tws2812_request_static_sync(true);",
           "\t\tcaps_lock_active = new_caps_state;\n        corne_caps_refresh();")
    s=once(s,"    corne_glow_schedule();\n#endif\n\n\tws2812_idle_timer_init();",
           "    corne_glow_schedule();\n    corne_caps_refresh();\n#endif\n\n\tws2812_idle_timer_init();")
    s=once(s,"    corne_glow_resync();","    corne_glow_resync();\n    corne_caps_resync();")
    s=once(s,"        corne_glow_disconnect();","        corne_glow_disconnect();\n        corne_caps_disconnect();")
    s=once(s,"\tINDICATOR_KIND_CONNECTIVITY,\n};","\tINDICATOR_KIND_CONNECTIVITY,\n    INDICATOR_KIND_LED_TEST,\n};")
    s=once(s,"\tuint8_t repeat_count;\n\tuint32_t queued_ms;","\tuint8_t repeat_count;\n    uint8_t test_pixel;\n\tuint32_t queued_ms;")
    s=once(s,"static void execute_indicator_request(const struct indicator_request *request) {",
           """/* V32.1: explicit diagnostics are independent of passive indications.
 * IDLE and an expired display timer are not system sleep. Only the worker
 * temporarily acquires the existing RGB lease; no activity/timer reset. */
static bool corne_led_test_allowed(void) {
    return initialized && device_is_ready(led_strip) &&
        !corne_activity_sleep_transition() &&
        zmk_activity_get_state()!=ZMK_ACTIVITY_SLEEP;
}
static bool corne_led_test_current(const struct indicator_request *request) {
    return request->test_pixel<WS2812_NUM_PIXELS &&
        (uint32_t)request->display_epoch==(uint32_t)atomic_get(&display_epoch) &&
        (uint32_t)(k_uptime_get_32()-request->queued_ms)<=CORNE_INDICATOR_MAX_AGE_MS &&
        corne_led_test_allowed();
}
static void execute_led_test_request(const struct indicator_request *request) {
    k_mutex_lock(&ws2812_lighting_mutex,K_FOREVER);
    if(!corne_led_test_current(request)){
        ws2812_lighting_unlock();return;
    }
    atomic_set(&animation_abort,0);
    k_sem_reset(&animation_abort_sem);
    const bool was_idle=display_is_idle();
    /* Acquire the overlay BEFORE temporarily allowing the rail. The normal
     * renderer stays suspended; only the raw test frame is sent. */
    if(!acquire_widget_strip_locked()){
        ws2812_lighting_unlock();return;
    }
    int rc=was_idle?zmk_rgb_underglow_widget_set_idle(false):0;
    if(!rc&&corne_led_test_current(request)&&!animation_should_abort()){
        buffer_fill((struct led_rgb){0,0,0});
        pixels[request->test_pixel]=(struct led_rgb){.r=48,.g=48,.b=48};
        /* Deliberately bypass the static widget brightness and its display
         * idle gate. The shared RGB manager still enforces sleep, rail,
         * SPI bus and overlay ownership checks. No column expansion. */
        rc=corne_rgb_widget_write(pixels,WS2812_NUM_PIXELS);
        if(!rc)(void)animation_sleep(700u);
    }
    if(rc<0)LOG_WRN("LED test frame or lease failed: %d",rc);
    /* Restore the current state under the same mutex. If the screen had
     * timed out, return it to OFF before releasing the overlay. A real
     * key wake waiting for this mutex can then proceed normally. */
    if(was_idle){
        int idle_rc=zmk_rgb_underglow_widget_set_idle(true);
        int release_rc=release_widget_strip_locked();
        if(idle_rc<0||release_rc<0)atomic_set(&idle_reconcile_pending,1);
    }else{
        (void)sync_static_lighting_locked();
    }
    ws2812_lighting_unlock();
}
static void execute_indicator_request(const struct indicator_request *request) {
    if(request->kind==INDICATOR_KIND_LED_TEST){
        execute_led_test_request(request);return;
    }""")
    s=once(s,"static void enqueue_indicator(struct indicator_request request, bool periodic) {",
           """int corne_led_test_request(unsigned pixel);
int corne_led_test_request(unsigned pixel){
    if(pixel>=WS2812_NUM_PIXELS)return -ERANGE;
    if(!initialized||!device_is_ready(led_strip))return -EAGAIN;
    if(!corne_led_test_allowed())return -EBUSY;
    struct indicator_request r={.kind=INDICATOR_KIND_LED_TEST,.test_pixel=pixel,
       .repeat_count=1,.queued_ms=k_uptime_get_32(),.display_epoch=atomic_get(&display_epoch)};
    return k_msgq_put(&indicator_msgq,&r,K_NO_WAIT);
}
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
int corne_led_test(unsigned side,unsigned pixel);
int corne_led_test(unsigned side,unsigned pixel){
    if(side>1||pixel>=WS2812_NUM_PIXELS)return -ERANGE;
    if(!side)return corne_led_test_request(pixel);
    struct zmk_behavior_binding binding={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(ws2812_lsync)),
        .param1=CORNE_LED_TEST_TAG,.param2=pixel};
    struct zmk_behavior_binding_event event={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&binding,event,true);
}
#endif
static void enqueue_indicator(struct indicator_request request, bool periodic) {""")
    return s
def patch_caps_behavior(s):
    s=once(s,"extern void corne_apply_flash_profile(unsigned profile);",
           "extern void corne_apply_flash_profile(unsigned profile);\nextern int corne_led_test_request(unsigned pixel);\n#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\nextern void corne_caps_receive(uint32_t param,uint32_t color);\n#endif")
    s=once(s,"    if((binding->param1&0xffff0000u)==0x40000000u){",
           """    if((binding->param1&0xf0000000u)==0x70000000u){
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
        corne_caps_receive(binding->param1,binding->param2);
#endif
    }else if(binding->param1==0x60000000u){
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
        (void)corne_led_test_request(binding->param2);
#endif
    }else if((binding->param1&0xffff0000u)==0x40000000u){""")
    return s
