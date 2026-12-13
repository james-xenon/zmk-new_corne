/* SPDX-License-Identifier: MIT. Negotiated link parameters and guarded latency
 * changes. Only the central sets either link's parameters. The right shares
 * the negotiated split value. A saved preference is tried at most once/boot;
 * reconnect after failure uses the unmodified stock connection policy. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include "corne_final_api.h"
extern struct bt_conn *corne_radio_link_get(unsigned i);
extern bool corne_activity_sleep_transition(void);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
extern bool corne_recovery_pending(void);
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define LINK_COUNT 2u
#else
#define LINK_COUNT 1u
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
/* phase: 0 idle, 1 unconfirmed manual trial, 2 confirmed, 3 fallback,
 * 4 rollback requested, 5 automatic saved-preference trial. */
struct link_control {
    int32_t saved,requested,status,phase;
    bool attempted;
    struct bt_conn *trial_conn;
    struct bt_le_conn_param previous;
    int64_t deadline;
};
static struct link_control links[2]={{.saved=-1,.requested=-1},{.saved=-1,.requested=-1}};
static const char *const keys[]={"corne_latency1/host","corne_latency1/split"};
static atomic_t ready,may_auto[2];
K_MUTEX_DEFINE(link_mutex);
static void service(unsigned i);
static void work0(struct k_work *w){ARG_UNUSED(w);service(0);}
static void work1(struct k_work *w){ARG_UNUSED(w);service(1);}
K_WORK_DELAYABLE_DEFINE(link_work0,work0);
K_WORK_DELAYABLE_DEFINE(link_work1,work1);
static struct k_work_delayable *const works[]={&link_work0,&link_work1};
static void clear_trial(struct link_control *s){if(s->trial_conn){bt_conn_unref(s->trial_conn);s->trial_conn=NULL;}s->deadline=0;}
static bool trial_info(struct link_control *s,struct bt_conn_info *info){return s->trial_conn&&!bt_conn_get_info(s->trial_conn,info)&&info->state==BT_CONN_STATE_CONNECTED;}
static int begin_locked(unsigned i,int32_t v,bool automatic){
    struct link_control *s=&links[i];struct bt_conn_info info;
    if(s->trial_conn)return -EBUSY;
    if(corne_activity_sleep_transition()||corne_recovery_pending())return -EBUSY;
    struct bt_conn *c=corne_radio_link_get(i);if(!c)return -ENOTCONN;
    int rc=bt_conn_get_info(c,&info);
    if(!rc&&info.state!=BT_CONN_STATE_CONNECTED)rc=-ENOTCONN;
    if(!rc&&!corne_latency_valid(v,info.le.interval,info.le.timeout))rc=-ERANGE;
    if(rc){bt_conn_unref(c);return rc;}
    s->previous=(struct bt_le_conn_param){.interval_min=info.le.interval,.interval_max=info.le.interval,.latency=info.le.latency,.timeout=info.le.timeout};
    struct bt_le_conn_param p=s->previous;p.latency=(uint16_t)v;
    s->attempted=true;atomic_clear(&may_auto[i]);s->requested=v;s->status=0;
    if(info.le.latency!=v)rc=bt_conn_le_param_update(c,&p);
    if(rc){s->phase=3;s->status=rc;bt_conn_unref(c);return rc;}
    s->trial_conn=c;s->phase=automatic?5:1;s->deadline=k_uptime_get()+CORNE_LATENCY_LEASE_MS;
    k_work_reschedule(works[i],K_MSEC(CORNE_LATENCY_LEASE_MS));return 0;
}
/* Keep the reference to the original connection, not whichever profile is
 * selected later. Verify the rollback, otherwise reconnect with stock policy. */
