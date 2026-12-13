/* SPDX-License-Identifier: MIT -- observe existing GPIO matrix scans only. */
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <string.h>
#include "corne_v21.h"
#include "corne_v21_monitor_policy.h"
static atomic_t enabled;
static int64_t deadline;
static struct k_spinlock lock;
static struct {uint32_t samples,edges,mismatch,last_ms,min_gap;bool known,level;} matrix[35];
static bool live_locked(int64_t now){if(atomic_get(&enabled)&&now>=deadline)atomic_clear(&enabled);return atomic_get(&enabled)!=0;}
void corne_raw_capture(unsigned mode){
    k_spinlock_key_t k=k_spin_lock(&lock);int64_t now=k_uptime_get();bool was=live_locked(now);
    if(mode==2)memset(matrix,0,sizeof(matrix));
    if(mode==1&&!was)for(unsigned i=0;i<35;i++)matrix[i].known=false;
    deadline=mode==1?now+CORNE_SESSION_LEASE_MS:0;atomic_set(&enabled,mode==1);k_spin_unlock(&lock,k);
}
static void inc(uint32_t *v){if(*v<INT32_MAX)(*v)++;}
void corne_raw_sample(unsigned i,bool active,bool debounced){
    if(i>=35||!atomic_get(&enabled))return;
    k_spinlock_key_t k=k_spin_lock(&lock);int64_t now=k_uptime_get();
    if(live_locked(now)){
        inc(&matrix[i].samples);if(active!=debounced)inc(&matrix[i].mismatch);
        if(!matrix[i].known){matrix[i].known=true;matrix[i].level=active;matrix[i].last_ms=(uint32_t)now;matrix[i].min_gap=UINT32_MAX;}
        else if(matrix[i].level!=active){
            uint32_t gap=(uint32_t)now-matrix[i].last_ms;
            if(gap<matrix[i].min_gap)matrix[i].min_gap=gap;
            matrix[i].level=active;matrix[i].last_ms=(uint32_t)now;inc(&matrix[i].edges);
        }
    }
    k_spin_unlock(&lock,k);
}
int corne_raw_get(unsigned i,int32_t *v){
    if(i>=35)return -ERANGE;
    k_spinlock_key_t k=k_spin_lock(&lock);
    v[0]=matrix[i].samples;v[1]=matrix[i].edges;v[2]=matrix[i].mismatch;
    v[3]=matrix[i].known&&matrix[i].min_gap<=INT32_MAX?(int32_t)matrix[i].min_gap:-1;
    v[4]=live_locked(k_uptime_get());k_spin_unlock(&lock,k);return 0;
}
