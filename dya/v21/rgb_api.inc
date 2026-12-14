/* SPDX-License-Identifier: MIT -- additive RPC access to the existing rail engine */
#include "corne_v21.h"
#include "corne_v22.h"
#include <zmk_ws2812_widget/widget.h>
extern uint8_t ws2812_get_widget_brightness(void);
extern void ws2812_set_widget_brightness(uint8_t percent);
extern void ws2812_reset_widget_brightness(void);
extern int corne_widget_flush_settings(void);
extern void corne_widget_set_brightness_deferred(uint8_t percent);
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
static int corne_rgb_apply(const int32_t *v, bool defer_save) {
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
    if (defer_save) {
        corne_widget_set_brightness_deferred(v[6]);
        return 0;
    }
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
int corne_v21_rgb_set(const int32_t *v) { return corne_rgb_apply(v, false); }
int corne_v21_rgb_reset(void) {
    int32_t v[]={IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_ON_START),CONFIG_ZMK_RGB_UNDERGLOW_EFF_START,
        CONFIG_ZMK_RGB_UNDERGLOW_HUE_START,CONFIG_ZMK_RGB_UNDERGLOW_SAT_START,
        CONFIG_ZMK_RGB_UNDERGLOW_BRT_START,CONFIG_ZMK_RGB_UNDERGLOW_SPD_START,
        ws2812_get_widget_brightness()};
    int rc=corne_v21_rgb_set(v);
    if (rc) return rc;
    ws2812_reset_widget_brightness(); return corne_widget_flush_settings();
}

#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
/* A single explicit absolute settings transaction. No background sync
 * and no extra radio traffic after it finishes. */
static struct k_spinlock rgb_remote_lock;
static int32_t rgb_remote_values[CORNE_V21_RGB_VALUES];
static atomic_t rgb_remote_running;
static int32_t rgb_remote_error=-EAGAIN;
static uint32_t rgb_remote_generation;
static void rgb_remote_work_fn(struct k_work *work){
    ARG_UNUSED(work);
    int32_t values[CORNE_V21_RGB_VALUES];
    k_spinlock_key_t key=k_spin_lock(&rgb_remote_lock);
    memcpy(values,rgb_remote_values,sizeof(values));
    k_spin_unlock(&rgb_remote_lock,key);
    extern bool corne_activity_note_remote(void);
    extern bool corne_recovery_pending(void);
    int rc=(!corne_recovery_pending()&&corne_activity_note_remote())?corne_v21_rgb_set(values):-EBUSY;
    if(!rc)rc=corne_rgb_flush_settings();
    if(!rc)rc=corne_widget_flush_settings();
    key=k_spin_lock(&rgb_remote_lock);
    rgb_remote_error=rc;rgb_remote_generation++;
    atomic_clear(&rgb_remote_running);
    k_spin_unlock(&rgb_remote_lock,key);
}
K_WORK_DEFINE(rgb_remote_work,rgb_remote_work_fn);
int corne_rgb_remote(const int32_t *v){
    if(!corne_rgb_valid(v))return -EINVAL;
    if(!atomic_cas(&rgb_remote_running,0,1))return -EBUSY;
    k_spinlock_key_t key=k_spin_lock(&rgb_remote_lock);
    memcpy(rgb_remote_values,v,sizeof(rgb_remote_values));rgb_remote_error=-EINPROGRESS;
    k_spin_unlock(&rgb_remote_lock,key);
    int rc=k_work_submit(&rgb_remote_work);
    if(rc<0){
        key=k_spin_lock(&rgb_remote_lock);rgb_remote_error=rc;atomic_clear(&rgb_remote_running);k_spin_unlock(&rgb_remote_lock,key);
    }
    return rc<0?rc:0;
}
/* Called from the V27 message worker, never BT RX or system workqueue. */
int corne_rgb_message_apply(const int32_t *v);
int corne_rgb_message_apply(const int32_t *v){
    if(!corne_rgb_valid(v))return -EINVAL;
    if(!atomic_cas(&rgb_remote_running,0,1))return -EBUSY;
    k_spinlock_key_t key=k_spin_lock(&rgb_remote_lock);
    rgb_remote_error=-EINPROGRESS;k_spin_unlock(&rgb_remote_lock,key);
    int rc=corne_rgb_apply(v,true);
    if(!rc)rc=corne_rgb_flush_settings();
    if(!rc)rc=corne_widget_flush_settings();
    int32_t actual[CORNE_V21_RGB_VALUES];
    if(!rc)rc=corne_v21_rgb_get(actual);
    if(!rc&&memcmp(actual,v,sizeof(actual)))rc=-EAGAIN;
    key=k_spin_lock(&rgb_remote_lock);
    rgb_remote_error=rc;rgb_remote_generation++;
    atomic_clear(&rgb_remote_running);k_spin_unlock(&rgb_remote_lock,key);
    return rc;
}
void corne_rgb_remote_status(int32_t *v){
    k_spinlock_key_t key=k_spin_lock(&rgb_remote_lock);
    v[0]=rgb_remote_generation;v[1]=rgb_remote_error;v[2]=atomic_get(&rgb_remote_running);v[3]=0;
    k_spin_unlock(&rgb_remote_lock,key);
}
#endif
