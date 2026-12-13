/* SPDX-License-Identifier: MIT
 * Style preferences only. Existing widget owns rendering, rail and timers.
 * No timer or flash write during ordinary use. A peer command updates RAM;
 * explicit persistence is handled by a separate work item on that half. */
#define CORNE_STYLE_COUNT 13u
static const int32_t corne_style_defaults[CORNE_STYLE_COUNT]={
    PERSISTENT_LAYER_COLOR,PERSISTENT_LAYER_COLOR,PERSISTENT_LAYER_COLOR,PERSISTENT_LAYER_COLOR,
    CONFIG_WS2812_WIDGET_LAYER_COLOR_ON,CONFIG_WS2812_WIDGET_LAYER_COLOR_OFF,
    CONFIG_WS2812_WIDGET_LAYER_COLOR_MANUAL,WS2812_WIDGET_LAYER_COLOR_MANUAL_ORANGE,
    CONFIG_WS2812_WIDGET_LAYER_FADE_IN_MS,CONFIG_WS2812_WIDGET_LAYER_HOLD_MS,
    CONFIG_WS2812_WIDGET_LAYER_FADE_OUT_MS,CONFIG_WS2812_WIDGET_LAYER_BLINK_PAUSE_MS,
    CONFIG_WS2812_WIDGET_LAYER_REPEAT_COUNT};
static int32_t corne_style_values[CORNE_STYLE_COUNT];
static bool corne_style_initialized;
static struct k_spinlock corne_style_lock;
K_MUTEX_DEFINE(corne_style_writer);
static bool corne_style_valid(unsigned i,int32_t v){
    if(i>=CORNE_STYLE_COUNT)return false;
    if(i<8)return v>=0&&v<=0xffffff;
    if(i<12)return v>=0&&v<=2000;
    return v>=1&&v<=4;
}
static void corne_style_snapshot(int32_t *v){
    k_spinlock_key_t k=k_spin_lock(&corne_style_lock);
    memcpy(v,corne_style_initialized?corne_style_values:corne_style_defaults,sizeof(corne_style_values));
    k_spin_unlock(&corne_style_lock,k);
}
static void corne_style_publish(const int32_t *v){
    k_spinlock_key_t k=k_spin_lock(&corne_style_lock);
    memcpy(corne_style_values,v,sizeof(corne_style_values));corne_style_initialized=true;
    k_spin_unlock(&corne_style_lock,k);
}
int corne_style_get(bool defaults,int32_t *v){
    if(defaults)memcpy(v,corne_style_defaults,sizeof(corne_style_defaults));else corne_style_snapshot(v);
    return 0;
}
static int corne_style_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    if(strcmp(name,"values")||len!=sizeof(corne_style_values))return 0;
    int32_t v[CORNE_STYLE_COUNT];if(cb(arg,v,sizeof(v))!=(ssize_t)sizeof(v))return 0;
    for(unsigned i=0;i<CORNE_STYLE_COUNT;i++)if(!corne_style_valid(i,v[i]))return 0;
    corne_style_publish(v);return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_style_v21,"corne_style1",NULL,corne_style_load,NULL,NULL);
static int corne_style_commit(const int32_t *v){
    int rc=!memcmp(v,corne_style_defaults,sizeof(corne_style_values))?
        settings_delete("corne_style1/values"):settings_save_one("corne_style1/values",v,sizeof(corne_style_values));
    return rc;
}
int corne_style_set(unsigned i,int32_t value){
    if(!corne_style_valid(i,value))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&corne_style_writer,K_FOREVER);
    int32_t v[CORNE_STYLE_COUNT];corne_style_snapshot(v);int rc=0;
    if(v[i]!=value){v[i]=value;rc=corne_style_commit(v);if(!rc)corne_style_publish(v);}
    k_mutex_unlock(&corne_style_writer);
    if(!rc&&i<4)ws2812_request_static_sync(false);
    return rc;
}
int corne_style_reset(void){
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&corne_style_writer,K_FOREVER);
    int32_t v[CORNE_STYLE_COUNT];corne_style_snapshot(v);int rc=0;
    if(memcmp(v,corne_style_defaults,sizeof(v))){rc=corne_style_commit(corne_style_defaults);if(!rc)corne_style_publish(corne_style_defaults);}
    k_mutex_unlock(&corne_style_writer);if(!rc)ws2812_request_static_sync(false);return rc;
}
/* A remote request must not wait on flash from the split RX thread. The
 * queued job applies one field and reports actual state via peer readback.
 * Queue depth is bounded; no retries/background polling. */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
struct corne_style_job {unsigned index;int32_t value;};
K_MSGQ_DEFINE(corne_style_queue,sizeof(struct corne_style_job),16,4);
static void corne_style_work_fn(struct k_work *work){
    ARG_UNUSED(work);struct corne_style_job j;
    while(k_msgq_get(&corne_style_queue,&j,K_NO_WAIT)==0){
        if(j.index==UINT8_MAX)(void)corne_style_reset();else (void)corne_style_set(j.index,j.value);
    }
}
K_WORK_DEFINE(corne_style_work,corne_style_work_fn);
int corne_style_remote(unsigned i,int32_t value){
    if(i!=UINT8_MAX&&!corne_style_valid(i,value))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    struct corne_style_job j={i,value};int rc=k_msgq_put(&corne_style_queue,&j,K_NO_WAIT);
    if(rc)return rc;rc=k_work_submit(&corne_style_work);return rc<0?rc:0;
}
#endif
static struct led_rgb corne_style_color(uint8_t layer,struct led_rgb fallback){
    unsigned i=layer==2?0:layer==3?1:layer==7?2:layer==8?3:CORNE_STYLE_COUNT;
    if(i>=4)return fallback;
    int32_t v[CORNE_STYLE_COUNT];corne_style_snapshot(v);return hex_to_rgb(v[i]);
}
static struct indicator_request corne_style_request(enum indicator_kind kind,unsigned color){
    int32_t v[CORNE_STYLE_COUNT];corne_style_snapshot(v);
    return (struct indicator_request){.kind=kind,.color=hex_to_rgb(v[color]),.fade_in_ms=v[8],.hold_ms=v[9],.fade_out_ms=v[10],.gap_ms=v[11],.repeat_count=v[12]};
}
static uint32_t corne_style_manual_color(bool orange){
    int32_t v[CORNE_STYLE_COUNT];corne_style_snapshot(v);return v[orange?7:6];
}
