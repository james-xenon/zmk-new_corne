/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_LAYER_FLASH_COUNT 32u
#define CORNE_LAYER_FLASH_INHERIT 0u
#define CORNE_LAYER_FLASH_DISABLED 1u
#define CORNE_LAYER_FLASH_FIRST 2u
#define CORNE_LAYER_FLASH_LAST 71u
#define CORNE_LAYER_FLASH_COMMAND 0x100u
static inline bool corne_layer_flash_value_valid(unsigned value) {
    return value <= CORNE_LAYER_FLASH_LAST;
}
static inline bool corne_layer_flash_byte_valid(uint8_t value) {
    return (value & 15u) <= 7u && (value >> 4) <= 7u;
}
static inline uint8_t corne_layer_flash_pack(unsigned on, unsigned off) {
    return (uint8_t)((on << 4) | off);
}
static inline unsigned corne_layer_flash_unpack(uint8_t value, bool on) {
    return on ? value >> 4 : value & 15u;
}
static inline bool corne_layer_flash_trigger(unsigned route, bool inherited) {
    return route == CORNE_LAYER_FLASH_INHERIT ? inherited :
           route >= CORNE_LAYER_FLASH_FIRST && route <= CORNE_LAYER_FLASH_LAST;
}
static inline uint32_t corne_layer_flash_param(unsigned route, bool on) {
    return route >= CORNE_LAYER_FLASH_FIRST && route <= CORNE_LAYER_FLASH_LAST ?
           CORNE_LAYER_FLASH_COMMAND + route - CORNE_LAYER_FLASH_FIRST + (route>=8u?1u:0u) : (on ? 1u : 0u);
}
