/* SPDX-License-Identifier: MIT. Volatile, one-shot raw LED frames. */
#include "corne_diag_patterns.h"
static bool corne_led_test_allowed(void);
static struct k_spinlock diag_status_lock;
static struct {uint32_t started,mask;uint16_t token;uint8_t phase;int rc;} diag_status;
static void diag_expire_locked(uint32_t now){
    if(diag_status.phase==CORNE_DIAG_QUEUED&&
       (uint32_t)(now-diag_status.started)>CORNE_INDICATOR_MAX_AGE_MS){
        diag_status.phase=CORNE_DIAG_FAILED;diag_status.rc=-ETIMEDOUT;
    }
}
void corne_diag_status(int32_t *out);
void corne_diag_status(int32_t *out){
    k_spinlock_key_t k=k_spin_lock(&diag_status_lock);
    diag_expire_locked(k_uptime_get_32());
    out[0]=diag_status.token;out[1]=diag_status.phase;out[2]=diag_status.rc;out[3]=(int32_t)diag_status.mask;
    k_spin_unlock(&diag_status_lock,k);
}
static void diag_finish(unsigned token,int rc){
    k_spinlock_key_t k=k_spin_lock(&diag_status_lock);
    if(diag_status.token==token&&(diag_status.phase==CORNE_DIAG_QUEUED||diag_status.phase==CORNE_DIAG_RUNNING)){
        diag_status.phase=rc?CORNE_DIAG_FAILED:CORNE_DIAG_DONE;diag_status.rc=rc;
    }
    k_spin_unlock(&diag_status_lock,k);
}
static bool diag_begin(const struct indicator_request *r){
    k_spinlock_key_t k=k_spin_lock(&diag_status_lock);
    diag_expire_locked(k_uptime_get_32());
    bool accepted=diag_status.token==r->diag_token&&diag_status.phase==CORNE_DIAG_QUEUED;
    if(accepted)diag_status.phase=CORNE_DIAG_RUNNING;
    k_spin_unlock(&diag_status_lock,k);return accepted;
}
static bool diag_frame_allowed(const struct indicator_request *r){
    return corne_led_test_allowed()&&!animation_should_abort()&&
        (uint32_t)r->display_epoch==(uint32_t)atomic_get(&display_epoch);
}
static int diag_write_frame(const struct indicator_request *r){
    if(!diag_frame_allowed(r))return -ECANCELED;
    for(unsigned i=0;i<WS2812_NUM_PIXELS;i++)
        pixels[i]=hex_to_rgb((r->diag_mask&BIT(i))?corne_diag_rgb(r->diag_palette,i):0u);
    return corne_rgb_widget_write(pixels,r->diag_mode==2u?7u:WS2812_NUM_PIXELS);
}
static void execute_diag_request(const struct indicator_request *r){
    if(!diag_begin(r))return;
    int rc=0,restore_rc=0;
    k_mutex_lock(&ws2812_lighting_mutex,K_FOREVER);
    if(!corne_led_test_allowed()||
       (uint32_t)r->display_epoch!=(uint32_t)atomic_get(&display_epoch)||
       (uint32_t)(k_uptime_get_32()-r->queued_ms)>CORNE_INDICATOR_MAX_AGE_MS){
        rc=-ECANCELED;goto unlock;
    }
    atomic_set(&animation_abort,0);k_sem_reset(&animation_abort_sem);
    const bool was_idle=display_is_idle();
    if(!acquire_widget_strip_locked()){rc=-EBUSY;goto unlock;}
    rc=was_idle?zmk_rgb_underglow_widget_set_idle(false):0;
    if(!rc&&r->diag_mode){
        if(!diag_frame_allowed(r))rc=-ECANCELED;
        else{
            buffer_fill((struct led_rgb){0,0,0});
            rc=corne_rgb_widget_write(pixels,WS2812_NUM_PIXELS);
            if(!rc&&animation_sleep(5u))rc=-ECANCELED;
        }
    }
    if(!rc)rc=diag_write_frame(r);
    if(!rc&&r->diag_mode==1u){
        if(animation_sleep(5u))rc=-ECANCELED;
        else rc=diag_write_frame(r);
    }
    if(!rc&&animation_sleep(1000u))rc=-ECANCELED;
    if(!rc&&!diag_frame_allowed(r))rc=-ECANCELED;
    if(was_idle){
        restore_rc=zmk_rgb_underglow_widget_set_idle(true);
        int release_rc=release_widget_strip_locked();
        if(!restore_rc)restore_rc=release_rc;
        if(restore_rc<0)atomic_set(&idle_reconcile_pending,1);
    }else restore_rc=sync_static_lighting_locked();
    if(!rc)rc=restore_rc;
unlock:
    ws2812_lighting_unlock();
    diag_finish(r->diag_token,rc);
}
int corne_diag_submit(uint32_t param,uint32_t mask);
int corne_diag_submit(uint32_t param,uint32_t mask){
    unsigned palette,mode,token;
    if(!corne_diag_unpack(param,mask,&palette,&mode,&token))return -EINVAL;
    uint32_t now=k_uptime_get_32();
    k_spinlock_key_t k=k_spin_lock(&diag_status_lock);
    diag_expire_locked(now);
    if(diag_status.phase==CORNE_DIAG_QUEUED||diag_status.phase==CORNE_DIAG_RUNNING){
        k_spin_unlock(&diag_status_lock,k);return -EBUSY;
    }
    diag_status.token=token;diag_status.mask=mask;diag_status.phase=CORNE_DIAG_QUEUED;
    diag_status.rc=-EINPROGRESS;diag_status.started=now;
    k_spin_unlock(&diag_status_lock,k);
    int rc=0;
    if(!corne_led_test_allowed())rc=-EBUSY;
    else{
        struct indicator_request r={.kind=INDICATOR_KIND_LED_PATTERN,.diag_mask=mask,
          .diag_token=token,.diag_mode=mode,.diag_palette=palette,.repeat_count=1,
          .queued_ms=now,.display_epoch=atomic_get(&display_epoch)};
        rc=k_msgq_put(&indicator_msgq,&r,K_NO_WAIT);
    }
    if(rc)diag_finish(token,rc);
    return rc;
}
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
int corne_diag_send(unsigned side,uint32_t mask,unsigned palette,unsigned mode,unsigned token);
int corne_diag_send(unsigned side,uint32_t mask,unsigned palette,unsigned mode,unsigned token){
    if(side>1u||!corne_diag_valid(mask,palette,mode,token))return -EINVAL;
    uint32_t param=corne_diag_pack(palette,mode,token);
    if(!side)return corne_diag_submit(param,mask);
    struct zmk_behavior_binding binding={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(ws2812_lsync)),
        .param1=param,.param2=mask};
    struct zmk_behavior_binding_event event={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&binding,event,true);
}
#endif
