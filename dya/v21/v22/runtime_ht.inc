/* SPDX-License-Identifier: MIT. Included in ZMK native hold-tap TU. */
#include "corne_v22.h"
#include <zmk/keymap.h>
#include <zmk/matrix.h>
#define RHT_SCHEMA 1u
#define RHT_LABEL_LEN 24u
static const struct device *const runtime_devices[]={
    DEVICE_DT_GET(DT_NODELABEL(corneht0)),
    DEVICE_DT_GET(DT_NODELABEL(corneht1)),
    DEVICE_DT_GET(DT_NODELABEL(corneht2)),
    DEVICE_DT_GET(DT_NODELABEL(corneht3)),
    DEVICE_DT_GET(DT_NODELABEL(corneht4)),
    DEVICE_DT_GET(DT_NODELABEL(corneht5)),
    DEVICE_DT_GET(DT_NODELABEL(corneht6)),
    DEVICE_DT_GET(DT_NODELABEL(corneht7)),
    DEVICE_DT_GET(DT_NODELABEL(corneht8)),
    DEVICE_DT_GET(DT_NODELABEL(corneht9)),
    DEVICE_DT_GET(DT_NODELABEL(corneht10)),
    DEVICE_DT_GET(DT_NODELABEL(corneht11)),
    DEVICE_DT_GET(DT_NODELABEL(corneht12)),
    DEVICE_DT_GET(DT_NODELABEL(corneht13)),
    DEVICE_DT_GET(DT_NODELABEL(corneht14)),
    DEVICE_DT_GET(DT_NODELABEL(corneht15)),
    DEVICE_DT_GET(DT_NODELABEL(corneht16)),
    DEVICE_DT_GET(DT_NODELABEL(corneht17)),
    DEVICE_DT_GET(DT_NODELABEL(corneht18)),
    DEVICE_DT_GET(DT_NODELABEL(corneht19)),
    DEVICE_DT_GET(DT_NODELABEL(corneht20)),
    DEVICE_DT_GET(DT_NODELABEL(corneht21)),
    DEVICE_DT_GET(DT_NODELABEL(corneht22)),
    DEVICE_DT_GET(DT_NODELABEL(corneht23)),
    DEVICE_DT_GET(DT_NODELABEL(corneht24)),
    DEVICE_DT_GET(DT_NODELABEL(corneht25)),
    DEVICE_DT_GET(DT_NODELABEL(corneht26)),
    DEVICE_DT_GET(DT_NODELABEL(corneht27)),
    DEVICE_DT_GET(DT_NODELABEL(corneht28)),
    DEVICE_DT_GET(DT_NODELABEL(corneht29)),
    DEVICE_DT_GET(DT_NODELABEL(corneht30)),
    DEVICE_DT_GET(DT_NODELABEL(corneht31)),
};
/* Only non-recursive, already compiled actions with zero or one parameter.
 * A native hold-tap has one parameter per child, not two. */
