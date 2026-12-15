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
#define CORNE_V21_RADIO_TAG 0xc2150000u
#define CORNE_V21_POLICY_TAG 0xc2160000u
#define CORNE_WIDGET_POLICY_VALUES 3u
#define CORNE_RESET_ALL 262143u
int corne_widget_policy_get(unsigned view,int32_t *v);
int corne_widget_policy_set(const int32_t *v);
int corne_widget_policy_reset(void);
int corne_widget_policy_remote(uint32_t packed);
int corne_v21_ble_labels_reset(void);
int corne_radio_status(unsigned i,bool live,int32_t *v);
int corne_radio_save(unsigned i,int32_t value);
int corne_radio_remote(int32_t value);
#define CORNE_V21_RAW_TAG 0xc2140000u
void corne_raw_capture(unsigned mode);
void corne_raw_sample(unsigned i,bool active,bool debounced);
int corne_raw_get(unsigned i,int32_t *v);
int corne_stack_get(int32_t *v);
int corne_peer_read(unsigned page,int32_t *out);
int corne_peer_result(unsigned id,int32_t *out);
int corne_v21_rgb_try_get(int32_t *v);
#define CORNE_V21_STYLE_TAG 0xc2130000u
#define CORNE_STYLE_COUNT 13u
int corne_style_get(bool defaults,int32_t *v);
int corne_style_set(unsigned i,int32_t value);
int corne_style_reset(void);
int corne_style_remote(unsigned i,int32_t value);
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
    return v[0]>=0 && v[0]<=1 && v[1]>=0 && v[1]<=39 &&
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


void corne_trace_note(unsigned kind,uint32_t pos,unsigned layer,bool pressed,uint32_t p1,uint32_t p2,int result,const char *name,int64_t timestamp);
void corne_trace_control(unsigned mode);
unsigned corne_trace_read(int32_t *v,uint8_t *names,uint32_t *remaining,uint32_t *dropped);
