/* SPDX-License-Identifier: MIT. V35 RAM-only, leased trace ring. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_TRACE_SIZE 64u
#define CORNE_TRACE_NAME 32u
#define CORNE_TRACE_BATCH 3u
struct corne_trace_row {int32_t v[5];char name[CORNE_TRACE_NAME];};
struct corne_trace_ring {struct corne_trace_row rows[CORNE_TRACE_SIZE];unsigned head,count,dropped;};
static inline void corne_trace_push(struct corne_trace_ring *r,struct corne_trace_row row){
 if(r->count==CORNE_TRACE_SIZE){
  r->head=(r->head+1u)%CORNE_TRACE_SIZE;
  r->count--;if(r->dropped<0x7fffffffu)r->dropped++;
 }
 r->rows[(r->head+r->count)%CORNE_TRACE_SIZE]=row;r->count++;
}
static inline unsigned corne_trace_pop(struct corne_trace_ring *r,int32_t *v,uint8_t *names){
 unsigned n=r->count<CORNE_TRACE_BATCH?r->count:CORNE_TRACE_BATCH;
 for(unsigned i=0;i<n;i++){
  struct corne_trace_row *row=&r->rows[r->head];
  for(unsigned j=0;j<5;j++)v[i*5u+j]=row->v[j];
  for(unsigned j=0;j<CORNE_TRACE_NAME;j++)names[i*CORNE_TRACE_NAME+j]=(uint8_t)row->name[j];
  r->head=(r->head+1u)%CORNE_TRACE_SIZE;r->count--;
 }
 return n;
}
