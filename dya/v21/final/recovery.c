/* SPDX-License-Identifier: MIT. Coordinated factory restore, separate from section resets. The worker
 * sleeps on a semaphore; no periodic polling when no recovery is pending.
 * Both controllers arm an NVS-only erase before reboot; old scoped reset
 * records are not interpreted as factory requests. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/random/random.h>
#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/fs/nvs.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/bluetooth/conn.h>
#include <zmk/corne_v18_limits.h>
#include "corne_v21.h"
#include "corne_final_api.h"
extern bool corne_activity_sleep_transition(void);
extern int corne_rgb_flush_settings(void);
extern int corne_widget_flush_settings(void);
#define RESET_PENDING 1u
#define RESET_RIGHT 2u
#define RESET_LEFT 4u
#define RESET_DONE 8u
#define RESET_ERASE 16u
#define FACTORY_SCHEMA 2u
#define FACTORY_ID_MASK 0x3fffffffu
#define FACTORY_COMMIT (1u<<30)
#define FACTORY_GO (2u<<30)
struct reset_record {uint32_t schema,id,flags;};
static struct reset_record record={.schema=FACTORY_SCHEMA};
static int32_t last_error;
static atomic_t running,ready,pending;
K_MUTEX_DEFINE(recovery_mutex);
K_SEM_DEFINE(recovery_sem,0,1);
static const char reset_key[]="corne_factory2/state";
static int boot_erase_error;
static bool valid_record(const struct reset_record *r){
    return r->schema==FACTORY_SCHEMA && r->id && r->id<=FACTORY_ID_MASK &&
           !(r->flags&~31u) &&
           (!(r->flags&RESET_ERASE)||((r->flags&(RESET_RIGHT|RESET_DONE))==(RESET_RIGHT|RESET_DONE)));
}
static int read_boot_record(const char *name,size_t len,settings_read_cb cb,void *arg,void *param){
    struct reset_record *r=param;
    if(name&&!strcmp(name,"state")&&len==sizeof(*r)){
        if(cb(arg,r,sizeof(*r))!=(ssize_t)sizeof(*r))memset(r,0,sizeof(*r));
    }
    return 0;
}
/* Run before ZMK application/BLE initialization. Do not erase while a
 * settings writer, HID or BLE connection can repopulate the old state.
 * The actual settings backend must cover exactly the storage partition;
 * never derive the erase region from an RPC argument or raw address. */
static int factory_boot_clear(void){
    int rc=settings_subsys_init();if(rc){boot_erase_error=rc;return 0;}
    struct reset_record r={0};
    rc=settings_load_subtree_direct("corne_factory2",read_boot_record,&r);
    if(rc){boot_erase_error=rc;return 0;}
    if(!valid_record(&r)||!(r.flags&RESET_ERASE))return 0;
#if IS_ENABLED(CONFIG_SETTINGS_NVS)
    void *storage=NULL;const struct flash_area *fa=NULL;
    rc=settings_storage_get(&storage);
    if(!rc)rc=flash_area_open(FIXED_PARTITION_ID(storage_partition),&fa);
    if(!rc){
        struct nvs_fs *fs=storage;
        if(!fs||!fs->ready||fs->flash_device!=fa->fa_dev||
           fs->offset!=fa->fa_off||(size_t)fs->sector_size*fs->sector_count!=fa->fa_size)
            rc=-EINVAL;
        else rc=nvs_clear(fs);
        flash_area_close(fa);
    }
#else
    rc=-ENOTSUP;
#endif
    if(!rc)sys_reboot(SYS_REBOOT_COLD);
    /* No repeated boot loop on a failed clear. Report the error and let
     * the user use the original settings_reset UF2 if storage is damaged. */
    boot_erase_error=rc?rc:-EIO;
    return 0;
}
SYS_INIT(factory_boot_clear, APPLICATION, 0);
static int commit(struct reset_record r){
    int rc=settings_save_one(reset_key,&r,sizeof(r));if(!rc){record=r;atomic_set(&pending,!!(r.flags&RESET_PENDING));}return rc;
}
static int load(const char *name,size_t len,settings_read_cb cb,void *arg){
    struct reset_record r;
    if(!strcmp(name,"state")&&len==sizeof(r)&&cb(arg,&r,sizeof(r))==(ssize_t)sizeof(r)&&valid_record(&r)){record=r;atomic_set(&pending,!!(r.flags&RESET_PENDING));}
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_factory_v22,"corne_factory2",NULL,load,NULL,NULL);
static int advance(unsigned bits){k_mutex_lock(&recovery_mutex,K_FOREVER);struct reset_record r=record;r.flags|=bits;if(bits&RESET_DONE)r.flags&=~RESET_PENDING;int rc=commit(r);k_mutex_unlock(&recovery_mutex);return rc;}
static void result(int rc){k_mutex_lock(&recovery_mutex,K_FOREVER);last_error=rc;k_mutex_unlock(&recovery_mutex);}
void corne_recovery_peer_status(int32_t *v){
    /* GATT server must not block on a flash write. */
    if(k_mutex_lock(&recovery_mutex,K_NO_WAIT)){v[0]=0;v[1]=0;v[2]=-EBUSY;v[3]=1;return;}
    v[0]=record.id;v[1]=record.flags;v[2]=last_error;v[3]=atomic_get(&running);k_mutex_unlock(&recovery_mutex);
}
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
void corne_recovery_peer_ready(void){if(!boot_erase_error&&atomic_get(&ready)&&corne_recovery_pending())k_sem_give(&recovery_sem);}
/* This path is used by physical recovery and Studio. No mutation of
 * bindings in a key listener; the dedicated worker starts after release. */
