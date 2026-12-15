/* SPDX-License-Identifier: MIT. Optional event -> visual profile routing.
 * Central only. No input interception, no behavior queue insertion, no
 * settings writes or blocking operations in an input-event callback. */
#include "corne_event_flash.h"
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static uint8_t event_routes[CORNE_EVENT_ROUTES*CORNE_EVENT_BYTES];
static atomic_t event_routes_active,event_pending_profile;
static struct k_spinlock event_routes_lock;
K_MUTEX_DEFINE(event_routes_writer);
static bool suppress_window_active(void);
static void event_routes_read(uint8_t *out){
    k_spinlock_key_t k=k_spin_lock(&event_routes_lock);
    memcpy(out,event_routes,sizeof(event_routes));k_spin_unlock(&event_routes_lock,k);
}
static void event_routes_publish(const uint8_t *v){
    bool active=false;for(unsigned i=0;i<CORNE_EVENT_ROUTES;i++)if(v[i*CORNE_EVENT_BYTES]){active=true;break;}
    k_spinlock_key_t k=k_spin_lock(&event_routes_lock);
    memcpy(event_routes,v,sizeof(event_routes));atomic_set(&event_routes_active,active);
    atomic_set(&event_pending_profile,0);k_spin_unlock(&event_routes_lock,k);
}
static int event_routes_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    uint8_t v[sizeof(event_routes)];
    if(!strcmp(name,"map")&&len==sizeof(v)&&cb(arg,v,sizeof(v))==(ssize_t)sizeof(v)&&corne_event_table_valid(v))event_routes_publish(v);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_event_routes,"corne_event_flash",NULL,event_routes_load,NULL,NULL);
static void event_flash_work_fn(struct k_work *work){
    ARG_UNUSED(work);
    unsigned pending=(unsigned)atomic_set(&event_pending_profile,0);
    if(!pending||!initialized||corne_activity_sleep_transition()||suppress_window_active())return;
    unsigned profile=pending-1u;
    corne_apply_flash_profile(profile);
    struct zmk_behavior_binding binding={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(ws2812_lsync)),.param1=0x100u+profile,.param2=0};
    struct zmk_behavior_binding_event event={.position=0,.timestamp=k_uptime_get()};
    /* Existing global command; this is best-effort visual feedback, not
     * a control-plane write. Never retry or block ordinary input. */
    (void)zmk_split_central_invoke_behavior(0,&binding,event,true);
}
K_WORK_DELAYABLE_DEFINE(event_flash_work,event_flash_work_fn);
void corne_event_flash(unsigned kind,uint32_t id);
void corne_event_flash(unsigned kind,uint32_t id){
    if(!atomic_get(&event_routes_active)||!initialized)return;
    k_spinlock_key_t k=k_spin_lock(&event_routes_lock);
    int i=corne_event_find(event_routes,kind,id);
    if(i>=0)atomic_set(&event_pending_profile,event_routes[i*CORNE_EVENT_BYTES+1]+1u);
    k_spin_unlock(&event_routes_lock,k);
    /* Bounded visual traffic during rapid typing: latest routed event wins.
     * k_work_schedule does not postpone a pending deadline. */
    if(i>=0)(void)k_work_schedule(&event_flash_work,K_MSEC(60));
}
int corne_event_flash_page(unsigned page,int32_t *out);
int corne_event_flash_page(unsigned page,int32_t *out){
    if(page>=(CORNE_EVENT_ROUTES+CORNE_EVENT_PAGE_ROWS-1u)/CORNE_EVENT_PAGE_ROWS)return -ERANGE;
    uint8_t v[sizeof(event_routes)];event_routes_read(v);
    for(unsigned i=0;i<CORNE_EVENT_PAGE_ROWS;i++){
        unsigned slot=page*CORNE_EVENT_PAGE_ROWS+i;
        const uint8_t *r=slot<CORNE_EVENT_ROUTES?v+slot*CORNE_EVENT_BYTES:NULL;
        out[i*3]=r?r[0]:0;out[i*3+1]=r?(int32_t)corne_event_id(r):0;out[i*3+2]=r?r[1]:0;
    }return 0;
}
int corne_event_flash_set(unsigned slot,unsigned kind,uint32_t id,unsigned profile);
int corne_event_flash_set(unsigned slot,unsigned kind,uint32_t id,unsigned profile){
    if(slot>=CORNE_EVENT_ROUTES||!corne_event_valid(kind,id,profile))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&event_routes_writer,K_FOREVER);uint8_t v[sizeof(event_routes)];event_routes_read(v);
    int existing=corne_event_find(v,kind,id),rc=0;
    if(existing>=0&&(unsigned)existing!=slot){rc=-EEXIST;goto done;}
    uint8_t row[CORNE_EVENT_BYTES];corne_event_pack(row,kind,id,profile);
    if(memcmp(v+slot*CORNE_EVENT_BYTES,row,sizeof(row))){
        memcpy(v+slot*CORNE_EVENT_BYTES,row,sizeof(row));
        rc=settings_save_one("corne_event_flash/map",v,sizeof(v));if(!rc)event_routes_publish(v);
    }
done:k_mutex_unlock(&event_routes_writer);return rc;
}
int corne_event_flash_reset(void);
int corne_event_flash_reset(void){
    k_mutex_lock(&event_routes_writer,K_FOREVER);uint8_t v[sizeof(event_routes)];event_routes_read(v);
    int rc=0;
    if(atomic_get(&event_routes_active)){memset(v,0,sizeof(v));rc=settings_save_one("corne_event_flash/map",v,sizeof(v));if(!rc)event_routes_publish(v);}
    atomic_set(&event_pending_profile,0);(void)k_work_cancel_delayable(&event_flash_work);
    k_mutex_unlock(&event_routes_writer);return rc;
}
#endif
