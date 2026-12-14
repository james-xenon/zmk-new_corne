/* SPDX-License-Identifier: MIT. V24 explicit, acknowledged factory erase.
 * A failed or interrupted handshake must NEVER lock Studio on the next boot.
 * No flash erase or recovery replay on ordinary startup. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/random/random.h>
#include <zephyr/device.h>
#include <zephyr/fs/nvs.h>
#include <zephyr/storage/flash_map.h>
#include <zmk/corne_v18_limits.h>
#include "corne_v21.h"
#include "corne_final_api.h"
#include "corne_v22.h"
extern bool corne_activity_sleep_transition(void);
#define RESET_PENDING 1u
#define RESET_RIGHT 2u
#define RESET_LEFT 4u
#define RESET_DONE 8u
#define RESET_ERASE 16u
#define FACTORY_SCHEMA 2u
struct reset_record {uint32_t schema,id,flags;};
static struct reset_record record={.schema=FACTORY_SCHEMA};
static int32_t last_error;
static atomic_t running,ready,pending;
K_MUTEX_DEFINE(recovery_mutex);
K_SEM_DEFINE(recovery_sem,0,1);
/* The old corne_factory_safe/state marker is recognized but ignored.
 * No read of its value, no erase, no resume, no new NVS write at boot. */
static int ignore_old_recovery(const char *name,size_t len,settings_read_cb cb,void *arg){
    ARG_UNUSED(name);ARG_UNUSED(len);ARG_UNUSED(cb);ARG_UNUSED(arg);return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_factory_safe,"corne_factory_safe",NULL,ignore_old_recovery,NULL,NULL);

extern struct k_mutex settings_lock;
static int factory_erase(bool execute){
#if IS_ENABLED(CONFIG_SETTINGS_NVS)
    void *storage=NULL;
    const struct flash_area *fa=NULL;
    int rc=k_mutex_lock(&settings_lock,K_FOREVER);
    if(rc)return rc;
    rc=settings_storage_get(&storage);
    if(!rc)rc=flash_area_open(FIXED_PARTITION_ID(storage_partition),&fa);
    if(!rc){
        struct nvs_fs *fs=storage;
        if(!fs||!fs->ready||fs->flash_device!=fa->fa_dev||
           fs->offset!=fa->fa_off||(size_t)fs->sector_size*fs->sector_count!=fa->fa_size)
            rc=-EINVAL;
        else if(execute)rc=nvs_clear(fs);
        flash_area_close(fa);
    }
    if(!rc&&execute){
        /* sys_reboot does not return on the target. Keep writers excluded
         * until the controller has reset. */
        sys_reboot(SYS_REBOOT_COLD);
        rc=-EIO;
    }
    k_mutex_unlock(&settings_lock);
    return rc;
#else
    ARG_UNUSED(execute);return -ENOTSUP;
#endif
}