static int start_locked(void){
    if(boot_erase_error)return boot_erase_error;
    if(record.flags&RESET_PENDING)return 0;
    if(!corne_split_peer_connected())return -ENOTCONN;
    if(!all_released()||corne_activity_sleep_transition())return -EBUSY;
    uint32_t id=sys_rand32_get()&FACTORY_ID_MASK;if(!id||id==record.id){id=(record.id+1)&FACTORY_ID_MASK;if(!id)id=1;}
    int rc=commit((struct reset_record){FACTORY_SCHEMA,id,RESET_PENDING});if(!rc)last_error=0;return rc;
}
bool corne_recovery_pending(void){return atomic_get(&pending)!=0;}
void corne_recovery_status(int32_t *v){
    k_mutex_lock(&recovery_mutex,K_FOREVER);v[0]=record.id;v[1]=record.flags;v[2]=last_error;v[3]=atomic_get(&running);v[4]=FACTORY_SCHEMA;k_mutex_unlock(&recovery_mutex);
}
int corne_recovery_start(int32_t *v){
    if(!atomic_get(&ready))return -EAGAIN;
    if(!all_released()||corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&recovery_mutex,K_FOREVER);int rc=start_locked();k_mutex_unlock(&recovery_mutex);
    if(!rc)k_sem_give(&recovery_sem);corne_recovery_status(v);return rc;
}
int corne_recovery_resume(void){if(boot_erase_error)return boot_erase_error;if(!corne_recovery_pending())return -ENOENT;if(!all_released())return -EBUSY;k_sem_give(&recovery_sem);return 0;}
void corne_recovery_boot_ready(void){atomic_set(&ready,1);if(boot_erase_error){result(boot_erase_error);return;}if(corne_recovery_pending())k_sem_give(&recovery_sem);}
static int send_reset(uint32_t id){
    struct zmk_behavior_binding b={.behavior_dev=DEVICE_DT_NAME(DT_NODELABEL(rgb_ug)),.param1=CORNE_RECOVERY_TAG,.param2=id};
    struct zmk_behavior_binding_event ev={.position=0,.timestamp=k_uptime_get()};
    return zmk_split_central_invoke_behavior(0,&b,ev,true);
}
static int right_phase(uint32_t id,uint32_t phase,uint32_t expected){
    /* Only bounded recovery-time reads. A busy or lost peer is explicitly
     * pending; a later connection or user resume retries the same ID. */
    for(unsigned attempt=0;attempt<12;attempt++){
        if(corne_activity_sleep_transition()||!all_released())return -EBUSY;
        if(!corne_split_peer_connected()){k_sleep(K_MSEC(500));continue;}
        if(attempt==0||attempt%4==0)(void)send_reset(id|phase);
        k_sleep(K_MSEC(500));
        int32_t ticket[1],v[5];int rc=corne_peer_read(12,ticket);if(rc)continue;
        for(unsigned poll=0;poll<6;poll++){
            k_sleep(K_MSEC(150));rc=corne_peer_result(ticket[0],v);
            if(rc!=-EINPROGRESS)break;
        }
        if(!rc&&v[0]==12&&(uint32_t)v[1]==id&&((uint32_t)v[2]&expected)==expected&&!v[3])return 0;
    }
    return -ETIMEDOUT;
}
static void recovery_thread(void *a,void *b,void *c){
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;){
        k_sem_take(&recovery_sem,K_FOREVER);if(!atomic_get(&ready))continue;
        k_spinlock_key_t k=k_spin_lock(&chord_lock);bool gesture=gesture_requested;gesture_requested=false;k_spin_unlock(&chord_lock,k);
        /* Let the last release finish normal layer/HID processing. */
        if(gesture)k_sleep(K_MSEC(50));
        if(gesture){k_mutex_lock(&recovery_mutex,K_FOREVER);int rc=start_locked();k_mutex_unlock(&recovery_mutex);if(rc){result(rc);continue;}}
        if(boot_erase_error||!corne_recovery_pending())continue;
        atomic_set(&running,1);
        k_mutex_lock(&recovery_mutex,K_FOREVER);struct reset_record r=record;k_mutex_unlock(&recovery_mutex);
        int rc=0;
        if(!all_released()||corne_activity_sleep_transition())rc=-EBUSY;
        if(!rc&&!(r.flags&RESET_RIGHT)){
            rc=right_phase(r.id,0,RESET_RIGHT);
            if(!rc)rc=advance(RESET_RIGHT);
        }
        if(!rc&&!all_released())rc=-EBUSY;
        /* The right acknowledges a durable erase marker, not a list of
         * settings that were reset. Only then arm our own boot erase. */
        if(!rc)rc=right_phase(r.id,FACTORY_COMMIT,RESET_ERASE);
        if(!rc)rc=advance(RESET_LEFT|RESET_ERASE|RESET_DONE);
        result(rc);atomic_clear(&running);
        if(!rc){
            /* Old radio bonds still work until reboot. The right also
             * reboots on split disconnect if the GO packet is lost. */
            (void)send_reset(r.id|FACTORY_GO);
            k_sleep(K_MSEC(350));sys_reboot(SYS_REBOOT_COLD);
        }
    }
}
#else
/* Right: arm only a validated request received on the split channel.
 * Persist before acknowledging. Do not write flash in the GATT RX thread. */
