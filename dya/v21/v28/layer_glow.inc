/* SPDX-License-Identifier: MIT. Optional persistent whole-half glow.
 * Legacy persistent colors and Caps retain priority. No settings writes in event path. */
#define CORNE_GLOW_COMMAND 0x40000000u
#define CORNE_GLOW_ENABLED 0x01000000u
#define CORNE_GLOW_INVALID 0xffffffffu
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static atomic_t glow_configured_mask;
static uint32_t glow_colors[32]; /* 0 = disabled, bit24 = enabled */
static struct k_spinlock glow_lock;
K_MUTEX_DEFINE(glow_writer);
static uint32_t glow_sequence;
static bool glow_ever_sent;
static uint32_t glow_last_sent;
static void glow_read(uint32_t *v){k_spinlock_key_t k=k_spin_lock(&glow_lock);memcpy(v,glow_colors,sizeof(glow_colors));k_spin_unlock(&glow_lock,k);}
static void glow_publish(const uint32_t *v){
    uint32_t mask=0;for(unsigned i=0;i<32;i++)if(v[i])mask|=BIT(i);
    k_spinlock_key_t k=k_spin_lock(&glow_lock);memcpy(glow_colors,v,sizeof(glow_colors));atomic_set(&glow_configured_mask,mask);k_spin_unlock(&glow_lock,k);
}
static bool glow_valid(uint32_t v){return v==0||(v>=CORNE_GLOW_ENABLED&&v<2u*CORNE_GLOW_ENABLED);}
static int glow_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    uint32_t v[32];if(strcmp(name,"colors")||len!=sizeof(v)||cb(arg,v,sizeof(v))!=(ssize_t)sizeof(v))return 0;
    for(unsigned i=0;i<32;i++)if(!glow_valid(v[i]))return 0;
    glow_publish(v);if(initialized)corne_glow_schedule();return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_layer_glow,"corne_layer_glow",NULL,glow_load,NULL,NULL);
static uint32_t glow_effective(void){
    uint32_t v[32];glow_read(v);uint32_t mask=zmk_keymap_layer_state();unsigned base=zmk_keymap_layer_default();
    if(base<32u)mask|=BIT(base);
    for(int i=31;i>=0;i--)if((mask&BIT(i))&&v[i])return v[i]|((uint32_t)i<<25);
    return 0;
}
static void glow_sync(bool force){
    if(corne_activity_sleep_transition()||(!atomic_get(&glow_configured_mask)&&!atomic_get(&corne_glow_color)&&!glow_ever_sent))return;
    uint32_t color=glow_effective();
    if((uint32_t)atomic_set(&corne_glow_color,color)!=color&&initialized)ws2812_request_static_sync(false);
    if(!color&&!glow_ever_sent)return;
    if(color)glow_ever_sent=true;
    if(!force&&color==glow_last_sent)return;
    struct zmk_behavior_binding binding={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(ws2812_lsync)),
        .param1=CORNE_GLOW_COMMAND|(++glow_sequence&0xffffu),.param2=color};
    struct zmk_behavior_binding_event event={.position=0,.timestamp=k_uptime_get()};
    if(!zmk_split_central_invoke_behavior(0,&binding,event,true)){glow_ever_sent=true;glow_last_sent=color;}
}
static void glow_work_fn(struct k_work *work){ARG_UNUSED(work);
    uint32_t before=glow_last_sent;glow_sync(false);
    if(glow_ever_sent&&(before!=glow_last_sent||glow_last_sent!=(uint32_t)atomic_get(&corne_glow_color)))corne_right_layers_resync();
}
K_WORK_DEFINE(glow_work,glow_work_fn);
static void corne_glow_schedule(void){if(atomic_get(&glow_configured_mask)||atomic_get(&corne_glow_color))k_work_submit(&glow_work);}
static void corne_glow_resync(void){glow_sync(true);}
int corne_layer_glow_page(unsigned page,int32_t *out);
int corne_layer_glow_page(unsigned page,int32_t *out){
    if(page>1)return -ERANGE;uint32_t v[32];glow_read(v);
    for(unsigned i=0;i<16;i++){uint32_t color=v[page*16+i];out[i]=color?(int32_t)(color&0xffffffu):-1;}
    return 0;
}
int corne_layer_glow_set(unsigned layer,int32_t color);
int corne_layer_glow_set(unsigned layer,int32_t color){
    if(layer>=32||color< -1||color>0xffffff)return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&glow_writer,K_FOREVER);uint32_t v[32];glow_read(v);
    uint32_t value=color<0?0:CORNE_GLOW_ENABLED|(uint32_t)color;int rc=0;
    if(v[layer]!=value){v[layer]=value;rc=settings_save_one("corne_layer_glow/colors",v,sizeof(v));if(!rc)glow_publish(v);}
    k_mutex_unlock(&glow_writer);if(!rc)corne_glow_schedule();return rc;
}
int corne_layer_glow_reset(void);
int corne_layer_glow_reset(void){
    k_mutex_lock(&glow_writer,K_FOREVER);uint32_t v[32],empty[32]={0};glow_read(v);int rc=0;
    if(memcmp(v,empty,sizeof(v))){rc=settings_save_one("corne_layer_glow/colors",empty,sizeof(empty));if(!rc)glow_publish(empty);}
    k_mutex_unlock(&glow_writer);if(!rc)corne_glow_schedule();return rc;
}
#else
static atomic_t glow_rx_sequence;
void corne_glow_receive(uint32_t param,uint32_t color);
void corne_glow_receive(uint32_t param,uint32_t color){
    if(color!=0&&(!(color&CORNE_GLOW_ENABLED)||(color&0xc0000000u)))return;
    extern bool corne_activity_remote_allowed(void);if(!corne_activity_remote_allowed())return;
    uint32_t seq=param&0xffffu;atomic_val_t old;
    do{old=atomic_get(&glow_rx_sequence);uint32_t delta=(seq-((uint32_t)old&0xffffu))&0xffffu;
       if(old&&(!delta||delta>=0x8000u))return;
    }while(!atomic_cas(&glow_rx_sequence,old,(atomic_val_t)(seq|BIT(16))));
    if((uint32_t)atomic_set(&corne_glow_color,color)!=color)k_work_submit(&corne_right_static_work);
}
static void corne_glow_disconnect(void){atomic_set(&glow_rx_sequence,0);atomic_set(&corne_glow_color,0);k_work_submit(&corne_right_static_work);}
#endif