static void publish_locked(struct reset_record r){
    record=r;atomic_set(&pending,!!(r.flags&RESET_PENDING));
}
static void finish_locked(int rc){
    last_error=rc;record.flags&=~RESET_PENDING;
    atomic_clear(&pending);atomic_clear(&running);
}
static void finish(int rc){
    k_mutex_lock(&recovery_mutex,K_FOREVER);finish_locked(rc);k_mutex_unlock(&recovery_mutex);
}
void corne_recovery_peer_status(int32_t *v){
    if(k_mutex_lock(&recovery_mutex,K_NO_WAIT)){v[0]=0;v[1]=0;v[2]=-EBUSY;v[3]=1;return;}
    v[0]=record.id;v[1]=record.flags;v[2]=last_error;v[3]=atomic_get(&running);
    k_mutex_unlock(&recovery_mutex);
}
bool corne_recovery_pending(void){return atomic_get(&pending)!=0;}
void corne_recovery_boot_ready(void){atomic_set(&ready,1);}
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/behavior.h>
#include <zmk/split/central.h>
#include <zmk/activity.h>
extern bool corne_split_peer_connected(void);
static struct k_spinlock chord_lock;
static struct corne_chord chord={.since=-1};
static uint64_t local_down,remote_down;
static bool gesture_requested;
static bool all_released(void){k_spinlock_key_t k=k_spin_lock(&chord_lock);bool free=!(local_down|remote_down);k_spin_unlock(&chord_lock,k);return free;}
static bool update_chord_locked(void){
    bool fire=corne_chord_update(&chord,local_down|remote_down,corne_split_peer_connected(),k_uptime_get());
    if(fire&&atomic_get(&ready)){gesture_requested=true;return true;}
    return false;
}
void corne_recovery_local_key(uint32_t position,bool pressed){
    if(position>=45)return;
    k_spinlock_key_t k=k_spin_lock(&chord_lock);uint64_t bit=UINT64_C(1)<<position;
    if(pressed)local_down|=bit;else local_down&=~bit;
    bool fire=update_chord_locked();k_spin_unlock(&chord_lock,k);
    if(fire)k_sem_give(&recovery_sem);
}
void corne_recovery_remote_keys(const uint8_t *data){
    uint64_t bits=0;for(unsigned i=0;i<6;i++)bits|=(uint64_t)data[i]<<(8*i);
    bits&=~CORNE_RECOVERY_LOCAL_MASK;
    k_spinlock_key_t k=k_spin_lock(&chord_lock);remote_down=bits;
    bool fire=update_chord_locked();k_spin_unlock(&chord_lock,k);
    if(fire)k_sem_give(&recovery_sem);
}
void corne_recovery_peer_lost(void){
    k_spinlock_key_t k=k_spin_lock(&chord_lock);remote_down=0;chord=(struct corne_chord){.down=local_down,.since=-1};gesture_requested=false;k_spin_unlock(&chord_lock,k);
}
void corne_recovery_peer_ready(void){/* Explicit user resume only. */}

/* Reserve the operation exactly once before the worker is signalled. */
static int start_locked(void){
    if(atomic_get(&running)||corne_recovery_pending())return -EBUSY;
    if(!corne_split_peer_connected())return -ENOTCONN;
    if(!all_released()||corne_activity_sleep_transition())return -EBUSY;
    uint32_t id=sys_rand32_get()&CORNE_FACTORY_ID_MASK;
    if(!id||id==record.id){id=(record.id+1)&CORNE_FACTORY_ID_MASK;if(!id)id=1;}
    publish_locked((struct reset_record){FACTORY_SCHEMA,id,RESET_PENDING});
    atomic_set(&running,1);last_error=0;return 0;
}
void corne_recovery_status(int32_t *v){
    k_mutex_lock(&recovery_mutex,K_FOREVER);
    v[0]=record.id;v[1]=record.flags;v[2]=last_error;v[3]=atomic_get(&running);v[4]=FACTORY_SCHEMA;
    k_mutex_unlock(&recovery_mutex);
}
int corne_recovery_start(int32_t *v){
    if(!atomic_get(&ready))return -EAGAIN;
    k_mutex_lock(&recovery_mutex,K_FOREVER);int rc=start_locked();k_mutex_unlock(&recovery_mutex);
    if(!rc)k_sem_give(&recovery_sem);
    corne_recovery_status(v);return rc;
}
/* A failed reset ends instead of leaving a permanent pending marker.
 * The user must explicitly start a fresh transaction, never replay GO. */
