/* SPDX-License-Identifier: MIT
 * Deferred, bounded edits of compiled actions. Settings are applied once,
 * after the ordinary settings loader at boot, never mid-press. The native
 * config shapes and virtual combo identities are preserved. */
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include <drivers/behavior.h>
#include <zmk/keymap.h>
#include <zmk/matrix.h>
#include <stdio.h>
#include <string.h>
#include "corne_static_api.h"
#include "behaviors/corne_v21_identity.h"
#define STATIC_PREFIX "corne_static1/" CORNE_HT_IDENTITY
struct edit {
    uint16_t kind,index,field;
    bool used,saved,applied,failed;
    const char *stock_target;
    int32_t stock[CORNE_STATIC_VALUES], live[CORNE_STATIC_VALUES], next[CORNE_STATIC_VALUES];
};
static struct edit edits[CORNE_STATIC_LIMIT];
static atomic_t input_seen,boot_done;
K_MUTEX_DEFINE(static_mutex);
extern bool corne_activity_sleep_transition(void);
/* New bindings may only point at simple, already compiled leaves. Store a
 * small stable target enum, not a version-dependent Studio local ID. */
static const char *const leaf_names[]={NULL,
    DEVICE_DT_NAME(DT_NODELABEL(kp)),DEVICE_DT_NAME(DT_NODELABEL(none)),
    DEVICE_DT_NAME(DT_NODELABEL(mo)),DEVICE_DT_NAME(DT_NODELABEL(to)),
    DEVICE_DT_NAME(DT_NODELABEL(tog)),DEVICE_DT_NAME(DT_NODELABEL(mkp)),
    DEVICE_DT_NAME(DT_NODELABEL(mmv)),DEVICE_DT_NAME(DT_NODELABEL(msc))};
