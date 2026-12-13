/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <zmk/behavior.h>
#define CORNE_STATIC_MACRO 0u
#define CORNE_STATIC_DANCE 1u
#define CORNE_STATIC_COMBO 2u
#define CORNE_STATIC_VALUES 8u
#define CORNE_STATIC_LIMIT 192u
/* 0 = keep the compiled binding target. New target choices are limited to
 * non-composite behaviors; no new recursion edges or macro control flow. */
struct corne_static_field {
    const char *owner;
    struct zmk_behavior_binding *binding;
    unsigned fields, count;
    int32_t v[CORNE_STATIC_VALUES];
    bool editable;
};
unsigned corne_macro_count(void);
unsigned corne_dance_count(void);
unsigned corne_combo_count(void);
int corne_macro_field(unsigned i,unsigned f,struct corne_static_field *out,const int32_t *set);
int corne_dance_field(unsigned i,unsigned f,struct corne_static_field *out,const int32_t *set);
int corne_combo_field(unsigned i,unsigned f,struct corne_static_field *out,const int32_t *set);
void corne_macro_refresh(void);
void corne_combo_refresh(void);
void corne_static_note_input(void);
void corne_static_boot_apply(void);
unsigned corne_static_count(unsigned kind);
int corne_static_get(unsigned kind,unsigned i,unsigned f,unsigned view,struct corne_static_field *out,
                     const char **target,unsigned *state);
int corne_static_set(unsigned kind,unsigned i,unsigned f,const int32_t *v,unsigned n);
int corne_static_reset(unsigned kind,unsigned i,unsigned f);
int corne_static_reset_all(void);
