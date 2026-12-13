/* SPDX-License-Identifier: MIT
 * Studio access to existing display timeout and temporary indicator switches.
 * Only explicit RPC saves write settings; physical controls remain volatile.
 * No new periodic work, no changes to the original power/animation engines. */
#define CORNE_WIDGET_POLICY_VALUES 3u
int corne_widget_policy_get(unsigned view,int32_t *v);
int corne_widget_policy_set(const int32_t *v);
int corne_widget_policy_reset(void);
int corne_widget_policy_remote(uint32_t packed);
static const int32_t corne_policy_defaults[CORNE_WIDGET_POLICY_VALUES]={
    IS_ENABLED(CONFIG_WS2812_IDLE_TIMER),CONFIG_WS2812_IDLE_TIMEOUT_MINUTES,
    IS_ENABLED(CONFIG_WS2812_WIDGET_ENABLED_ON_START)};
static int32_t corne_policy_saved[CORNE_WIDGET_POLICY_VALUES];
static bool corne_policy_has_saved;
K_MUTEX_DEFINE(corne_policy_writer);
static bool corne_policy_valid(const int32_t *v){
    return (v[0]==0||v[0]==1)&&v[1]>=1&&v[1]<=60&&(v[2]==0||v[2]==1);
}
int corne_widget_policy_get(unsigned view,int32_t *v){
    if(view>2)return -EINVAL;
    unsigned key=irq_lock();
    if(view==0){v[0]=idle_timer_enabled;v[1]=idle_timeout_minutes;v[2]=widget_enabled;}
    else memcpy(v,view==2&&corne_policy_has_saved?corne_policy_saved:corne_policy_defaults,sizeof(corne_policy_saved));
    irq_unlock(key);return 0;
}
static void corne_policy_publish_saved(const int32_t *v,bool present){
    unsigned key=irq_lock();memcpy(corne_policy_saved,v,sizeof(corne_policy_saved));corne_policy_has_saved=present;irq_unlock(key);
}
static int corne_policy_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    if(strcmp(name,"values")||len!=sizeof(corne_policy_saved))return 0;
    int32_t v[CORNE_WIDGET_POLICY_VALUES];
    if(cb(arg,v,sizeof(v))!=(ssize_t)sizeof(v)||!corne_policy_valid(v))return 0;
    corne_policy_publish_saved(v,true);
    /* Ordinary settings loader runs before the delayed widget init thread.
     * Do not call any display/rail function or schedule work while loading. */
    unsigned key=irq_lock();idle_timer_enabled=v[0];idle_timeout_minutes=v[1];widget_enabled=v[2];irq_unlock(key);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_widget_policy,"corne_widget_policy1",NULL,corne_policy_load,NULL,NULL);
int corne_widget_policy_set(const int32_t *v){
    if(!corne_policy_valid(v))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&corne_policy_writer,K_FOREVER);
    int rc=0;int32_t saved[CORNE_WIDGET_POLICY_VALUES],old[CORNE_WIDGET_POLICY_VALUES];
    corne_widget_policy_get(2,saved);
    if(memcmp(saved,v,sizeof(saved))){
        bool stock=!memcmp(v,corne_policy_defaults,sizeof(saved));
        rc=stock?settings_delete("corne_widget_policy1/values"):settings_save_one("corne_widget_policy1/values",v,sizeof(saved));
        if(rc)goto done;
        corne_policy_publish_saved(v,!stock);
    }
    /* A persistence success followed by sleep is reported as a partial
     * success: saved view remains readable, current view is unchanged. */
    if(corne_activity_sleep_transition()){rc=-EBUSY;goto done;}
    corne_widget_policy_get(0,old);
    if(old[0]!=v[0]||old[1]!=v[1]){
        unsigned key=irq_lock();idle_timer_enabled=v[0];idle_timeout_minutes=v[1];irq_unlock(key);
        if(v[0])ws2812_idle_timer_reset();
        else{k_work_cancel_delayable(&idle_work);(void)ws2812_set_idle_display_local(false);}
    }
    if(old[2]!=v[2])ws2812_set_indication_enabled(v[2]);
done:k_mutex_unlock(&corne_policy_writer);return rc;
}
int corne_widget_policy_reset(void){return corne_widget_policy_set(corne_policy_defaults);}
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
struct corne_policy_job {int32_t v[CORNE_WIDGET_POLICY_VALUES];};
K_MSGQ_DEFINE(corne_policy_queue,sizeof(struct corne_policy_job),4,4);
static void corne_policy_work_fn(struct k_work *work){
    ARG_UNUSED(work);struct corne_policy_job j;
    while(k_msgq_get(&corne_policy_queue,&j,K_NO_WAIT)==0)(void)corne_widget_policy_set(j.v);
}
K_WORK_DEFINE(corne_policy_work,corne_policy_work_fn);
int corne_widget_policy_remote(uint32_t packed){
    struct corne_policy_job j={{packed&1u,(packed>>1)&63u,(packed>>7)&1u}};
    if((packed&~255u)||!corne_policy_valid(j.v))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    int rc=k_msgq_put(&corne_policy_queue,&j,K_NO_WAIT);if(rc)return rc;
    rc=k_work_submit(&corne_policy_work);return rc<0?rc:0;
}
#endif