static bool leaf(const char *n){
    if(!n)return false;
    for(unsigned i=1;i<ARRAY_SIZE(leaf_names);i++)if(!strcmp(n,leaf_names[i]))return true;
    return false;
}
static const char *target_name(const char *stock,int32_t id){
    if(id==0)return stock;
    return id>0&&(unsigned)id<ARRAY_SIZE(leaf_names)?leaf_names[id]:NULL;
}
void corne_static_note_input(void){if(!atomic_get(&boot_done))atomic_set(&input_seen,1);}
unsigned corne_static_count(unsigned k){
    switch(k){case CORNE_STATIC_MACRO:return corne_macro_count();case CORNE_STATIC_DANCE:return corne_dance_count();case CORNE_STATIC_COMBO:return corne_combo_count();default:return 0;}
}
static int field(unsigned k,unsigned i,unsigned f,struct corne_static_field *o,const int32_t *v){
    int rc;
    switch(k){case CORNE_STATIC_MACRO:rc=corne_macro_field(i,f,o,v);break;case CORNE_STATIC_DANCE:rc=corne_dance_field(i,f,o,v);break;case CORNE_STATIC_COMBO:rc=corne_combo_field(i,f,o,v);break;default:return -EINVAL;}
    if(!rc&&o->binding){o->v[0]=0;o->v[1]=(int32_t)o->binding->param1;o->v[2]=(int32_t)o->binding->param2;}
    return rc;
}
static struct edit *find(unsigned k,unsigned i,unsigned f){
    for(unsigned j=0;j<ARRAY_SIZE(edits);j++)if(edits[j].used&&edits[j].kind==k&&edits[j].index==i&&edits[j].field==f)return &edits[j];
    return NULL;
}
static struct edit *free_edit(void){for(unsigned j=0;j<ARRAY_SIZE(edits);j++)if(!edits[j].used)return &edits[j];return NULL;}
static int key(char *out,size_t n,unsigned k,unsigned i,unsigned f){
    int len=snprintf(out,n,STATIC_PREFIX "/%u_%u_%u",k,i,f);return len<0||(size_t)len>=n?-EOVERFLOW:0;
}
static bool equal(const int32_t *a,const int32_t *b){return !memcmp(a,b,CORNE_STATIC_VALUES*sizeof(*a));}
static int validate(unsigned kind,const struct corne_static_field *o,const char *stock_target,const int32_t *stock,const int32_t *v){
    if(equal(stock,v))return 0; /* Always allow exact compiled defaults. */
    if(!o->editable)return -ENOTSUP;
    if(o->binding){
        if(o->count==4){ /* stock wait/tap time control */
            return v[0]==0&&v[1]>=0&&v[1]<=5000&&v[2]==0&&v[3]==0?0:-ERANGE;
        }
        const char *target=target_name(stock_target,v[0]);
        if(!target)return -EINVAL;
        /* Existing custom/composite targets are retained unchanged unless
         * they are validated leaf choices. No recursion or undocumented
         * custom parameter semantics are introduced by this editor. */
        if(!leaf(target))return -ENOTSUP;
        struct zmk_behavior_binding b={.behavior_dev=target,.param1=(uint32_t)v[1],.param2=(uint32_t)v[2]};
        if(!zmk_behavior_get_binding(target))return -ENODEV;
        if(!strcmp(target,leaf_names[2]) && (v[1]||v[2]))return -EINVAL;
        if(!strcmp(target,leaf_names[3])||!strcmp(target,leaf_names[4])||!strcmp(target,leaf_names[5])){
            if(v[1]<0||v[1]>=ZMK_KEYMAP_LAYERS_LEN||v[2])return -ERANGE;
        }
        /* Mouse axis metadata is intentionally absent upstream. Keep the
         * compiled bit encoding; only existing movement parameters remain
         * unchanged until explicit validation is implemented. */
        if(!strcmp(target,leaf_names[7])||!strcmp(target,leaf_names[8])){
            if(v[0]||v[1]!=stock[1]||v[2]!=stock[2])return -ENOTSUP;
        }
        return zmk_behavior_validate_binding(&b);
    }
    if(kind==CORNE_STATIC_MACRO)return v[0]>=0&&v[0]<=5000&&v[1]>=0&&v[1]<=5000?0:-ERANGE;
    if(kind==CORNE_STATIC_DANCE)return v[0]>=1&&v[0]<=5000?0:-ERANGE;
    if(kind!=CORNE_STATIC_COMBO)return -EINVAL;
    if(v[0]<1||v[0]>5000||v[1]<-1||v[1]>5000||v[2]<0||v[2]>1||v[6]!=stock[6])return -ERANGE;
    for(unsigned l=ZMK_KEYMAP_LAYERS_LEN;l<32;l++)if((uint32_t)v[3]&(1u<<l))return -ERANGE;
    unsigned count=0;
    for(unsigned p=0;p<64;p++)if((uint32_t)v[4+p/32]&(1u<<(p%32))){if(p>=ZMK_KEYMAP_LEN)return -ERANGE;count++;}
    return count==(unsigned)stock[6]?0:-EINVAL;
}
static int static_load(const char *name,size_t len,settings_read_cb read_cb,void *arg){
    if(atomic_get(&boot_done))return 0;
    const char *next;unsigned k,i,f;char extra;
    if(!settings_name_steq(name,CORNE_HT_IDENTITY,&next)||!next||sscanf(next,"%u_%u_%u%c",&k,&i,&f,&extra)!=3)return 0;
    if(k>2||i>=corne_static_count(k)||f>UINT16_MAX||len!=sizeof(edits[0].next))return 0;
    struct edit *e=find(k,i,f);if(!e)e=free_edit();if(!e)return -ENOMEM;
    int32_t v[CORNE_STATIC_VALUES];if(read_cb(arg,v,sizeof(v))!=(ssize_t)sizeof(v))return 0;
    *e=(struct edit){.kind=k,.index=i,.field=f,.used=true,.saved=true};memcpy(e->next,v,sizeof(v));return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_static_v21,"corne_static1",NULL,static_load,NULL,NULL);
/* The key scanner can deliver an early wake key before settings_load ends.
 * If so, keep all native definitions untouched for this boot rather than
 * modify a press/release or combo in progress. The saved data is retained. */
