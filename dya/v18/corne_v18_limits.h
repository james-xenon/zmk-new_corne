/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_V18_MAX_MS 86400000U
#define CORNE_V18_SYNC_TAG 0x80000000U
struct corne_v18_limits { uint32_t idle_ms; uint32_t sleep_ms; };
static inline bool corne_v18_limits_valid(struct corne_v18_limits v) {
    if (v.idle_ms && (v.idle_ms<1000U || v.idle_ms>CORNE_V18_MAX_MS)) return false;
    if (v.sleep_ms && (v.sleep_ms<60000U || v.sleep_ms>CORNE_V18_MAX_MS)) return false;
    return !v.idle_ms || !v.sleep_ms || v.idle_ms<=v.sleep_ms;
}
static inline bool corne_v18_idle_due(struct corne_v18_limits v,uint32_t elapsed) {
    return v.idle_ms && elapsed>v.idle_ms;
}
static inline bool corne_v18_sleep_due(struct corne_v18_limits v,uint32_t elapsed) {
    return v.sleep_ms && elapsed>=v.sleep_ms;
}
static inline bool corne_v18_limits_equal(struct corne_v18_limits a,struct corne_v18_limits b) {
    return a.idle_ms==b.idle_ms && a.sleep_ms==b.sleep_ms;
}
struct corne_v18_limits corne_v18_get_limits(void);
int corne_v18_set_limits(struct corne_v18_limits v);
int corne_v18_receive_limits(uint32_t tagged_idle,uint32_t sleep);
#if defined(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
int corne_v18_send_limits(void);
void corne_v18_schedule_sync(void);
#endif