int corne_recovery_resume(void){return corne_recovery_pending()?-EBUSY:-ENOENT;}
static bool safe_to_start(void){
    return all_released()&&corne_split_peer_connected()&&!corne_activity_sleep_transition();
}
static int right_prepare(uint32_t id){
    int rc=corne_peer_command(CORNE_CONTROL_RESET,0,NULL,id);
    if(rc)return rc;
    for(unsigned i=0;i<8;i++){
        if(!safe_to_start())return -EBUSY;
        k_sleep(K_MSEC(120));
        int32_t v[4];rc=corne_peer_control_status(12,v);
        if(rc){if(rc==-EBUSY)continue;return rc;}
        if((uint32_t)v[0]!=id)continue;
        if(v[2])return v[2];
        if((v[1]&RESET_RIGHT)&&!v[3])return 0;
    }
    return -ETIMEDOUT;
}
static int execute_reset(uint32_t id){
    if(!safe_to_start())return -EBUSY;
    int rc=factory_erase(false);if(rc)return rc;
    rc=right_prepare(id);if(rc)return rc;
    k_mutex_lock(&recovery_mutex,K_FOREVER);
    record.flags|=RESET_RIGHT;k_mutex_unlock(&recovery_mutex);
    if(!safe_to_start())return -EBUSY;
    /* GO is sent once, with an ATT Write Response. The right accepts only
     * its current prepared ID, and schedules erase BEFORE acknowledging.
     * No local erase on a failed or ambiguous acknowledgement. */
    rc=corne_peer_command(CORNE_CONTROL_RESET,0,NULL,id|CORNE_FACTORY_GO);
    if(rc)return rc;
    k_mutex_lock(&recovery_mutex,K_FOREVER);
    record.flags|=RESET_LEFT|RESET_ERASE;k_mutex_unlock(&recovery_mutex);
    return factory_erase(true);
}
static void recovery_step(void){
    if(!atomic_get(&ready))return;
    k_spinlock_key_t k=k_spin_lock(&chord_lock);bool gesture=gesture_requested;
    gesture_requested=false;k_spin_unlock(&chord_lock,k);
    /* Let the final release finish ordinary HID and layer processing. */
    if(gesture){
        k_sleep(K_MSEC(50));
        k_mutex_lock(&recovery_mutex,K_FOREVER);
        if(!atomic_get(&running)){
            int rc=start_locked();if(rc)last_error=rc;
        }
        k_mutex_unlock(&recovery_mutex);
    }
    if(!atomic_get(&running))return;
    k_mutex_lock(&recovery_mutex,K_FOREVER);uint32_t id=record.id;k_mutex_unlock(&recovery_mutex);
    finish(execute_reset(id));
}

#else
/* Prepare is non-destructive and lives in RAM for at most 20 seconds.
 * Only the encrypted acknowledged GO for that ID authorizes erase. */
static bool erase_requested;
static int64_t prepared_until;
int corne_recovery_receive(uint32_t command){
    uint32_t id=command&CORNE_FACTORY_ID_MASK,phase=command&~CORNE_FACTORY_ID_MASK;
    if(!id||(phase&&phase!=CORNE_FACTORY_GO))return -EINVAL;
    if(!atomic_get(&ready))return -EAGAIN;
    if(corne_activity_sleep_transition())return -EBUSY;
    if(k_mutex_lock(&recovery_mutex,K_NO_WAIT))return -EBUSY;
    int rc=0;
    if(atomic_get(&running))rc=-EBUSY;
    else if(phase==0){
        prepared_until=0;erase_requested=false;last_error=0;
        publish_locked((struct reset_record){FACTORY_SCHEMA,id,RESET_PENDING});
        atomic_set(&running,1);
    }else if(record.id!=id||!(record.flags&RESET_RIGHT)||last_error||
             k_uptime_get()>=prepared_until)rc=-EINVAL;
    else{
        prepared_until=0;erase_requested=true;
        record.flags|=RESET_PENDING|RESET_ERASE;atomic_set(&pending,1);atomic_set(&running,1);
    }
    k_mutex_unlock(&recovery_mutex);
    if(!rc)k_sem_give(&recovery_sem);
    return rc;
}
static void recovery_step(void){
    if(!atomic_get(&running))return;
    k_mutex_lock(&recovery_mutex,K_FOREVER);
    bool go=erase_requested;erase_requested=false;
    k_mutex_unlock(&recovery_mutex);
    if(go){
        /* Allow the ATT response to leave the radio. The authorized
         * erase thereafter does not depend on the left staying online. */
        k_sleep(K_MSEC(5000));
        finish(factory_erase(true));
    }else{
        extern bool corne_activity_note_remote(void);
        int rc=corne_activity_note_remote()?factory_erase(false):-EBUSY;
        k_mutex_lock(&recovery_mutex,K_FOREVER);
        if(!rc){record.flags|=RESET_RIGHT;prepared_until=k_uptime_get()+20000;}
        else prepared_until=0;
        finish_locked(rc);
        k_mutex_unlock(&recovery_mutex);
    }
}

#endif
static void recovery_thread(void *a,void *b,void *c){
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;){k_sem_take(&recovery_sem,K_FOREVER);recovery_step();}
}
/* Existing dedicated recovery worker; no startup erase and no idle timer. */
K_THREAD_DEFINE(corne_recovery_worker,4096,recovery_thread,NULL,NULL,NULL,8,0,0);
