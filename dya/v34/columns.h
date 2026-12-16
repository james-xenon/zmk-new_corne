#pragma once
#include <stdbool.h>
#include <stdint.h>
#define CORNE_COL_EFFECTS 40u
#define CORNE_COL_FADE_MAX 10000u
#define CORNE_COL_FLASH_BASE 40u
#define CORNE_COL_LAYER_BASE 111u
#define CORNE_COL_CAPS_BASE 143u
#define CORNE_COL_KEYS 149u
static inline bool corne_columns_valid(unsigned key,const int32_t *v){
 if(key==255u)return v[0]==0&&v[1]==0&&v[2]==0;
 if(key<CORNE_COL_EFFECTS)return v[0]>=0&&v[0]<=(int32_t)CORNE_COL_FADE_MAX&&v[1]>=0&&v[1]<=(int32_t)CORNE_COL_FADE_MAX&&!v[2];
 if(key<CORNE_COL_CAPS_BASE)return v[0]>=0&&v[0]<=63&&!v[1]&&!v[2];
 if(key<CORNE_COL_KEYS)return v[0]>=-1&&v[0]<=0xffffff&&v[1]>=0&&v[1]<=100&&v[2]>=0&&v[2]<=3&&(v[0]>=0||(!v[1]&&!v[2]));
 return false;
}
static inline void corne_columns_default(unsigned key,int32_t *v){
 v[0]=v[1]=v[2]=0;
 if(key<CORNE_COL_EFFECTS){if(key!=15&&key<37){v[0]=100;v[1]=175;}}
 else if(key<CORNE_COL_CAPS_BASE)v[0]=63;
 else if(key<CORNE_COL_KEYS)v[0]=-1;
}
int corne_columns_get(unsigned key,int32_t *v);
int corne_columns_set(unsigned key,const int32_t *v);
int corne_columns_reset(void);

/* V36: global RGB behavior commands, each half adjusts its current effect. */
#define CORNE_SMOOTH_CMD_FIRST 0x43534601u
#define CORNE_SMOOTH_CMD_LAST  0x43534607u
static inline bool corne_smooth_adjust(unsigned key,unsigned cmd,int32_t *v){
 if(key>=CORNE_COL_EFFECTS||cmd<CORNE_SMOOTH_CMD_FIRST||cmd>CORNE_SMOOTH_CMD_LAST)return false;
 unsigned n=cmd-CORNE_SMOOTH_CMD_FIRST;
 if(n==6){corne_columns_default(key,v);return true;}
 for(unsigned i=0;i<2;i++)if(n<2||(n<4&&i==0)||(n>=4&&i==1)){
  int32_t value=v[i]+((n&1)?-100:100);
  v[i]=value<0?0:value>(int32_t)CORNE_COL_FADE_MAX?(int32_t)CORNE_COL_FADE_MAX:value;
 }
 return true;
}
int corne_columns_queue_adjust(unsigned key,unsigned cmd);
