/* SPDX-License-Identifier: MIT. Additive V22 RPCs. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_V22_REVISION 48u
#define CORNE_RUNTIME_HT_SLOTS 32u
#define CORNE_FLASH_PROFILES 7u
#define CORNE_FLASH_FIELDS 7u
#define CORNE_FLASH_TAG 0xc21b0000u
void corne_resources_memory(int32_t *v);
void corne_resources_uptime(int32_t *v);
void corne_resources_nvs(bool refresh,int32_t *v);
int corne_runtime_ht_get(unsigned slot,int32_t *v,const char **device,char *label);
int corne_runtime_ht_set(unsigned slot,const int32_t *v);
int corne_runtime_ht_clear(unsigned slot);
unsigned corne_runtime_ht_target_count(void);
int corne_runtime_ht_target(unsigned index,const char **name);
int corne_flash_get(unsigned profile,bool defaults,int32_t *v);
int corne_flash_set(unsigned profile,const int32_t *v);
int corne_flash_reset(unsigned profile);
int corne_flash_remote(unsigned profile,unsigned field,unsigned token,int32_t value);
int corne_rgb_remote(const int32_t *v);
void corne_rgb_remote_status(int32_t *v);
void corne_resources_heap(int32_t *v);
void corne_resources_cpu(unsigned mode,int32_t *v);
int corne_flash_remote_result(unsigned profile);
bool corne_flash_valid(unsigned profile,const int32_t *v);