#define RHT_TARGET(n) DEVICE_DT_NAME(DT_NODELABEL(n))
static const char *const runtime_targets[]={
    RHT_TARGET(none),RHT_TARGET(kp),RHT_TARGET(kp_once),RHT_TARGET(mo),
    RHT_TARGET(tog),RHT_TARGET(to),RHT_TARGET(mkp),RHT_TARGET(mmv),RHT_TARGET(msc),
    RHT_TARGET(sk),RHT_TARGET(sl),RHT_TARGET(caps_word),RHT_TARGET(key_repeat)
};
struct runtime_ht_record {
    uint32_t schema,used,hold,tap;
    struct corne_ht_values value;
    char label[RHT_LABEL_LEN+1];
};
static struct runtime_ht_record runtime_rows[CORNE_RUNTIME_HT_SLOTS];
static struct k_spinlock runtime_lock;
K_MUTEX_DEFINE(runtime_writer);
static int runtime_slot(const struct behavior_hold_tap_config *cfg){
    for(unsigned i=0;i<ARRAY_SIZE(runtime_devices);i++)
        if(runtime_devices[i]->config==cfg)return i;
    return -ENOENT;
}
static bool runtime_label_valid(const char *label){
    bool end=false,any=false;
    for(unsigned i=0;i<=RHT_LABEL_LEN;i++){
        unsigned char c=label[i];
        if(!c){end=true;continue;}
        if(end||i==RHT_LABEL_LEN||
           !((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
             c=='_'||c=='-'||c==' '||c=='.'))return false;
        any=true;
    }
    return end&&any;
}
static bool runtime_valid(const struct runtime_ht_record *r){
    return r->schema==RHT_SCHEMA&&r->used==1&&
        r->hold<ARRAY_SIZE(runtime_targets)&&r->tap<ARRAY_SIZE(runtime_targets)&&
        runtime_label_valid(r->label)&&corne_ht_valid(&r->value);
}
static struct runtime_ht_record runtime_read(unsigned i){
    k_spinlock_key_t key=k_spin_lock(&runtime_lock);
    struct runtime_ht_record r=runtime_rows[i];
    k_spin_unlock(&runtime_lock,key);return r;
}
static void runtime_publish(unsigned i,const struct runtime_ht_record *r){
    k_spinlock_key_t key=k_spin_lock(&runtime_lock);
    runtime_rows[i]=*r;k_spin_unlock(&runtime_lock,key);
}
static int runtime_ht_load(const char *name,size_t len,settings_read_cb cb,void *arg){
    const char *next;unsigned slot;char extra;
    if(!settings_name_steq(name,CORNE_HT_IDENTITY,&next)||!next||
       sscanf(next,"%u%c",&slot,&extra)!=1||slot>=CORNE_RUNTIME_HT_SLOTS)return 0;
    struct runtime_ht_record r={0};
    if(len==sizeof(r)&&cb(arg,&r,sizeof(r))==(ssize_t)sizeof(r)&&runtime_valid(&r))
        runtime_publish(slot,&r);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_runtime_ht_v22,"corne_rht1",NULL,runtime_ht_load,NULL,NULL);
static int runtime_commit(unsigned i,const struct runtime_ht_record *r){
    char key[48];snprintf(key,sizeof(key),"corne_rht1/" CORNE_HT_IDENTITY "/%u",i);
    int rc=r->used?settings_save_one(key,r,sizeof(*r)):settings_delete(key);
    if(!rc)runtime_publish(i,r);
    return rc;
}
static const struct behavior_hold_tap_config *runtime_config(
    const struct behavior_hold_tap_config *stock,struct behavior_hold_tap_config *cfg){
    int i=runtime_slot(stock);if(i<0)return stock;
    struct runtime_ht_record r=runtime_read(i);
    if(!r.used)return stock; /* compiled empty slot invokes &none, &none */
    memcpy(cfg,stock,sizeof(*cfg));
    cfg->hold_behavior_dev=(char *)runtime_targets[r.hold];
    cfg->tap_behavior_dev=(char *)runtime_targets[r.tap];
    const int32_t *v=r.value.v;
    cfg->tapping_term_ms=v[0];cfg->quick_tap_ms=v[1];cfg->require_prior_idle_ms=v[2];cfg->flavor=v[3];
    cfg->retro_tap=!!(v[4]&CORNE_HT_RETRO);
    cfg->hold_while_undecided=!!(v[4]&CORNE_HT_UNDECIDED);
    cfg->hold_while_undecided_linger=!!(v[4]&CORNE_HT_LINGER);
    cfg->hold_trigger_on_release=!!(v[4]&CORNE_HT_RELEASE);
    cfg->hold_trigger_key_positions_len=0;
    for(unsigned p=0;p<64;p++)if((uint32_t)v[5+p/32]&(1u<<(p%32)))
        cfg->hold_trigger_key_positions[cfg->hold_trigger_key_positions_len++]=p;
    return cfg;
}
unsigned corne_runtime_ht_target_count(void){return ARRAY_SIZE(runtime_targets);}
int corne_runtime_ht_target(unsigned i,const char **name){
    if(i>=ARRAY_SIZE(runtime_targets))return -ERANGE;*name=runtime_targets[i];return 0;
}
int corne_runtime_ht_get(unsigned i,int32_t *v,const char **device,char *label){
    if(i>=CORNE_RUNTIME_HT_SLOTS)return -ERANGE;
    struct runtime_ht_record r=runtime_read(i);*device=runtime_devices[i]->name;
    if(!r.used)ht_read_defaults(runtime_devices[i]->config,&r.value);
    v[0]=r.used;v[1]=r.hold;v[2]=r.tap;memcpy(&v[3],r.value.v,sizeof(r.value.v));
    memcpy(label,r.label,sizeof(r.label));return 0;
}
extern bool corne_activity_sleep_transition(void);
int corne_runtime_ht_set(unsigned i,const int32_t *v){
    if(i>=CORNE_RUNTIME_HT_SLOTS)return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    struct runtime_ht_record r={.schema=RHT_SCHEMA,.used=1,.hold=(uint32_t)v[0],.tap=(uint32_t)v[1]};
    memcpy(r.value.v,&v[2],sizeof(r.value.v));
    /* Six little-endian words, terminated internally; never use user labels
     * as device names or executable DTS text. */
    for(unsigned k=0;k<RHT_LABEL_LEN;k++)r.label[k]=(char)((uint32_t)v[9+k/4]>>(8*(k%4)));
    if(!runtime_valid(&r))return -EINVAL;
    k_mutex_lock(&runtime_writer,K_FOREVER);
    struct runtime_ht_record before=runtime_read(i);
    int rc=memcmp(&before,&r,sizeof(r))?runtime_commit(i,&r):0;
    k_mutex_unlock(&runtime_writer);return rc;
}
int corne_runtime_ht_clear(unsigned i){
    if(i>=CORNE_RUNTIME_HT_SLOTS)return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    /* Direct assignments must be removed first. Indirect callers become
     * harmless no-ops when an empty slot is invoked. */
    const char *name=runtime_devices[i]->name;
    for(unsigned l=0;l<ZMK_KEYMAP_LAYERS_LEN;l++)
        for(unsigned p=0;p<ZMK_KEYMAP_LEN;p++){
            const struct zmk_behavior_binding *b=zmk_keymap_get_layer_binding_at_idx(l,p);
            if(b&&b->behavior_dev&&!strcmp(b->behavior_dev,name))return -EBUSY;
        }
    k_mutex_lock(&runtime_writer,K_FOREVER);
    struct runtime_ht_record before=runtime_read(i),empty={0};
    int rc=before.used?runtime_commit(i,&empty):0;
    k_mutex_unlock(&runtime_writer);return rc;
}
static int runtime_change_timings(unsigned slot,const struct corne_ht_values *v){
    if(!corne_ht_valid(v))return -EINVAL;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&runtime_writer,K_FOREVER);
    struct runtime_ht_record r=runtime_read(slot);
    int rc=-ENOENT;
    if(r.used){if(!memcmp(&r.value,v,sizeof(*v)))rc=0;else{r.value=*v;rc=runtime_commit(slot,&r);}}
    k_mutex_unlock(&runtime_writer);return rc;
}
