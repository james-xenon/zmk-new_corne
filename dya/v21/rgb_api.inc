/* SPDX-License-Identifier: MIT -- additive RPC access to the existing rail engine */
#include "corne_v21.h"
#include <zmk_ws2812_widget/widget.h>
extern uint8_t ws2812_get_widget_brightness(void);
extern void ws2812_set_widget_brightness(uint8_t percent);
extern void ws2812_reset_widget_brightness(void);
extern int corne_widget_flush_settings(void);
static int corne_rgb_get_with_timeout(int32_t *v,k_timeout_t timeout) {
    if (!led_strip) return -ENODEV;
    if(k_mutex_lock(&rgb_rail_mutex,timeout))return -EBUSY;
    v[0]=state.on; v[1]=state.current_effect; v[2]=state.color.h;
    v[3]=state.color.s; v[4]=state.color.b; v[5]=state.animation_speed;
    k_mutex_unlock(&rgb_rail_mutex);
    v[6]=ws2812_get_widget_brightness(); return 0;
}
int corne_v21_rgb_get(int32_t *v){return corne_rgb_get_with_timeout(v,K_FOREVER);}
int corne_v21_rgb_try_get(int32_t *v){return corne_rgb_get_with_timeout(v,K_NO_WAIT);}
/* Set the preferences as a single transaction under the existing RGB mutex.
 * Reuse rail reconciliation and the established persistence format. The
 * widget is separate and the peer ON/OFF sync already belongs to V20. */
int corne_v21_rgb_set(const int32_t *v) {
    if (!corne_rgb_valid(v)) return -EINVAL;
    if (!led_strip) return -ENODEV;
    k_mutex_lock(&rgb_rail_mutex,K_FOREVER);
    if (corne_activity_sleep_transition()) { k_mutex_unlock(&rgb_rail_mutex); return -EBUSY; }
    struct rgb_underglow_state before=state;
    state.on=v[0]; state.current_effect=v[1]; state.color.h=v[2];
    state.color.s=v[3]; state.color.b=v[4]; state.animation_speed=v[5];
    bool changed=!rgb_preferences_equal(&before,&state);
    if (changed) state.animation_step=0;
    int rc=(changed || corne_rgb_reconcile_dirty)?rgb_reconcile_locked():0;
    if (rc) { state=before; (void)rgb_reconcile_locked(); }
    bool on_changed=before.on!=state.on;
    k_mutex_unlock(&rgb_rail_mutex);
    if (rc) return rc;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if (on_changed) corne_right_layers_resync();
#else
    (void)on_changed;
#endif
    ws2812_set_widget_brightness(v[6]);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    rc=corne_rgb_flush_settings();
    if (!rc) rc=corne_widget_flush_settings();
    return rc;
#else
    /* The split receiver must not synchronously write flash. */
    return zmk_rgb_underglow_save_state();
#endif
}
int corne_v21_rgb_reset(void) {
    int32_t v[]={IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_ON_START),CONFIG_ZMK_RGB_UNDERGLOW_EFF_START,
        CONFIG_ZMK_RGB_UNDERGLOW_HUE_START,CONFIG_ZMK_RGB_UNDERGLOW_SAT_START,
        CONFIG_ZMK_RGB_UNDERGLOW_BRT_START,CONFIG_ZMK_RGB_UNDERGLOW_SPD_START,
        ws2812_get_widget_brightness()};
    int rc=corne_v21_rgb_set(v);
    if (rc) return rc;
    ws2812_reset_widget_brightness(); return corne_widget_flush_settings();
}
