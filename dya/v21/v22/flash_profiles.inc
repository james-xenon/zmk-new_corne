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
    if(!rc&&i==6)refresh_battery_reminder();
    return rc;
}
int corne_flash_reset(unsigned i){
    if(i>=CORNE_FLASH_PROFILES)return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&flash_writer,K_FOREVER);
    struct flash_record before=flash_read(i),empty={0};
    int rc=before.schema?flash_commit(i,&empty):0;
    k_mutex_unlock(&flash_writer);
    if(!rc&&i==6)refresh_battery_reminder();
    return rc;
}
static struct indicator_request corne_flash_apply(unsigned i,struct indicator_request request){
    int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(i,false,v);
    request.color=hex_to_rgb(v[0]);request.fade_in_ms=v[1];request.hold_ms=v[2];
    request.fade_out_ms=v[3];request.gap_ms=v[4];request.repeat_count=v[6]?v[5]:0;
    return request;
}
static bool corne_low_battery_enabled(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[0];}
static int32_t corne_low_battery_threshold(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[1];}
static bool corne_low_battery_reminder_enabled(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[0]&&v[2];}
static int32_t corne_low_battery_interval(void){int32_t v[CORNE_FLASH_FIELDS];corne_flash_get(6,false,v);return v[3];}
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
struct flash_command{uint8_t index,field;uint16_t token;int32_t value;};
struct flash_stage{uint8_t mask;bool started;uint16_t token;int32_t v[CORNE_FLASH_FIELDS];};
static struct flash_stage flash_stages[CORNE_FLASH_PROFILES];
static int32_t flash_result[CORNE_FLASH_PROFILES]={-EAGAIN,-EAGAIN,-EAGAIN,-EAGAIN,-EAGAIN,-EAGAIN,-EAGAIN};
static struct k_spinlock flash_result_lock;
K_MSGQ_DEFINE(flash_queue,sizeof(struct flash_command),16,4);
static void flash_set_result(unsigned i,int rc){
    k_spinlock_key_t k=k_spin_lock(&flash_result_lock);flash_result[i]=rc;k_spin_unlock(&flash_result_lock,k);
}
int corne_flash_remote_result(unsigned i){if(i>=CORNE_FLASH_PROFILES)return -ERANGE;k_spinlock_key_t k=k_spin_lock(&flash_result_lock);int rc=flash_result[i];k_spin_unlock(&flash_result_lock,k);return rc;}
static void flash_worker(struct k_work *work){
    ARG_UNUSED(work);struct flash_command c;
    while(k_msgq_get(&flash_queue,&c,K_NO_WAIT)==0){
        struct flash_stage *s=&flash_stages[c.index];
        if(c.field==13){s->mask=0;s->started=true;s->token=c.token;flash_set_result(c.index,-EINPROGRESS);}
        else if(c.field==14){s->started=false;flash_set_result(c.index,corne_flash_reset(c.index));}
        else if(c.field==15){
            int rc=s->started&&s->token==c.token&&s->mask==0x7f?corne_flash_set(c.index,s->v):-EINVAL;
            s->started=false;s->mask=0;flash_set_result(c.index,rc);
        }else if(s->started&&s->token==c.token){s->v[c.field]=c.value;s->mask|=BIT(c.field);}
    }
}
K_WORK_DEFINE(flash_work,flash_worker);
int corne_flash_remote(unsigned index,unsigned field,unsigned token,int32_t value){
    if(index>=CORNE_FLASH_PROFILES||(field>=CORNE_FLASH_FIELDS&&(field<13||field>15))||!token||token>511)return -ERANGE;
    struct flash_command c={index,field,token,value};int rc=k_msgq_put(&flash_queue,&c,K_NO_WAIT);
    if(rc){flash_set_result(index,rc);return rc;}
    rc=k_work_submit(&flash_work);return rc<0?rc:0;
}
#endif