static atomic_t incoming_command,erase_armed,go_requested;
static void receive_work(struct k_work *w){ARG_UNUSED(w);k_sem_give(&recovery_sem);}
K_WORK_DEFINE(recovery_receive_work,receive_work);
int corne_recovery_receive(uint32_t command){
    uint32_t id=command&FACTORY_ID_MASK,phase=command&~FACTORY_ID_MASK;
    if(!id||phase==(3u<<30))return -EINVAL;
    if(!atomic_get(&ready)||boot_erase_error)return -EAGAIN;
    if(!atomic_cas(&running,0,1))return -EBUSY;
    atomic_set(&incoming_command,(atomic_val_t)command);
    int rc=k_work_submit(&recovery_receive_work);
    if(rc<0)atomic_clear(&running);
    return rc<0?rc:0;
}
static void factory_disconnected(struct bt_conn *conn,uint8_t reason){
    ARG_UNUSED(conn);ARG_UNUSED(reason);
    if(atomic_get(&erase_armed)){
        atomic_set(&go_requested,1);k_sem_give(&recovery_sem);
    }
}
BT_CONN_CB_DEFINE(corne_factory_conn)={.disconnected=factory_disconnected};
void corne_recovery_boot_ready(void){
    atomic_set(&ready,1);
    if(boot_erase_error)result(boot_erase_error);
}
static void recovery_thread(void *a,void *b,void *c){
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;){
        k_sem_take(&recovery_sem,K_FOREVER);
        if(atomic_get(&go_requested)&&atomic_get(&erase_armed)){
            sys_reboot(SYS_REBOOT_COLD);continue;
        }
        if(!atomic_get(&running))continue;
        uint32_t cmd=(uint32_t)atomic_get(&incoming_command);
        uint32_t id=cmd&FACTORY_ID_MASK,phase=cmd&~FACTORY_ID_MASK;
        int rc=0;bool go=false;
        k_mutex_lock(&recovery_mutex,K_FOREVER);
        if(phase==0){
            if(record.id!=id){
                if(record.flags&RESET_ERASE)rc=-EBUSY;
                else rc=commit((struct reset_record){FACTORY_SCHEMA,id,RESET_PENDING|RESET_RIGHT});
            }
        }else if(record.id!=id||!(record.flags&RESET_RIGHT))rc=-EINVAL;
        else if(phase==FACTORY_COMMIT){
            if(!(record.flags&RESET_ERASE)){
                struct reset_record r=record;r.flags|=RESET_ERASE|RESET_DONE;
                rc=commit(r);
            }
            if(!rc)atomic_set(&erase_armed,1);
        }else if(phase==FACTORY_GO){
            if(!(record.flags&RESET_ERASE))rc=-EINVAL;else go=true;
        }
        k_mutex_unlock(&recovery_mutex);
        result(rc);atomic_clear(&running);
        if(go||atomic_get(&go_requested))sys_reboot(SYS_REBOOT_COLD);
    }
}

#endif
/* Dedicated stack keeps long settings operations out of the normal scan,
 * radio RX and system work queues. It sleeps indefinitely when not needed. */
K_THREAD_DEFINE(corne_recovery_worker,4096,recovery_thread,NULL,NULL,NULL,8,0,0);
