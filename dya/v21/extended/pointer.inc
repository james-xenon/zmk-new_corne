/* SPDX-License-Identifier: MIT -- included by native two-axis mouse behavior.
 * No new timer, no adjustment of raw press/release vectors. Scale the
 * existing movement calculation, preserving cancellation on release. */
#include <zephyr/settings/settings.h>
#include <string.h>
#include "corne_v21.h"
#define CORNE_POINTER_VALUES 4u
static const struct device *const pointer_devices[]={DEVICE_DT_GET(DT_NODELABEL(mmv)),DEVICE_DT_GET(DT_NODELABEL(msc))};
static struct {bool changed;int32_t v[CORNE_POINTER_VALUES];} pointer_rows[2];
static struct k_spinlock pointer_lock;
K_MUTEX_DEFINE(pointer_write_lock);
static bool pointer_valid(const int32_t *v){return v[0]>=25&&v[0]<=300&&v[1]>=0&&v[1]<=2&&v[2]>=0&&v[2]<=5000&&v[3]>=0&&v[3]<=1000;}
static void pointer_defaults(unsigned i,int32_t *v){
    const struct behavior_input_two_axis_config *c=pointer_devices[i]->config;
    v[0]=100;v[1]=c->acceleration_exponent;v[2]=c->time_to_max_speed_ms;v[3]=c->delay_ms;
}
int corne_pointer_get(unsigned i,bool defaults,int32_t *v){
    if(i>=2)return -ENOENT;
    pointer_defaults(i,v);
    k_spinlock_key_t k=k_spin_lock(&pointer_lock);
    if(!defaults&&pointer_rows[i].changed)memcpy(v,pointer_rows[i].v,sizeof(pointer_rows[i].v));
    k_spin_unlock(&pointer_lock,k);return 0;
}
static void pointer_publish(unsigned i,bool changed,const int32_t *v){
    k_spinlock_key_t k=k_spin_lock(&pointer_lock);if(v)memcpy(pointer_rows[i].v,v,sizeof(pointer_rows[i].v));
    pointer_rows[i].changed=changed;k_spin_unlock(&pointer_lock,k);
}
static const char *const pointer_keys[]={"corne_ptr1/move","corne_ptr1/scroll"};
static int pointer_load(const char *name,size_t len,settings_read_cb read_cb,void *arg){
    unsigned i=!strcmp(name,"move")?0:!strcmp(name,"scroll")?1:2;
    if(i>=2||len!=sizeof(pointer_rows[i].v))return 0;
    int32_t v[CORNE_POINTER_VALUES];
    if(read_cb(arg,v,sizeof(v))==(ssize_t)sizeof(v)&&pointer_valid(v))pointer_publish(i,true,v);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_pointer_v21,"corne_ptr1",NULL,pointer_load,NULL,NULL);
extern bool corne_activity_sleep_transition(void);
int corne_pointer_set(unsigned i,const int32_t *v){
    if(i>=2)return -ENOENT;
    if(!pointer_valid(v))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&pointer_write_lock,K_FOREVER);
    int32_t stock[CORNE_POINTER_VALUES],current[CORNE_POINTER_VALUES];pointer_defaults(i,stock);corne_pointer_get(i,false,current);
    int rc=0;bool reset=!memcmp(v,stock,sizeof(stock));
    if(memcmp(v,current,sizeof(current))){
        rc=reset?settings_delete(pointer_keys[i]):settings_save_one(pointer_keys[i],v,sizeof(stock));
        if(!rc)pointer_publish(i,!reset,v);
    }
    k_mutex_unlock(&pointer_write_lock);return rc;
}
int corne_pointer_reset(void){
    int32_t v[CORNE_POINTER_VALUES];
    for(unsigned i=0;i<2;i++){pointer_defaults(i,v);int rc=corne_pointer_set(i,v);if(rc)return rc;}
    return 0;
}
static const struct behavior_input_two_axis_config *pointer_snapshot(const struct device *dev,struct behavior_input_two_axis_config *copy){
    const struct behavior_input_two_axis_config *stock=dev->config;
    unsigned i=dev==pointer_devices[0]?0:dev==pointer_devices[1]?1:2;
    if(i>=2)return stock;
    int32_t v[CORNE_POINTER_VALUES];
    k_spinlock_key_t k=k_spin_lock(&pointer_lock);bool changed=pointer_rows[i].changed;
    if(changed)memcpy(v,pointer_rows[i].v,sizeof(v));k_spin_unlock(&pointer_lock,k);
    if(!changed)return stock;
    *copy=*stock;copy->corne_scale_percent=v[0];copy->acceleration_exponent=v[1];
    copy->time_to_max_speed_ms=v[2];copy->delay_ms=v[3];return copy;
}
