/* SPDX-License-Identifier: MIT. Additive V22 RPCs. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_V22_REVISION 48u
#define CORNE_RUNTIME_HT_SLOTS 32u
#define CORNE_FLASH_PROFILES 71u /* 0..5 legacy, 6 policy, 7..70 custom */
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
int corne_rgb_remote(const int32_t *v);
void corne_rgb_remote_status(int32_t *v);
void corne_resources_heap(int32_t *v);
void corne_resources_cpu(unsigned mode,int32_t *v);
int corne_flash_remote_result(unsigned profile);
bool corne_flash_valid(unsigned profile,const int32_t *v);

/* Private split control channel; Studio RPC numbers/records are unchanged. */
#define CORNE_CONTROL_RESET 1u
#define CORNE_CONTROL_FLASH 2u
#define CORNE_CONTROL_FLASH_RESET 3u
#define CORNE_CONTROL_RGB 4u
#define CORNE_CONTROL_STYLE 5u
#define CORNE_CONTROL_POLICY 6u
#define CORNE_CONTROL_COLUMNS 7u
int corne_config_stamp(int32_t *v);
int corne_cache_stamp(int32_t *v);
#define CORNE_CONTROL_SIZE 20u
#define CORNE_CONTROL_MAGIC 0x434f5234u
#define CORNE_FACTORY_ID_MASK 0x3fffffffu
#define CORNE_FACTORY_GO (2u<<30)
int corne_peer_command(unsigned kind,unsigned profile,const int32_t *values,uint32_t reset_id);
int corne_peer_control_status(unsigned page,int32_t *values);
int corne_flash_remote_record(unsigned profile,const int32_t *values,bool reset);
