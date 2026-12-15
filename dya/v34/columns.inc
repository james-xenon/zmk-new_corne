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
 for(unsigned i=0;i<CORNE_COL_EFFECTS;i++)if(v.fade[i][0]>2001||v.fade[i][1]>2001)return 0;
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
static int col_save(unsigned key,const int32_t *v,bool reset){
 if(!reset&&(!corne_columns_valid(key,v)||key>=CORNE_COL_KEYS))return -ERANGE;
 if(!reset&&corne_activity_sleep_transition())return -EBUSY;
 k_mutex_lock(&col_writer,K_FOREVER);
 struct corne_col_store old,next;col_snapshot(&old);next=old;
 if(reset)memset(&next,0,sizeof(next));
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
