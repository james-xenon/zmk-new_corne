/* SPDX-License-Identifier: MIT. On-demand resource reporting, no periodic job. */
#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <zephyr/settings/settings.h>
#include <zephyr/fs/nvs.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/util.h>
#include <stdint.h>
#include <errno.h>
#include <limits.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/iterable_sections.h>
#include "corne_v22.h"
extern char _image_ram_start[],_image_ram_end[],_flash_used[];
static int32_t bound(uint64_t x){return x>INT32_MAX?INT32_MAX:(int32_t)x;}
void corne_resources_memory(int32_t *v){
    v[0]=CONFIG_SRAM_SIZE*1024;
    v[1]=(int32_t)((uintptr_t)_image_ram_end-(uintptr_t)_image_ram_start);
    v[2]=DT_REG_SIZE(DT_NODELABEL(code_partition));
    v[3]=(int32_t)(uintptr_t)_flash_used;
}
void corne_resources_uptime(int32_t *v){
    v[0]=bound(k_uptime_get()/1000);
    v[1]=DT_REG_SIZE(DT_NODELABEL(storage_partition));
    v[2]=CONFIG_HEAP_MEM_POOL_SIZE; /* compiled reservation, not live heap usage */
    v[3]=0; /* reserved for future pool stats */
}
static struct k_spinlock resource_lock;
static int32_t nvs_result[4]={-EAGAIN,-1,-1,-1};
static atomic_t nvs_running;
static void nvs_work_fn(struct k_work *work){
    ARG_UNUSED(work);
    int32_t v[4]={-ENOTSUP,-1,-1,-1};
#if IS_ENABLED(CONFIG_SETTINGS_NVS)
    extern struct k_mutex settings_lock;
    k_mutex_lock(&settings_lock,K_FOREVER);
    void *storage=NULL;int rc=settings_storage_get(&storage);
    if(!rc&&storage){
        struct nvs_fs *fs=storage;
        /* nvs_calc_free_space reports reclaimable capacity, not raw erased bytes. */
        ssize_t free=nvs_calc_free_space(fs);
        v[0]=free<0?(int32_t)free:0;
        v[1]=bound((uint64_t)fs->sector_size*fs->sector_count);
        v[2]=free<0?-1:bound(free);
        v[3]=bound(k_uptime_get()/1000);
    }else v[0]=rc?rc:-ENODEV;
    k_mutex_unlock(&settings_lock);
#endif
    k_spinlock_key_t k=k_spin_lock(&resource_lock);
    for(unsigned i=0;i<4;i++)nvs_result[i]=v[i];
    k_spin_unlock(&resource_lock,k);
    atomic_clear(&nvs_running);
}
K_WORK_DEFINE(nvs_work,nvs_work_fn);
void corne_resources_nvs(bool refresh,int32_t *v){
    if(refresh&&atomic_cas(&nvs_running,0,1)){
        if(k_work_submit(&nvs_work)<0)atomic_clear(&nvs_running);
    }
    k_spinlock_key_t k=k_spin_lock(&resource_lock);
    for(unsigned i=0;i<4;i++)v[i]=nvs_result[i];
    k_spin_unlock(&resource_lock,k);
    if(atomic_get(&nvs_running))v[0]=-EINPROGRESS;
}

/* Aggregate only the statically registered k_heap pools. Do not equate
 * this with every application allocation or the entire remaining RAM. */
