/* Per-half column preferences. No writes during input or animation. */
#include "corne_columns.h"
struct corne_col_store {
 uint16_t fade[CORNE_COL_EFFECTS][2]; /* 0=default, otherwise ms+1 */
 uint8_t masks[103]; /* 0=default, otherwise mask+1 */
 uint8_t reserved;
 struct {uint32_t rgb;uint8_t brightness,mode,enabled,pad;} caps[6];
};
static struct corne_col_store col_store;
static struct k_spinlock col_lock;
K_MUTEX_DEFINE(col_writer);
static void col_snapshot(struct corne_col_store *out){
 k_spinlock_key_t k=k_spin_lock(&col_lock);*out=col_store;k_spin_unlock(&col_lock,k);
}
static void col_publish(const struct corne_col_store *v){
 k_spinlock_key_t k=k_spin_lock(&col_lock);col_store=*v;k_spin_unlock(&col_lock,k);
}
static int col_load(const char *name,size_t len,settings_read_cb cb,void *arg){
 struct corne_col_store v;
 if(strcmp(name,"v1")||len!=sizeof(v)||cb(arg,&v,sizeof(v))!=(ssize_t)sizeof(v)||v.reserved)return 0;
 for(unsigned i=0;i<CORNE_COL_EFFECTS;i++)if(v.fade[i][0]>CORNE_COL_FADE_MAX+1u||v.fade[i][1]>CORNE_COL_FADE_MAX+1u)return 0;
 for(unsigned i=0;i<103;i++)if(v.masks[i]>64)return 0;
 for(unsigned i=0;i<6;i++)if(v.caps[i].rgb>0xffffff||v.caps[i].brightness>100||v.caps[i].mode>3||v.caps[i].enabled>1||v.caps[i].pad)return 0;
 col_publish(&v);return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_columns,"corne_columns",NULL,col_load,NULL,NULL);
int corne_columns_get(unsigned key,int32_t *v){
 if(key>=CORNE_COL_KEYS)return -ERANGE;
 corne_columns_default(key,v);
 k_spinlock_key_t k=k_spin_lock(&col_lock);
 if(key<CORNE_COL_EFFECTS){
  for(unsigned i=0;i<2;i++)if(col_store.fade[key][i])v[i]=col_store.fade[key][i]-1;
 }else if(key<CORNE_COL_CAPS_BASE){
  uint8_t m=col_store.masks[key-CORNE_COL_FLASH_BASE];if(m)v[0]=m-1;
 }else{
  unsigned i=key-CORNE_COL_CAPS_BASE;
  if(col_store.caps[i].enabled){v[0]=col_store.caps[i].rgb;v[1]=col_store.caps[i].brightness;v[2]=col_store.caps[i].mode;}
 }
 k_spin_unlock(&col_lock,k);return 0;
}
/* Key callbacks queue a small record. One worker saves a batch;
 * Studio writes and key writes share the existing record writer mutex. */
struct col_adjust {uint8_t key,command;};
static struct col_adjust col_adjust_queue[32];
static unsigned col_adjust_count;
static struct k_spinlock col_adjust_lock;
static void col_adjust_worker(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(col_adjust_work,col_adjust_worker);
static void col_adjust_worker(struct k_work *work){
 (void)work;
 k_mutex_lock(&col_writer,K_FOREVER);
 struct col_adjust batch[32];
 k_spinlock_key_t k=k_spin_lock(&col_adjust_lock);
 unsigned count=col_adjust_count;
 memcpy(batch,col_adjust_queue,count*sizeof(batch[0]));col_adjust_count=0;
 k_spin_unlock(&col_adjust_lock,k);
 struct corne_col_store old,next;col_snapshot(&old);next=old;
 if(!corne_activity_sleep_transition()){
  for(unsigned j=0;j<count;j++){
   unsigned key=batch[j].key;int32_t v[3],def[3];corne_columns_default(key,def);
   memcpy(v,def,sizeof(v));
   for(unsigned i=0;i<2;i++)if(next.fade[key][i])v[i]=next.fade[key][i]-1;
   corne_smooth_adjust(key,CORNE_SMOOTH_CMD_FIRST+batch[j].command,v);
   for(unsigned i=0;i<2;i++)next.fade[key][i]=v[i]==def[i]?0:v[i]+1;
  }
  if(memcmp(&old,&next,sizeof(next))){
   int rc=settings_save_one("corne_columns/v1",&next,sizeof(next));
   if(!rc)col_publish(&next);
   else LOG_WRN("Smoothing key save failed: %d",rc);
  }
 }
 k_mutex_unlock(&col_writer);
 if(count&&initialized)ws2812_request_static_sync(false);
}
int corne_columns_queue_adjust(unsigned key,unsigned cmd){
 if(key>=CORNE_COL_EFFECTS||cmd<CORNE_SMOOTH_CMD_FIRST||cmd>CORNE_SMOOTH_CMD_LAST)return -ERANGE;
 if(corne_activity_sleep_transition())return -EBUSY;
 k_spinlock_key_t k=k_spin_lock(&col_adjust_lock);
 if(col_adjust_count>=32){k_spin_unlock(&col_adjust_lock,k);return -ENOSPC;}
 col_adjust_queue[col_adjust_count++]=(struct col_adjust){key,cmd-CORNE_SMOOTH_CMD_FIRST};
 k_spin_unlock(&col_adjust_lock,k);
 (void)k_work_schedule(&col_adjust_work,K_MSEC(150));
 return 0;
}
static int col_save(unsigned key,const int32_t *v,bool reset){
 if(!reset&&(!corne_columns_valid(key,v)||key>=CORNE_COL_KEYS))return -ERANGE;
 if(!reset&&corne_activity_sleep_transition())return -EBUSY;
 k_mutex_lock(&col_writer,K_FOREVER);
 struct corne_col_store old,next;col_snapshot(&old);next=old;
 if(reset){
  k_spinlock_key_t k=k_spin_lock(&col_adjust_lock);col_adjust_count=0;k_spin_unlock(&col_adjust_lock,k);
  memset(&next,0,sizeof(next));
 }
 else if(key<CORNE_COL_EFFECTS){
  int32_t def[3];corne_columns_default(key,def);
  for(unsigned i=0;i<2;i++)next.fade[key][i]=v[i]==def[i]?0:v[i]+1;
 }else if(key<CORNE_COL_CAPS_BASE)next.masks[key-CORNE_COL_FLASH_BASE]=v[0]==63?0:v[0]+1;
 else{
  unsigned i=key-CORNE_COL_CAPS_BASE;
  memset(&next.caps[i],0,sizeof(next.caps[i]));
  if(v[0]>=0){next.caps[i].rgb=v[0];next.caps[i].brightness=v[1];next.caps[i].mode=v[2];next.caps[i].enabled=1;}
 }
 int rc=0;
 if(memcmp(&old,&next,sizeof(next))){rc=settings_save_one("corne_columns/v1",&next,sizeof(next));if(!rc)col_publish(&next);}
 k_mutex_unlock(&col_writer);
 if(!rc&&initialized)ws2812_request_static_sync(false);
 return rc;
}
int corne_columns_set(unsigned key,const int32_t *v){return col_save(key,v,false);}
int corne_columns_reset(void){return col_save(255,NULL,true);}