static void rollback_locked(unsigned i,int status){
    struct link_control *s=&links[i];struct bt_conn_info info;s->status=status;
    if(!trial_info(s,&info)){s->phase=3;clear_trial(s);return;}
    if(info.le.latency==s->previous.latency && info.le.interval==s->previous.interval_min && info.le.timeout==s->previous.timeout){if(s->requested!=s->previous.latency)(void)bt_conn_disconnect(s->trial_conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);s->phase=3;clear_trial(s);return;}
    int rc=bt_conn_le_param_update(s->trial_conn,&s->previous);
    if(rc){s->status=rc;(void)bt_conn_disconnect(s->trial_conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);s->phase=3;clear_trial(s);return;}
    s->phase=4;s->deadline=k_uptime_get()+10000;k_work_reschedule(works[i],K_SECONDS(10));
}
static void service(unsigned i){
    if(!atomic_get(&ready))return;
    k_mutex_lock(&link_mutex,K_FOREVER);struct link_control *s=&links[i];
    if(s->trial_conn){
        struct bt_conn_info info;
        if(!trial_info(s,&info)){s->status=-ENOTCONN;s->phase=3;clear_trial(s);}
        else if(k_uptime_get()<s->deadline){k_work_reschedule(works[i],K_MSEC(s->deadline-k_uptime_get()));}
        else if(s->phase==4){
            if(info.le.latency!=s->previous.latency||info.le.interval!=s->previous.interval_min||info.le.timeout!=s->previous.timeout){s->status=-EIO;(void)bt_conn_disconnect(s->trial_conn,BT_HCI_ERR_REMOTE_USER_TERM_CONN);}
            s->phase=3;clear_trial(s);
        }else if(s->phase==5&&info.le.latency==s->requested){s->phase=2;s->status=0;clear_trial(s);}
        else rollback_locked(i,-ETIMEDOUT);
    }else if(!s->attempted&&s->saved>=0){
        int rc=begin_locked(i,s->saved,true);
        if(rc!=-ENOTCONN){s->attempted=true;atomic_clear(&may_auto[i]);if(rc){s->phase=3;s->status=rc;}}
    }
    k_mutex_unlock(&link_mutex);
}
int corne_link_trial(unsigned i,int32_t v){
    if(i>=LINK_COUNT)return -ERANGE;
    k_mutex_lock(&link_mutex,K_FOREVER);int rc=begin_locked(i,v,false);k_mutex_unlock(&link_mutex);return rc;
}
int corne_link_confirm(unsigned i,bool accept){
    if(i>=LINK_COUNT)return -ERANGE;
    k_mutex_lock(&link_mutex,K_FOREVER);struct link_control *s=&links[i];int rc=0;
    struct bt_conn_info info;
    if(s->phase!=1||!s->trial_conn)rc=-ENOENT;
    else if(!accept){rollback_locked(i,-ECANCELED);}
    else if(k_uptime_get()>=s->deadline){rollback_locked(i,-ETIMEDOUT);rc=-ETIMEDOUT;}
    else if(!trial_info(s,&info)){s->phase=3;clear_trial(s);rc=-ENOTCONN;}
    else if(info.le.latency!=s->requested)rc=-EAGAIN;
    else{
        struct corne_service_value v={CORNE_SERVICE_SCHEMA,s->requested};
        if(s->saved!=s->requested)rc=settings_save_one(keys[i],&v,sizeof(v));
        if(!rc){s->saved=s->requested;s->phase=2;s->status=0;clear_trial(s);(void)k_work_cancel_delayable(works[i]);}
        else rollback_locked(i,rc);
    }
    k_mutex_unlock(&link_mutex);return rc;
}
int corne_link_reset_all(void){
    /* Remove saved overrides. The full recovery reboots the central after
     * both halves acknowledge, restoring stock link negotiation. */
    k_mutex_lock(&link_mutex,K_FOREVER);int rc=0;
    for(unsigned i=0;i<LINK_COUNT;i++){
        struct link_control *s=&links[i];
        if(s->saved>=0){rc=settings_delete(keys[i]);if(rc)break;}
        s->saved=-1;s->attempted=true;atomic_clear(&may_auto[i]);s->requested=-1;
        if(s->trial_conn){clear_trial(s);(void)k_work_cancel_delayable(works[i]);}s->phase=0;s->status=0;
    }
    k_mutex_unlock(&link_mutex);return rc;
}
static int load(const char *name,size_t len,settings_read_cb cb,void *arg){
    unsigned i=!strcmp(name,"host")?0:!strcmp(name,"split")?1:LINK_COUNT;struct corne_service_value v;
    if(i<LINK_COUNT&&len==sizeof(v)&&cb(arg,&v,sizeof(v))==(ssize_t)sizeof(v)&&v.schema==CORNE_SERVICE_SCHEMA&&v.value>=0&&v.value<=CORNE_LATENCY_MAX)links[i].saved=v.value;
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_latency_v215,"corne_latency1",NULL,load,NULL,NULL);
/* Callbacks never acquire the link mutex or perform settings/HCI writes.
 * Give the ordinary Zephyr/ZMK connection update policy time to settle. */
static void connected(struct bt_conn *c,uint8_t err){
    if(err||!atomic_get(&ready))return;struct bt_conn_info info;if(bt_conn_get_info(c,&info))return;
    unsigned i=info.role==BT_CONN_ROLE_CENTRAL?1:0;
    /* Avoid scheduling a new timer on ordinary stock connections. */
    if(atomic_get(&may_auto[i]))k_work_reschedule(works[i],K_SECONDS(6));
}
BT_CONN_CB_DEFINE(corne_latency_callbacks)={.connected=connected};
void corne_link_boot_ready(void){for(unsigned i=0;i<LINK_COUNT;i++)if(links[i].saved>=0)atomic_set(&may_auto[i],1);atomic_set(&ready,1);for(unsigned i=0;i<LINK_COUNT;i++)if(atomic_get(&may_auto[i]))k_work_reschedule(works[i],K_SECONDS(6));}
#else
void corne_link_boot_ready(void){}
#endif
int corne_link_status(unsigned i,int32_t *v){
    if(i>=LINK_COUNT)return -ERANGE;
    struct bt_conn_info info;struct bt_conn *c=corne_radio_link_get(i);
    int rc=c?bt_conn_get_info(c,&info):-ENOTCONN;
    if(!rc&&info.state!=BT_CONN_STATE_CONNECTED)rc=-ENOTCONN;
    for(unsigned j=0;j<12;j++)v[j]=-1;
    if(!rc){v[2]=info.le.latency;v[3]=info.le.interval;v[4]=info.le.timeout;v[8]=info.role;
#if defined(CONFIG_BT_USER_PHY_UPDATE)
        if(info.le.phy){v[9]=info.le.phy->tx_phy;v[10]=info.le.phy->rx_phy;}
#endif
#if defined(CONFIG_BT_USER_DATA_LEN_UPDATE)
        if(info.le.data_len)v[11]=info.le.data_len->tx_max_len;
#endif
    }
    if(c)bt_conn_unref(c);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    k_mutex_lock(&link_mutex,K_FOREVER);struct link_control *s=&links[i];
    v[0]=s->saved;v[1]=s->requested;v[5]=s->phase;v[6]=s->status;
    v[7]=s->trial_conn?(int32_t)MAX(0,s->deadline-k_uptime_get()):0;
    k_mutex_unlock(&link_mutex);
#endif
    return 0;
}
