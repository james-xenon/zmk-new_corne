/* SPDX-License-Identifier: MIT
 * Included in pinned ZMK hold-tap implementation after DT instances.
 * Stock configuration stays read-only. Only a per-press copy is modified.
 */
#include <zephyr/settings/settings.h>
#include <stdio.h>
#include <string.h>
#include "corne_v21.h"
#define HT_ROW(n) { .dev = DEVICE_DT_GET(DT_DRV_INST(n)) },
static struct ht_entry {
    const struct device *dev;
    bool overridden;
    struct corne_ht_values value;
} ht_rows[] = { DT_INST_FOREACH_STATUS_OKAY(HT_ROW) };
static struct k_spinlock ht_lock;
K_MUTEX_DEFINE(ht_write_lock);
/* A source identity is included in the settings prefix by the installer.
 * A changed keymap cannot load records belonging to different definitions. */
#include "corne_v21_identity.h"
#define HT_SETTINGS "corne_ht1/" CORNE_HT_IDENTITY
static void ht_read_defaults(const struct behavior_hold_tap_config *cfg,
                             struct corne_ht_values *out) {
    *out=(struct corne_ht_values){.v={cfg->tapping_term_ms,cfg->quick_tap_ms,
        cfg->require_prior_idle_ms,cfg->flavor,
        (cfg->retro_tap?CORNE_HT_RETRO:0)|(cfg->hold_while_undecided?CORNE_HT_UNDECIDED:0)|
        (cfg->hold_while_undecided_linger?CORNE_HT_LINGER:0)|
        (cfg->hold_trigger_on_release?CORNE_HT_RELEASE:0),0,0}};
    for (int i=0;i<cfg->hold_trigger_key_positions_len;i++) {
        unsigned p=cfg->hold_trigger_key_positions[i];
        if (p<64) out->v[5+p/32]=(int32_t)((uint32_t)out->v[5+p/32]|(1u<<(p%32)));
    }
}
static int ht_check_positions(const struct behavior_hold_tap_config *cfg) {
    if (cfg->hold_trigger_key_positions_len<0 || cfg->hold_trigger_key_positions_len>64) return -ERANGE;
    for (int i=0;i<cfg->hold_trigger_key_positions_len;i++)
        if ((unsigned)cfg->hold_trigger_key_positions[i]>=64) return -ERANGE;
    return 0;
}
#ifdef CORNE_RUNTIME_HT_ENABLED
#include "corne_runtime_ht.inc"
#endif
unsigned corne_ht_count(void) { return ARRAY_SIZE(ht_rows); }
int corne_ht_get(unsigned index,bool defaults,struct corne_ht_values *out,
                 const char **name,const char **hold,const char **tap) {
    if (index>=ARRAY_SIZE(ht_rows)) return -ENOENT;
    const struct device *dev=ht_rows[index].dev;
    const struct behavior_hold_tap_config *cfg=dev->config;
    if (ht_check_positions(cfg)) return -ERANGE;
    *name=dev->name; *hold=cfg->hold_behavior_dev; *tap=cfg->tap_behavior_dev;
#ifdef CORNE_RUNTIME_HT_ENABLED
    if(runtime_slot(cfg)>=0){
        struct behavior_hold_tap_config copy;
        if(!defaults)cfg=runtime_config(cfg,&copy);
        *hold=cfg->hold_behavior_dev;*tap=cfg->tap_behavior_dev;
        ht_read_defaults(cfg,out);return 0;
    }
#endif
    k_spinlock_key_t k=k_spin_lock(&ht_lock);
    bool overridden=ht_rows[index].overridden;
    if (!defaults && overridden) *out=ht_rows[index].value;
    k_spin_unlock(&ht_lock,k);
    if (defaults || !overridden) ht_read_defaults(cfg,out);
    return 0;
}
/* Persist by DT instance index AND fingerprint of exact source + installed
 * ZMK source revision. Index is never used across different fingerprints. */
static void ht_publish(unsigned i,bool enabled,const struct corne_ht_values *value) {
    k_spinlock_key_t k=k_spin_lock(&ht_lock);
    if (value) ht_rows[i].value=*value;
    ht_rows[i].overridden=enabled;
    k_spin_unlock(&ht_lock,k);
}
static int ht_load(const char *name,size_t len,settings_read_cb read_cb,void *arg) {
    const char *next;
    if (!settings_name_steq(name,CORNE_HT_IDENTITY,&next) || !next) return 0;
    unsigned i; char extra;
    if (sscanf(next,"%u%c",&i,&extra)!=1 || i>=ARRAY_SIZE(ht_rows)) return 0;
    struct corne_ht_values value;
    if (len!=sizeof(value) || read_cb(arg,&value,sizeof(value))!=(ssize_t)sizeof(value) ||
        !corne_ht_valid(&value) || ht_check_positions(ht_rows[i].dev->config)) {
        ht_publish(i,false,NULL); return 0;
    }
#ifdef CORNE_RUNTIME_HT_ENABLED
    if(runtime_slot(ht_rows[i].dev->config)>=0)return 0;
#endif
    ht_publish(i,true,&value); return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_ht_v21,"corne_ht1",NULL,ht_load,NULL,NULL);