void corne_resources_heap(int32_t *v){
    v[0]=v[1]=v[2]=-1;v[3]=0;
#if IS_ENABLED(CONFIG_SYS_HEAP_RUNTIME_STATS)
    uint64_t allocated=0,free=0,peak=0;
    STRUCT_SECTION_FOREACH(k_heap,h){
        struct sys_memory_stats stats={0};
        k_spinlock_key_t key=k_spin_lock(&h->lock);
        int rc=sys_heap_runtime_stats_get(&h->heap,&stats);
        k_spin_unlock(&h->lock,key);
        if(!rc){allocated+=stats.allocated_bytes;free+=stats.free_bytes;peak+=stats.max_allocated_bytes;v[3]++;}
    }
    if(v[3]){v[0]=bound(allocated);v[1]=bound(free);v[2]=bound(peak);}
#endif
}
#if IS_ENABLED(CONFIG_THREAD_RUNTIME_STATS) && IS_ENABLED(CONFIG_SCHED_THREAD_USAGE_ALL)
K_MUTEX_DEFINE(cpu_lock);
static bool cpu_on;
static uint64_t cpu_previous;
static uint64_t cycle_previous;
static int64_t time_previous,deadline;
static void cpu_stop(void){k_sys_runtime_stats_disable();cpu_on=false;}
static void cpu_expire(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(cpu_expiry,cpu_expire);
static void cpu_expire(struct k_work *work){
    ARG_UNUSED(work);
    k_mutex_lock(&cpu_lock,K_FOREVER);
    if(cpu_on){
        int64_t left=deadline-k_uptime_get();
        if(left<=0)cpu_stop();else k_work_reschedule(&cpu_expiry,K_MSEC(left));
    }
    k_mutex_unlock(&cpu_lock);
}
#endif
/* mode=0 read and renew, 1 stop. First read starts a lease and returns
 * EAGAIN. Report scheduler busy cycles / all scheduler cycles.
 * This is approximate CPU occupancy, not current or radio power. */
void corne_resources_cpu(unsigned mode,int32_t *v){
    v[0]=-ENOTSUP;v[1]=-1;v[2]=0;v[3]=0;
#if IS_ENABLED(CONFIG_THREAD_RUNTIME_STATS) && IS_ENABLED(CONFIG_SCHED_THREAD_USAGE_ALL)
    if(k_mutex_lock(&cpu_lock,K_NO_WAIT)){v[0]=-EBUSY;return;}
    int64_t now=k_uptime_get();
    if(mode==1){
        if(cpu_on)cpu_stop();
        k_work_cancel_delayable(&cpu_expiry);
        v[0]=0;k_mutex_unlock(&cpu_lock);return;
    }
    if(cpu_on&&now>=deadline)cpu_stop();
    bool started=!cpu_on;
    if(started){k_sys_runtime_stats_enable();cpu_on=true;}
    k_thread_runtime_stats_t stats={0};
    int rc=k_thread_runtime_stats_all_get(&stats);
    uint64_t cycles=stats.execution_cycles;
    if(rc){cpu_stop();v[0]=rc;k_mutex_unlock(&cpu_lock);return;}
    v[0]=-EAGAIN;v[3]=1;
    if(!started&&now-time_previous>=100&&stats.total_cycles>=cpu_previous&&cycles>=cycle_previous){
        uint64_t span=cycles-cycle_previous;
        uint64_t busy=stats.total_cycles-cpu_previous;
        if(span&&busy<=span){
            v[0]=0;v[1]=(int32_t)((busy*1000u)/span);
            v[2]=bound(now-time_previous);
        }
    }
    if(started||now-time_previous>=100){
        cpu_previous=stats.total_cycles;cycle_previous=cycles;time_previous=now;
    }
    deadline=now+15000;k_work_reschedule(&cpu_expiry,K_SECONDS(15));
    k_mutex_unlock(&cpu_lock);
#endif
}

#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zephyr/sys/crc.h>
/* A cache stamp of the actual persistent settings partition. Never export
 * its contents. Two independent rolling checksums detect accidental
 * changes; they are NOT authentication. Held settings_lock prevents an
 * overlapping settings write. A busy lock simply disables cache reuse. */
int corne_config_stamp(int32_t *v){
    extern struct k_mutex settings_lock;
    if(k_mutex_lock(&settings_lock,K_NO_WAIT))return -EBUSY;
    const struct flash_area *fa=NULL;
    int rc=flash_area_open(FIXED_PARTITION_ID(storage_partition),&fa);
    static uint8_t buf[128];
    uint32_t crc=0,fnv=2166136261u,size=0;
    if(!rc){
        size=fa->fa_size;
        for(uint32_t off=0;off<size;){
            size_t len=MIN(sizeof(buf),size-off);
            rc=flash_area_read(fa,off,buf,len);if(rc)break;
            crc=crc32_ieee_update(crc,buf,len);
            for(size_t j=0;j<len;j++)fnv=(fnv^buf[j])*16777619u;
            off+=len;
        }
        flash_area_close(fa);
    }
    k_mutex_unlock(&settings_lock);
    if(!rc){v[0]=(int32_t)crc;v[1]=(int32_t)fnv;v[2]=(int32_t)size;v[3]=1;}
    return rc;
}
#endif
