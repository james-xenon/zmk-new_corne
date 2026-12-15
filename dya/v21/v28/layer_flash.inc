/* SPDX-License-Identifier: MIT. Central routing table; no new split RPC. */
#include "corne_layer_flash_map.h"

#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static uint8_t corne_layer_flash_routes[CORNE_LAYER_FLASH_COUNT*2];
static bool corne_layer_flash_loaded_v2;
static struct k_spinlock corne_layer_flash_lock;
K_MUTEX_DEFINE(corne_layer_flash_writer);

static unsigned corne_layer_flash_route(unsigned layer, bool on) {
    if(layer >= CORNE_LAYER_FLASH_COUNT)return CORNE_LAYER_FLASH_INHERIT;
    k_spinlock_key_t key=k_spin_lock(&corne_layer_flash_lock);
    unsigned route=corne_layer_flash_routes[2*layer+(on?0:1)];
    k_spin_unlock(&corne_layer_flash_lock,key);
    return route;
}
static void corne_layer_flash_snapshot(uint8_t *out) {
    k_spinlock_key_t key=k_spin_lock(&corne_layer_flash_lock);
    memcpy(out,corne_layer_flash_routes,sizeof(corne_layer_flash_routes));
    k_spin_unlock(&corne_layer_flash_lock,key);
}
static void corne_layer_flash_publish(const uint8_t *values) {
    k_spinlock_key_t key=k_spin_lock(&corne_layer_flash_lock);
    memcpy(corne_layer_flash_routes,values,sizeof(corne_layer_flash_routes));
    k_spin_unlock(&corne_layer_flash_lock,key);
}
static int corne_layer_flash_load(const char *name,size_t len,settings_read_cb cb,void *arg) {
    uint8_t values[CORNE_LAYER_FLASH_COUNT*2];
    if(!strcmp(name,"map2")&&len==sizeof(values)){
        if(cb(arg,values,sizeof(values))!=(ssize_t)sizeof(values))return 0;
        for(unsigned i=0;i<sizeof(values);i++)if(!corne_layer_flash_value_valid(values[i]))return 0;
        corne_layer_flash_loaded_v2=true;corne_layer_flash_publish(values);
    }else if(!strcmp(name,"map")&&len==CORNE_LAYER_FLASH_COUNT&&!corne_layer_flash_loaded_v2){
        uint8_t old[CORNE_LAYER_FLASH_COUNT];
        if(cb(arg,old,sizeof(old))!=(ssize_t)sizeof(old))return 0;
        for(unsigned i=0;i<sizeof(old);i++){
            if(!corne_layer_flash_byte_valid(old[i]))return 0;
            values[2*i]=corne_layer_flash_unpack(old[i],true);
            values[2*i+1]=corne_layer_flash_unpack(old[i],false);
        }
        corne_layer_flash_publish(values);
    }
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_layer_flash_v28,"corne_layer_flash",NULL,corne_layer_flash_load,NULL,NULL);
int corne_layer_flash_page(unsigned page,int32_t *out);
int corne_layer_flash_page(unsigned page,int32_t *out) {
    if(page>1)return -ERANGE;
    uint8_t values[CORNE_LAYER_FLASH_COUNT*2];
    corne_layer_flash_snapshot(values);
    for(unsigned i=0;i<16;i++){
        unsigned j=(page*16+i)*2;
        if(values[j]>7u||values[j+1]>7u)return -ENOTSUP;
        out[i]=corne_layer_flash_pack(values[j],values[j+1]);
    }
    return 0;
}
int corne_layer_flash_page2(unsigned page,int32_t *out);
int corne_layer_flash_page2(unsigned page,int32_t *out){
    if(page>1)return -ERANGE;
    uint8_t values[CORNE_LAYER_FLASH_COUNT*2];corne_layer_flash_snapshot(values);
    for(unsigned i=0;i<16;i++){unsigned j=(page*16+i)*2;out[i]=((unsigned)values[j]<<8)|values[j+1];}
    return 0;
}
int corne_layer_flash_set(unsigned layer,unsigned on,unsigned off);
int corne_layer_flash_set(unsigned layer,unsigned on,unsigned off) {
    if(layer>=CORNE_LAYER_FLASH_COUNT||!corne_layer_flash_value_valid(on)||
       !corne_layer_flash_value_valid(off))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&corne_layer_flash_writer,K_FOREVER);
    uint8_t values[CORNE_LAYER_FLASH_COUNT*2];
    corne_layer_flash_snapshot(values);
    int rc=0;
    if(values[2*layer]!=on||values[2*layer+1]!=off) {
        values[2*layer]=on;values[2*layer+1]=off;
        rc=settings_save_one("corne_layer_flash/map2",values,sizeof(values));
        if(!rc)corne_layer_flash_publish(values);
    }
    k_mutex_unlock(&corne_layer_flash_writer);
    return rc;
}
int corne_layer_flash_reset(void);
int corne_layer_flash_reset(void) {
    k_mutex_lock(&corne_layer_flash_writer,K_FOREVER);
    uint8_t values[CORNE_LAYER_FLASH_COUNT*2],empty[CORNE_LAYER_FLASH_COUNT*2]={0};
    corne_layer_flash_snapshot(values);
    int rc=0;
    if(memcmp(values,empty,sizeof(values))){
        /* Persist empty v2 so legacy data cannot resurrect on reboot. */
        rc=settings_save_one("corne_layer_flash/map2",empty,sizeof(empty));
        if(!rc)corne_layer_flash_publish(empty);
    }
    k_mutex_unlock(&corne_layer_flash_writer);
    return rc;
}
#endif

/* Both halves already support the same independently persisted profiles.
 * The existing GLOBAL behavior forwards this profile ID along with the
 * original layer event. No new characteristic or flash write on keypress. */
void corne_apply_flash_profile(unsigned profile);
void corne_apply_flash_profile(unsigned profile) {
#if IS_ENABLED(CONFIG_WS2812_WIDGET_SHOW_LAYER_CHANGE)
    if(profile<CORNE_FLASH_PROFILES&&profile!=6u) {
        last_layer_indication_ms=k_uptime_get();
        enqueue_indicator(corne_flash_apply(profile,make_layer_request(true)),false);
    }
#else
    ARG_UNUSED(profile);
#endif
}
