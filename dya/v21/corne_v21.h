/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#define CORNE_V21_PROTOCOL 1u
#define CORNE_V21_HT_VALUES 7u
#define CORNE_V21_HT_POSITIONS 64u
#define CORNE_V21_RGB_VALUES 7u
#define CORNE_V21_RGB_TAG 0xc2100000u
#define CORNE_V21_RGB_MASK 0xfffe0000u
#define CORNE_V21_MONITOR_TAG 0xc2120000u
static inline uint32_t corne_rgb_pack1(const int32_t *v) {
    return CORNE_V21_RGB_TAG | (uint32_t)v[0] | ((uint32_t)v[1]<<1) | ((uint32_t)v[5]<<7) | ((uint32_t)v[6]<<10);
}
static inline uint32_t corne_rgb_pack2(const int32_t *v) {
    return (uint32_t)v[2] | ((uint32_t)v[3]<<9) | ((uint32_t)v[4]<<16);
}
static inline void corne_rgb_unpack(uint32_t a,uint32_t b,int32_t *v) {
    v[0]=a&1; v[1]=(a>>1)&63; v[2]=b&511; v[3]=(b>>9)&127;
    v[4]=(b>>16)&127; v[5]=(a>>7)&7; v[6]=(a>>10)&127;
}
/* Stable flags, independent from compiler bitfield layout. */
#define CORNE_HT_RETRO 1u
#define CORNE_HT_UNDECIDED 2u
#define CORNE_HT_LINGER 4u
#define CORNE_HT_RELEASE 8u
struct corne_ht_values { int32_t v[CORNE_V21_HT_VALUES]; };
static inline bool corne_ht_valid(const struct corne_ht_values *x) {
    return x->v[0]>=1 && x->v[0]<=5000 &&
        x->v[1]>=-1 && x->v[1]<=5000 && x->v[2]>=-1 && x->v[2]<=5000 &&
        x->v[3]>=0 && x->v[3]<=3 && x->v[4]>=0 && x->v[4]<=15 &&
        (!(x->v[4]&CORNE_HT_LINGER) || (x->v[4]&CORNE_HT_UNDECIDED)) &&
        !((x->v[4]&CORNE_HT_RETRO) && (x->v[4]&CORNE_HT_UNDECIDED));
}
static inline bool corne_rgb_valid(const int32_t *v) {
    return v[0]>=0 && v[0]<=1 && v[1]>=0 && v[1]<=36 &&
        v[2]>=0 && v[2]<=360 && v[3]>=0 && v[3]<=100 &&
        v[4]>=0 && v[4]<=100 && v[5]>=1 && v[5]<=5 &&
        v[6]>=10 && v[6]<=100;
}
unsigned corne_ht_count(void);
int corne_ht_get(unsigned index, bool defaults, struct corne_ht_values *out,
                 const char **name, const char **hold, const char **tap);
int corne_ht_set(unsigned index, const struct corne_ht_values *value);
int corne_ht_reset(unsigned index);
int corne_v21_rgb_get(int32_t *v);
int corne_v21_rgb_set(const int32_t *v);
int corne_v21_rgb_reset(void);
int corne_v21_right_battery(uint32_t *age_ms);
uint32_t corne_v21_watchdog_incidents(void);
bool corne_v21_watchdog_enabled(void);
int corne_v21_watchdog_configure(unsigned mode);
unsigned corne_v21_watchdog_mode(void);
int corne_v21_encoder_reset_all(void);
void corne_v21_diag_event(uint32_t position,bool pressed);
void corne_v21_diag_capture(bool enable,bool clear);
int corne_v21_diag_get(unsigned position,int32_t *out);
int corne_v21_host_power(bool write,int32_t requested,int32_t *actual);
