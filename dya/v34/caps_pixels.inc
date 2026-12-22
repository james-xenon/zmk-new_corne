/* SPDX-License-Identifier: MIT. Independent Caps display profile. */
#include "corne_caps_columns.h"
static struct k_spinlock caps_view_lock;
static struct {uint32_t color,mask;uint8_t brightness,mode;} caps_view;
static uint32_t caps_started_ms;
static void caps_read_view(uint32_t *mask,uint8_t *brightness,uint8_t *mode,uint32_t *color,uint32_t *start){
    k_spinlock_key_t k=k_spin_lock(&caps_view_lock);
    *mask=caps_view.mask;*brightness=caps_view.brightness;*mode=caps_view.mode;*color=caps_view.color;*start=caps_started_ms;
    k_spin_unlock(&caps_view_lock,k);
}
static bool caps_update_view(uint32_t mask,uint8_t brightness,uint8_t mode,uint32_t color){
    k_spinlock_key_t k=k_spin_lock(&caps_view_lock);
    bool changed=caps_view.mask!=mask||caps_view.brightness!=brightness||caps_view.mode!=mode||caps_view.color!=color;
    if(changed){caps_view.mask=mask;caps_view.brightness=brightness;caps_view.mode=mode;caps_view.color=color;caps_started_ms=k_uptime_get_32();}
    k_spin_unlock(&caps_view_lock,k);return changed;
}
/* Peak visibility, not the instantaneous animation trough. Preserve
 * black Caps masks over layer colors without powering a fully black strip. */
