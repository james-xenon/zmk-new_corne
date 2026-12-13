/* SPDX-License-Identifier: MIT. Real Zephyr msgq capacities, safe empty-only
 * resize. New preferences are durable; a busy queue is not touched and the
 * requested capacity is loaded on the next boot. No polling. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include "corne_final_api.h"
extern bool corne_activity_sleep_transition(void);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
extern struct k_msgq peripheral_event_msgq,zmk_split_central_split_run_msgq;
#define Q_COUNT 2u
static struct k_msgq *const queues[]={&peripheral_event_msgq,&zmk_split_central_split_run_msgq};
static const unsigned defaults[]={CONFIG_ZMK_SPLIT_BLE_CENTRAL_POSITION_QUEUE_SIZE,CONFIG_ZMK_SPLIT_BLE_CENTRAL_SPLIT_RUN_QUEUE_SIZE};
#else
extern struct k_msgq position_state_msgq;
#define Q_COUNT 1u
static struct k_msgq *const queues[]={&position_state_msgq};
static const unsigned defaults[]={CONFIG_ZMK_SPLIT_BLE_PERIPHERAL_POSITION_QUEUE_SIZE};
#endif
static const char *const keys[]={"corne_queues1/a","corne_queues1/b"};
static atomic_t saved[Q_COUNT],failures[Q_COUNT];
K_MUTEX_DEFINE(queue_writer);
static unsigned preference(unsigned i){unsigned x=(unsigned)atomic_get(&saved[i]);return x?x:defaults[i];}
/* All three consumers use K_NO_WAIT. An empty queue has no waiting senders
 * (Zephyr drains a waiting producer in k_msgq_get before releasing lock).
 * Keep wait_q and poll state intact. Never alter pointers while occupied. */
static int resize_empty(struct k_msgq *q,unsigned count){
    if(!corne_queue_valid(count))return -ERANGE;
    k_spinlock_key_t key=k_spin_lock(&q->lock);
    int rc=0;
    if(q->max_msgs!=count){
        if(q->used_msgs)rc=-EBUSY;
        else {q->max_msgs=count;q->buffer_end=q->buffer_start+count*q->msg_size;q->read_ptr=q->write_ptr=q->buffer_start;}
    }
    k_spin_unlock(&q->lock,key);return rc;
}
int corne_queue_put(unsigned i,struct k_msgq *q,const void *data,k_timeout_t timeout){
    int rc=k_msgq_put(q,data,timeout);
    if(rc&&i<Q_COUNT)atomic_inc(&failures[i]);
    return rc;
}
int corne_queue_status(unsigned i,int32_t *v){
    if(i>=Q_COUNT)return -ERANGE;
    struct k_msgq *q=queues[i];k_spinlock_key_t key=k_spin_lock(&q->lock);
    v[0]=defaults[i];v[1]=q->max_msgs;v[2]=preference(i);v[3]=q->used_msgs;
    k_spin_unlock(&q->lock,key);
    v[4]=CORNE_QUEUE_MAX;v[5]=(int32_t)atomic_get(&failures[i]);return 0;
}
int corne_queue_set(unsigned i,int32_t n){
    if(i>=Q_COUNT||!corne_queue_valid(n))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&queue_writer,K_FOREVER);int rc=0;
    if(preference(i)!=(unsigned)n){
        struct corne_service_value v={CORNE_SERVICE_SCHEMA,n};
        rc=(unsigned)n==defaults[i]?settings_delete(keys[i]):settings_save_one(keys[i],&v,sizeof(v));
        if(!rc)atomic_set(&saved[i],n);
    }
    if(!rc){int a=resize_empty(queues[i],n);if(a&&a!=-EBUSY)rc=a;}
    k_mutex_unlock(&queue_writer);return rc;
}
int corne_queue_reset_all(void){for(unsigned i=0;i<Q_COUNT;i++){int rc=corne_queue_set(i,defaults[i]);if(rc)return rc;int32_t v[6];rc=corne_queue_status(i,v);if(rc)return rc;if(v[1]!=(int32_t)defaults[i])return -EBUSY;atomic_clear(&failures[i]);}return 0;}
static int load(const char *name,size_t len,settings_read_cb cb,void *arg){
    unsigned i=!strcmp(name,"a")?0:!strcmp(name,"b")?1:Q_COUNT;struct corne_service_value v;
    if(i<Q_COUNT&&len==sizeof(v)&&cb(arg,&v,sizeof(v))==(ssize_t)sizeof(v)&&v.schema==CORNE_SERVICE_SCHEMA&&corne_queue_valid(v.value)){
        atomic_set(&saved[i],v.value);(void)resize_empty(queues[i],v.value);
    }return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_queues_v215,"corne_queues1",NULL,load,NULL,NULL);
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static atomic_t remote_busy,remote_value;
static void queue_work(struct k_work *work){ARG_UNUSED(work);(void)corne_queue_set(0,atomic_get(&remote_value));atomic_clear(&remote_busy);}
K_WORK_DEFINE(remote_queue_work,queue_work);
int corne_queue_remote(int32_t v){
    if(!corne_queue_valid(v))return -ERANGE;
    if(!atomic_cas(&remote_busy,0,1))return -EBUSY;
    atomic_set(&remote_value,v);int rc=k_work_submit(&remote_queue_work);if(rc<0)atomic_clear(&remote_busy);return rc<0?rc:0;
}
#endif