extern bool corne_activity_sleep_transition(void);
int corne_ht_reset(unsigned index) {
    if (index>=ARRAY_SIZE(ht_rows)) return -ENOENT;
#ifdef CORNE_RUNTIME_HT_ENABLED
    int slot=runtime_slot(ht_rows[index].dev->config);
    if(slot>=0){
        struct corne_ht_values v;ht_read_defaults(ht_rows[index].dev->config,&v);
        return runtime_read(slot).used?runtime_change_timings(slot,&v):0;
    }
#endif
    if (corne_activity_sleep_transition()) return -EBUSY;
    k_mutex_lock(&ht_write_lock,K_FOREVER);
    k_spinlock_key_t k=k_spin_lock(&ht_lock);
    bool changed=ht_rows[index].overridden;
    k_spin_unlock(&ht_lock,k);
    int rc=0;
    if (changed) {
        char key[48]; snprintf(key,sizeof(key),HT_SETTINGS "/%u",index);
        rc=settings_delete(key);
        if (!rc) ht_publish(index,false,NULL);
    }
    k_mutex_unlock(&ht_write_lock); return rc;
}
int corne_ht_set(unsigned index,const struct corne_ht_values *value) {
    if (index>=ARRAY_SIZE(ht_rows)) return -ENOENT;
#ifdef CORNE_RUNTIME_HT_ENABLED
    int slot=runtime_slot(ht_rows[index].dev->config);
    if(slot>=0)return runtime_change_timings(slot,value);
#endif
    if (!corne_ht_valid(value) || ht_check_positions(ht_rows[index].dev->config)) return -EINVAL;
    if (corne_activity_sleep_transition()) return -EBUSY;
    struct corne_ht_values defaults; const char *n,*h,*t;
    int rc=corne_ht_get(index,true,&defaults,&n,&h,&t);
    if (rc) return rc;
    if (!memcmp(&defaults,value,sizeof(*value))) return corne_ht_reset(index);
    k_mutex_lock(&ht_write_lock,K_FOREVER);
    k_spinlock_key_t k=k_spin_lock(&ht_lock);
    bool same=ht_rows[index].overridden && !memcmp(&ht_rows[index].value,value,sizeof(*value));
    k_spin_unlock(&ht_lock,k);
    if (!same) {
        char key[48]; snprintf(key,sizeof(key),HT_SETTINGS "/%u",index);
        rc=settings_save_one(key,value,sizeof(*value));
        if (!rc) ht_publish(index,true,value);
    }
    k_mutex_unlock(&ht_write_lock); return rc;
}
/* Existing decision engine continues using its config pointer. When there is
 * no override, return the original pointer and do not copy anything. */
static const struct behavior_hold_tap_config *corne_ht_snapshot(
    struct active_hold_tap *slot,const struct behavior_hold_tap_config *stock) {
#ifdef CORNE_RUNTIME_HT_ENABLED
    if(runtime_slot(stock)>=0)return runtime_config(stock,&slot->corne_snapshot);
#endif
    struct corne_ht_values value; bool found=false;
    k_spinlock_key_t key=k_spin_lock(&ht_lock);
    for (unsigned i=0;i<ARRAY_SIZE(ht_rows);i++) {
        if (ht_rows[i].dev->config==stock) {
            found=ht_rows[i].overridden;
            if (found) value=ht_rows[i].value;
            break;
        }
    }
    k_spin_unlock(&ht_lock,key);
    if (!found) return stock;
    struct behavior_hold_tap_config *cfg=&slot->corne_snapshot;
    memcpy(cfg,stock,sizeof(*cfg));
    cfg->tapping_term_ms=value.v[0]; cfg->quick_tap_ms=value.v[1];
    cfg->require_prior_idle_ms=value.v[2]; cfg->flavor=value.v[3];
    cfg->retro_tap=!!(value.v[4]&CORNE_HT_RETRO);
    cfg->hold_while_undecided=!!(value.v[4]&CORNE_HT_UNDECIDED);
    cfg->hold_while_undecided_linger=!!(value.v[4]&CORNE_HT_LINGER);
    cfg->hold_trigger_on_release=!!(value.v[4]&CORNE_HT_RELEASE);
    cfg->hold_trigger_key_positions_len=0;
    for (unsigned p=0;p<64;p++) {
        if ((uint32_t)value.v[5+p/32]&(1u<<(p%32)))
            cfg->hold_trigger_key_positions[cfg->hold_trigger_key_positions_len++]=p;
    }
    return cfg;
}
