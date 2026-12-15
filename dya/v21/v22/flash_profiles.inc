/* SPDX-License-Identifier: MIT. Independent flash profiles.
 * Existing animation worker, sleep rules and rail management are unchanged. */
#include "corne_v22.h"
#include <stdio.h>
#define FLASH_SCHEMA 1u
struct flash_record {uint32_t schema;int32_t v[CORNE_FLASH_FIELDS];};
static struct flash_record flash_profiles[CORNE_FLASH_PROFILES];
static struct k_spinlock flash_lock;
K_MUTEX_DEFINE(flash_writer);
static void refresh_battery_reminder(void);
static void reschedule_battery_reminder(void);
bool corne_flash_valid(unsigned i,const int32_t *v){
    if(i>=CORNE_FLASH_PROFILES)return false;
    if(i==6)return (v[0]==0||v[0]==1)&&v[1]>=1&&v[1]<=30&&
        (v[2]==0||v[2]==1)&&v[3]>=30000&&v[3]<=3600000&&
        !v[4]&&!v[5]&&!v[6];
    if(v[0]<0||v[0]>0xffffff||v[5]<1||v[5]>8||(v[6]!=0&&v[6]!=1))return false;
    for(unsigned j=1;j<=4;j++)if(v[j]<0||v[j]>2000)return false;
    /* Bound per-request time so one indication cannot monopolize LEDs. */
    return v[5]*(v[1]+v[2]+v[3]+v[4])<=16000;
}
static void flash_defaults(unsigned i,bool compiled,int32_t *v){
    if(i>=7u){const int32_t a[]={0xff9040,180,240,180,120,2,0};memcpy(v,a,sizeof(a));return;}
    if(i<4){
        int32_t style[CORNE_STYLE_COUNT];corne_style_get(compiled,style);
        v[0]=style[4+i];v[1]=style[8];v[2]=style[9];v[3]=style[10];
        v[4]=style[11];v[5]=style[12];v[6]=1;return;
    }
    if(i<6){
        const int32_t a[]={i==4?CONFIG_WS2812_WIDGET_BATTERY_COLOR_CRITICAL:CONFIG_WS2812_WIDGET_BATTERY_REMINDER_COLOR,
            CONFIG_WS2812_WIDGET_BATTERY_FADE_IN_MS,CONFIG_WS2812_WIDGET_BATTERY_HOLD_MS,
            CONFIG_WS2812_WIDGET_BATTERY_FADE_OUT_MS,CONFIG_WS2812_WIDGET_BATTERY_BLINK_PAUSE_MS,
            i==4?CONFIG_WS2812_WIDGET_BATTERY_CRITICAL_REPEAT_COUNT:CONFIG_WS2812_WIDGET_BATTERY_REMINDER_REPEAT_COUNT,1};
        memcpy(v,a,sizeof(a));return;
    }
    const int32_t a[]={1,CONFIG_WS2812_WIDGET_BATTERY_LEVEL_CRITICAL,
        IS_ENABLED(CONFIG_WS2812_WIDGET_BATTERY_REMINDER),CONFIG_WS2812_WIDGET_BATTERY_REMINDER_INTERVAL_MS,0,0,0};
    memcpy(v,a,sizeof(a));
}
static struct flash_record flash_read(unsigned i){
    k_spinlock_key_t key=k_spin_lock(&flash_lock);
    struct flash_record r=flash_profiles[i];k_spin_unlock(&flash_lock,key);return r;
}
static void flash_publish(unsigned i,const struct flash_record *r){
    k_spinlock_key_t key=k_spin_lock(&flash_lock);flash_profiles[i]=*r;k_spin_unlock(&flash_lock,key);
}
int corne_flash_get(unsigned i,bool defaults,int32_t *v){
    if(i>=CORNE_FLASH_PROFILES)return -ERANGE;
    struct flash_record r=flash_read(i);
    if(!defaults&&r.schema==FLASH_SCHEMA)memcpy(v,r.v,sizeof(r.v));
    else flash_defaults(i,defaults,v);
    return 0;
}
static int flash_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    unsigned i;char extra;
    if(sscanf(name,"p%u%c",&i,&extra)!=1||i>=CORNE_FLASH_PROFILES||len!=sizeof(struct flash_record))return 0;
    struct flash_record r={0};
    if(cb(arg,&r,sizeof(r))==(ssize_t)sizeof(r)&&r.schema==FLASH_SCHEMA&&corne_flash_valid(i,r.v))
        flash_publish(i,&r);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_flash_v22,"corne_flash2",NULL,flash_load,NULL,NULL);
