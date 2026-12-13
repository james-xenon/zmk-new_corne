/* SPDX-License-Identifier: MIT */
#pragma once
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include "corne_final_policy.h"
/* Zephyr 3.5's K_MSGQ_DEFINE initializer, with a larger backing allocation
 * but the original logical capacity at boot. Queue locks, waiters, and
 * kernel-object registration are preserved. No queue is purged/reinitialized. */
#define CORNE_MSGQ_DEFINE(name,size,stock,align) \
    BUILD_ASSERT((stock)<=CORNE_QUEUE_MAX && (stock)>=CORNE_QUEUE_MIN); \
    static char __noinit __aligned(align) corne_queue_buffer_##name[(size)*CORNE_QUEUE_MAX]; \
    STRUCT_SECTION_ITERABLE(k_msgq,name)=Z_MSGQ_INITIALIZER(name,corne_queue_buffer_##name,(size),(stock))
#define CORNE_QUEUE_TAG 0xc2170000u
#define CORNE_RECOVERY_TAG 0xc2180000u
int corne_queue_status(unsigned i,int32_t *v);
int corne_queue_set(unsigned i,int32_t v);
int corne_queue_reset_all(void);
int corne_queue_remote(int32_t v);
int corne_queue_put(unsigned i,struct k_msgq *q,const void *data,k_timeout_t timeout);
int corne_link_status(unsigned i,int32_t *v);
int corne_link_trial(unsigned i,int32_t value);
int corne_link_confirm(unsigned i,bool accept);
int corne_link_reset_all(void);
void corne_link_boot_ready(void);
int corne_recovery_start(int32_t *v);
void corne_recovery_status(int32_t *v);
int corne_recovery_resume(void);
int corne_recovery_receive(uint32_t id);
void corne_recovery_peer_status(int32_t *v);
void corne_factory_before_settings_commit(void);
void corne_recovery_boot_ready(void);
void corne_recovery_local_key(uint32_t position,bool pressed);
void corne_recovery_remote_keys(const uint8_t *data);
void corne_recovery_peer_lost(void);
void corne_recovery_peer_ready(void);
bool corne_recovery_pending(void);
int corne_recovery_local_reset(void);