static bool corne_caps_peak_visible(uint32_t *active_mask){
    uint8_t brightness,mode;uint32_t mask,color,start;
    caps_read_view(&mask,&brightness,&mode,&color,&start);
    *active_mask=mask&63u;
    for(unsigned i=0;i<6;i++)if(mask&BIT(i)){
        int32_t v[3];corne_columns_get(CORNE_COL_CAPS_BASE+i,v);
        uint32_t rgb=v[0]<0?color:(uint32_t)v[0];
        unsigned br=v[0]<0?brightness:(unsigned)v[1];
        if(corne_color_visible(hex_to_rgb(rgb),br))return true;
    }
    return false;
}
static bool corne_caps_visible(void){
    uint32_t mask;
    return corne_caps_peak_visible(&mask);
}
static void caps_animation_work_fn(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(caps_animation_work,caps_animation_work_fn);
/* Called under RGB mutex: schedule only, never acquire the widget mutex. */
void corne_caps_rgb_changed(void);
void corne_caps_rgb_changed(void){
    if(initialized&&corne_caps_visible()&&!display_is_idle()&&
       !corne_activity_sleep_transition()&&atomic_get(&activity_active))
        (void)k_work_schedule(&caps_animation_work,K_MSEC(25));
}
static void caps_animation_work_fn(struct k_work *work){
    ARG_UNUSED(work);
    /* No idle refresh, rail lease or sleep cancellation from the animation timer. */
    if(!initialized||!corne_caps_visible()||display_is_idle()||
       corne_activity_sleep_transition()||!atomic_get(&activity_active)||
       zmk_activity_get_state()!=ZMK_ACTIVITY_ACTIVE)return;
    ws2812_request_static_sync(false);
}
static void corne_caps_draw(void){
    uint8_t brightness,mode;uint32_t mask,color,start;
    caps_read_view(&mask,&brightness,&mode,&color,&start);
    caps_render_mask=mask&63u;
    if(!caps_render_mask)return;
    uint32_t elapsed=k_uptime_get_32()-start;
    bool animated=false;
    for(unsigned i=0;i<6;i++){
        if(!(caps_render_mask&BIT(i)))continue;
        int32_t v[3];corne_columns_get(CORNE_COL_CAPS_BASE+i,v);
        uint32_t rgb_value=v[0]<0?color:(uint32_t)v[0];
        unsigned br=v[0]<0?brightness:(unsigned)v[1];
        unsigned effect=v[0]<0?mode:(unsigned)v[2];
        caps_render_brightness[i]=br;
        struct led_rgb rgb=hex_to_rgb(rgb_value);
        uint8_t level=corne_caps_level(effect,i,elapsed);
        pixels[i]=(struct led_rgb){.r=(uint16_t)rgb.r*level/100u,
                                   .g=(uint16_t)rgb.g*level/100u,
                                   .b=(uint16_t)rgb.b*level/100u};
        animated|=effect!=0&&corne_color_visible(rgb,br);
    }
    if(animated&&!display_is_idle()&&atomic_get(&activity_active)&&zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE)
        (void)k_work_reschedule(&caps_animation_work,K_MSEC(40));
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static struct corne_caps_config caps_config={.color=0x8000ffu,.left=3,.brightness=50};
static struct k_spinlock caps_config_lock;
K_MUTEX_DEFINE(caps_config_writer);
static uint16_t caps_tx_seq;
static bool caps_sent_right;
void corne_right_layers_resync(void);
static struct corne_caps_config caps_config_read(void){
    k_spinlock_key_t k=k_spin_lock(&caps_config_lock);struct corne_caps_config c=caps_config;
    k_spin_unlock(&caps_config_lock,k);return c;
}
static void caps_config_publish(struct corne_caps_config c){
    k_spinlock_key_t k=k_spin_lock(&caps_config_lock);caps_config=c;k_spin_unlock(&caps_config_lock,k);
}
static void corne_caps_refresh(void){
    struct corne_caps_config c=caps_config_read();
    if(caps_update_view(caps_lock_active?c.left:0,c.brightness,c.mode,c.color)&&initialized)
        ws2812_request_static_sync(true);
    if(initialized&&(c.right||caps_sent_right))corne_right_layers_resync();
}
static void corne_caps_resync(void){
    struct corne_caps_config c=caps_config_read();
    if(corne_activity_sleep_transition()||(!c.right&&!caps_sent_right))return;
    uint32_t mask=caps_lock_active?c.right:0;
    struct zmk_behavior_binding binding={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(ws2812_lsync)),
        .param1=corne_caps_wire(mask,c.mode,++caps_tx_seq),.param2=corne_caps_wire_color(c.color,c.brightness,c.mode)};
    struct zmk_behavior_binding_event event={.position=0,.timestamp=k_uptime_get()};
    if(!zmk_split_central_invoke_behavior(0,&binding,event,true))caps_sent_right=true;
}
static int caps_settings_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    if(strcmp(name,"profile"))return 0;
    struct corne_caps_config c;bool ok=false;
    if(len==sizeof(c))ok=cb(arg,&c,sizeof(c))==(ssize_t)sizeof(c)&&corne_caps_valid(c);
    else if(len==sizeof(struct corne_caps_v31)){
        struct corne_caps_v31 old;
        ok=cb(arg,&old,sizeof(old))==(ssize_t)sizeof(old)&&corne_caps_migrate(old,&c);
    }
    if(ok){caps_config_publish(c);if(initialized)corne_caps_refresh();}
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_caps_settings,"corne_caps",NULL,caps_settings_load,NULL,NULL);
int corne_caps_get(int32_t *out);
int corne_caps_get(int32_t *out){
    struct corne_caps_config c=caps_config_read();
    out[0]=c.left;out[1]=c.right;out[2]=c.color;out[3]=c.brightness;out[4]=c.mode;
    return 0;
}
int corne_caps_set(const int32_t *v);
static int caps_store(const int32_t *v,bool resetting){
    if(v[0]<0||v[0]>(int32_t)CORNE_CAPS_MASK||v[1]<0||v[1]>(int32_t)CORNE_CAPS_MASK||v[2]<0||v[2]>0xffffff||v[3]<0||v[3]>100||v[4]<0||v[4]>3)return -ERANGE;
    if(!resetting&&corne_activity_sleep_transition())return -EBUSY;
    struct corne_caps_config c={.left=v[0],.right=v[1],.color=v[2],.brightness=v[3],.mode=v[4]};
    k_mutex_lock(&caps_config_writer,K_FOREVER);
    struct corne_caps_config old=caps_config_read();int rc=0;
    if(memcmp(&c,&old,sizeof(c))){rc=settings_save_one("corne_caps/profile",&c,sizeof(c));if(!rc)caps_config_publish(c);}
    k_mutex_unlock(&caps_config_writer);if(!rc)corne_caps_refresh();return rc;
}
int corne_caps_set(const int32_t *v){return caps_store(v,false);}
int corne_caps_reset(void);
int corne_caps_reset(void){
    struct corne_caps_config c=corne_caps_defaults();
    const int32_t v[]={c.left,c.right,c.color,c.brightness,c.mode};
    return caps_store(v,true);
}
#else
static atomic_t caps_rx_seq;
static void caps_remote_redraw(struct k_work *work){ARG_UNUSED(work);ws2812_request_static_sync(true);}
K_WORK_DEFINE(caps_remote_work,caps_remote_redraw);
void corne_caps_receive(uint32_t param,uint32_t color);
void corne_caps_receive(uint32_t param,uint32_t color){
    if(!corne_caps_wire_valid(param,color))return;
    uint8_t seq=(param>>21)&63u;atomic_val_t old;
    do{old=atomic_get(&caps_rx_seq);if(old&&!corne_caps_newer(seq,old&63u))return;}
    while(!atomic_cas(&caps_rx_seq,old,seq|BIT(6)));
    if(caps_update_view(param&CORNE_CAPS_MASK,(color>>24)&127u,(((param>>27)&1u)<<1)|(color>>31),color&0xffffffu))
        k_work_submit(&caps_remote_work);
}
static void corne_caps_disconnect(void){
    atomic_set(&caps_rx_seq,0);
    if(caps_update_view(0,0,0,0))k_work_submit(&caps_remote_work);
}
#endif