void corne_static_boot_apply(void){
    bool any=false,macro=false,combo=false;
    if(atomic_get(&boot_done))return;
    for(unsigned j=0;j<ARRAY_SIZE(edits);j++){
        struct edit *e=&edits[j];if(!e->used)continue;
        struct corne_static_field o;
        if(field(e->kind,e->index,e->field,&o,NULL)){e->failed=true;continue;}
        memcpy(e->stock,o.v,sizeof(e->stock));memcpy(e->live,o.v,sizeof(e->live));
        e->stock_target=o.binding?o.binding->behavior_dev:NULL;
        bool bad=false;for(unsigned x=o.count;x<CORNE_STATIC_VALUES;x++)if(e->next[x])bad=true;
        e->failed=bad||validate(e->kind,&o,e->stock_target,e->stock,e->next)!=0;any|=!e->failed;
    }
    if(any){
        /* Only the short pointer/struct updates are protected by scheduler
         * lock. Validation and settings I/O are complete before this. */
        k_sched_lock();
        bool early=atomic_get(&input_seen)!=0;
        for(unsigned j=0;j<ARRAY_SIZE(edits);j++){
            struct edit *e=&edits[j];if(!e->used||e->failed)continue;
            if(early){e->failed=true;continue;}
            struct corne_static_field o;
            int rc=field(e->kind,e->index,e->field,&o,e->field?NULL:e->next);
            if(!rc&&o.binding){
                o.binding->behavior_dev=target_name(e->stock_target,e->next[0]);
                o.binding->param1=(uint32_t)e->next[1];o.binding->param2=(uint32_t)e->next[2];
            }
            if(rc){e->failed=true;continue;}
            e->applied=true;memcpy(e->live,e->next,sizeof(e->live));
            macro|=e->kind==CORNE_STATIC_MACRO;combo|=e->kind==CORNE_STATIC_COMBO;
        }
        if(macro)corne_macro_refresh();
        if(combo)corne_combo_refresh();
        atomic_set(&boot_done,1);k_sched_unlock();
    }else atomic_set(&boot_done,1);
}
int corne_static_get(unsigned k,unsigned i,unsigned f,unsigned view,struct corne_static_field *o,const char **target,unsigned *state){
    if(!atomic_get(&boot_done))return -EAGAIN;
    if(view>2)return -EINVAL;
    k_mutex_lock(&static_mutex,K_FOREVER);
    int rc=field(k,i,f,o,NULL);
    if(!rc){
        struct edit *e=find(k,i,f);*target=o->binding?o->binding->behavior_dev:NULL;*state=0;
        if(e){
            const int32_t *v=view==0?e->live:view==1?e->stock:e->saved?e->next:e->stock;
            memcpy(o->v,v,sizeof(o->v));if(o->binding)*target=target_name(e->stock_target,v[0]);
            *state=e->failed?2:(!equal(e->live,e->saved?e->next:e->stock)?1:0);
        }
    }
    k_mutex_unlock(&static_mutex);return rc;
}
static int reset_locked(struct edit *e){
    if(!e||!e->saved)return 0;
    char path[56];int rc=key(path,sizeof(path),e->kind,e->index,e->field);
    if(!rc)rc=settings_delete(path);
    if(!rc){e->saved=false;e->failed=false;if(!e->applied)e->used=false;}
    return rc;
}
int corne_static_set(unsigned k,unsigned i,unsigned f,const int32_t *v,unsigned n){
    if(!atomic_get(&boot_done))return -EAGAIN;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&static_mutex,K_FOREVER);
    struct corne_static_field o;int rc=field(k,i,f,&o,NULL);
    if(rc)goto done;
    if(n!=o.count||n>CORNE_STATIC_VALUES){rc=-EINVAL;goto done;}
    int32_t value[CORNE_STATIC_VALUES]={0};memcpy(value,v,n*sizeof(*v));
    struct edit *e=find(k,i,f);
    const int32_t *stock=e?e->stock:o.v;const char *target=e?e->stock_target:o.binding?o.binding->behavior_dev:NULL;
    rc=validate(k,&o,target,stock,value);if(rc)goto done;
    if(equal(stock,value)){rc=reset_locked(e);goto done;}
    if(e&&e->saved&&equal(e->next,value)){rc=0;goto done;}
    if(!e){e=free_edit();if(!e){rc=-ENOSPC;goto done;}}
    char path[56];rc=key(path,sizeof(path),k,i,f);if(rc)goto done;
    rc=settings_save_one(path,value,sizeof(value));if(rc)goto done;
    if(!e->used){*e=(struct edit){.kind=k,.index=i,.field=f,.used=true,.stock_target=target};memcpy(e->stock,o.v,sizeof(e->stock));memcpy(e->live,o.v,sizeof(e->live));}
    memcpy(e->next,value,sizeof(e->next));e->saved=true;e->failed=false;
done:k_mutex_unlock(&static_mutex);return rc;
}
int corne_static_reset(unsigned k,unsigned i,unsigned f){
    if(!atomic_get(&boot_done))return -EAGAIN;
    if(corne_activity_sleep_transition())return -EBUSY;
    if(k>2||i>=corne_static_count(k))return -ENOENT;
    k_mutex_lock(&static_mutex,K_FOREVER);int rc=0;
    for(unsigned j=0;j<ARRAY_SIZE(edits);j++)if(edits[j].used&&edits[j].kind==k&&edits[j].index==i&&(f==UINT16_MAX||edits[j].field==f)){
        rc=reset_locked(&edits[j]);if(rc)break;
    }
    k_mutex_unlock(&static_mutex);return rc;
}
int corne_static_reset_all(void){
    if(!atomic_get(&boot_done))return -EAGAIN;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&static_mutex,K_FOREVER);int rc=0;
    for(unsigned j=0;j<ARRAY_SIZE(edits);j++)if(edits[j].used){rc=reset_locked(&edits[j]);if(rc)break;}
    k_mutex_unlock(&static_mutex);return rc;
}