static int flash_commit(unsigned i,const struct flash_record *r){
    char key[32];snprintf(key,sizeof(key),"corne_flash2/p%u",i);
    int rc=r->schema?settings_save_one(key,r,sizeof(*r)):settings_delete(key);
    if(!rc)flash_publish(i,r);
    return rc;
}
int corne_flash_set(unsigned i,const int32_t *v){
    if(!corne_flash_valid(i,v))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    struct flash_record next={.schema=FLASH_SCHEMA};memcpy(next.v,v,sizeof(next.v));
    k_mutex_lock(&flash_writer,K_FOREVER);
    struct flash_record before=flash_read(i);
    int rc=memcmp(&before,&next,sizeof(next))?flash_commit(i,&next):0;
    k_mutex_unlock(&flash_writer);
    if(!rc&&(i==5||i==6))reschedule_battery_reminder();
    return rc;
}
int corne_flash_reset(unsigned i){
    if(i>=CORNE_FLASH_PROFILES)return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&flash_writer,K_FOREVER);
    struct flash_record before=flash_read(i),next={0};
    int32_t compiled[CORNE_FLASH_FIELDS],fallback[CORNE_FLASH_FIELDS];
    flash_defaults(i,true,compiled);flash_defaults(i,false,fallback);
    /* Removing an override is sufficient only if legacy fallback matches
     * compiled defaults. Otherwise persist this profile's own defaults. */
    if(memcmp(compiled,fallback,sizeof(compiled))){
        next.schema=FLASH_SCHEMA;memcpy(next.v,compiled,sizeof(next.v));
    }
    int rc=memcmp(&before,&next,sizeof(next))?flash_commit(i,&next):0;
    k_mutex_unlock(&flash_writer);
    if(!rc&&(i==5||i==6))reschedule_battery_reminder();
    return rc;
}
static struct indicator_request corne_flash_apply(unsigned i,struct indicator_request request){
    int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(i,false,v);
    int32_t cols[3];corne_columns_get(CORNE_COL_FLASH_BASE+i,cols);
    request.column_mask=(uint8_t)cols[0];request.column_mask_set=true;
    request.color=hex_to_rgb(v[0]);request.fade_in_ms=v[1];request.hold_ms=v[2];
    request.fade_out_ms=v[3];request.gap_ms=v[4];request.repeat_count=(v[6]&&cols[0])?v[5]:0;
    return request;
}
static bool corne_low_battery_enabled(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[0];}
static int32_t corne_low_battery_threshold(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[1];}
static bool corne_low_battery_reminder_enabled(void){
    int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);
    if(!v[0]||!v[2])return false;
    corne_flash_get(5,false,v);return v[6]!=0;
}
static int32_t corne_low_battery_interval(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[3];}
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
/* One complete accepted request. No partial staging, token collision or
 * nine-command queue burst. Report EINPROGRESS before acknowledging. */
struct flash_command {unsigned index;bool reset;int32_t v[CORNE_FLASH_FIELDS];};
static struct flash_command flash_job;
static int32_t flash_result[CORNE_FLASH_PROFILES]={[0 ... CORNE_FLASH_PROFILES-1]=-EAGAIN};
static struct k_spinlock flash_result_lock;
static bool flash_busy;
extern bool corne_activity_note_remote(void);
extern bool corne_recovery_pending(void);
int corne_flash_remote_result(unsigned i){
    if(i>=CORNE_FLASH_PROFILES)return -ERANGE;
    k_spinlock_key_t k=k_spin_lock(&flash_result_lock);
    int rc=flash_result[i];k_spin_unlock(&flash_result_lock,k);return rc;
}
static void flash_worker(struct k_work *work){
    ARG_UNUSED(work);
    k_spinlock_key_t k=k_spin_lock(&flash_result_lock);
    struct flash_command c=flash_job;
    k_spin_unlock(&flash_result_lock,k);
    int rc=(!corne_recovery_pending()&&corne_activity_note_remote())?
        (c.reset?corne_flash_reset(c.index):corne_flash_set(c.index,c.v)):-EBUSY;
    k=k_spin_lock(&flash_result_lock);
    flash_result[c.index]=rc;flash_busy=false;k_spin_unlock(&flash_result_lock,k);
}
K_WORK_DEFINE(flash_work,flash_worker);
int corne_flash_remote_record(unsigned index,const int32_t *v,bool reset){
    if(index>=CORNE_FLASH_PROFILES||(!reset&&(!v||!corne_flash_valid(index,v))))return -ERANGE;
    if(corne_activity_sleep_transition()||corne_recovery_pending())return -EBUSY;
    k_spinlock_key_t k=k_spin_lock(&flash_result_lock);
    if(flash_busy){k_spin_unlock(&flash_result_lock,k);return -EBUSY;}
    flash_busy=true;flash_job=(struct flash_command){.index=index,.reset=reset};
    if(!reset)memcpy(flash_job.v,v,sizeof(flash_job.v));
    flash_result[index]=-EINPROGRESS;k_spin_unlock(&flash_result_lock,k);
    int rc=k_work_submit(&flash_work);
    if(rc<0){
        k=k_spin_lock(&flash_result_lock);flash_result[index]=rc;flash_busy=false;
        k_spin_unlock(&flash_result_lock,k);
    }
    return rc<0?rc:0;
}
/* Message commands are complete and serialized; publish the diagnostic
 * result after persistence, not merely after queue acceptance. */
int corne_flash_message_apply(unsigned i,const int32_t *v,bool reset);
int corne_flash_message_apply(unsigned i,const int32_t *v,bool reset){
    if(i>=CORNE_FLASH_PROFILES||(!reset&&(!v||!corne_flash_valid(i,v))))return -ERANGE;
    if(corne_activity_sleep_transition()||corne_recovery_pending())return -EBUSY;
    k_spinlock_key_t key=k_spin_lock(&flash_result_lock);
    if(flash_busy){k_spin_unlock(&flash_result_lock,key);return -EBUSY;}
    flash_busy=true;flash_result[i]=-EINPROGRESS;k_spin_unlock(&flash_result_lock,key);
    int rc=reset?corne_flash_reset(i):corne_flash_set(i,v);
    key=k_spin_lock(&flash_result_lock);
    flash_result[i]=rc;flash_busy=false;k_spin_unlock(&flash_result_lock,key);
    return rc;
}

#endif
