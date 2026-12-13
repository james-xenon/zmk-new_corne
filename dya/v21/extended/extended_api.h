/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define CORNE_POINTER_VALUES 4u
int corne_pointer_get(unsigned i,bool defaults,int32_t *v);
int corne_pointer_set(unsigned i,const int32_t *v);
int corne_pointer_reset(void);
