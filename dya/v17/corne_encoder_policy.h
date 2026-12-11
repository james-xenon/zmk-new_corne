/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define CORNE_ENCODER_MAX_TAP_MS 20U
enum corne_encoder_mode { CORNE_ENC_STOCK=0, CORNE_ENC_KP=1, CORNE_ENC_NONE=2 };
/* No pointers or local behavior IDs persisted. */
struct corne_encoder_record {
    uint32_t keycode;
    uint16_t tap_ms;
    uint8_t mode;
    uint8_t reserved;
};
_Static_assert(sizeof(struct corne_encoder_record)==8, "encoder record layout");

static inline bool corne_encoder_keycode_valid(uint32_t code) {
    uint32_t page=(code>>16)&0xffU;
    uint32_t usage=code&0xffffU;
    /* ZMK encodes implicit modifiers in the upper byte. */
    return (page==0x07U && ((usage>0 && usage<=0xa4U) || (usage>=0xe0U && usage<=0xe7U))) ||
           (page==0x0cU && usage>0 && usage<=0x0fffU);
}
static inline bool corne_encoder_record_valid(struct corne_encoder_record r) {
    if (r.reserved) return false;
    if (r.mode==CORNE_ENC_STOCK) return !r.keycode && !r.tap_ms;
    if (!r.tap_ms || r.tap_ms>CORNE_ENCODER_MAX_TAP_MS) return false;
    if (r.mode==CORNE_ENC_KP) return corne_encoder_keycode_valid(r.keycode);
    return r.mode==CORNE_ENC_NONE && !r.keycode;
}
static inline bool corne_encoder_equal(struct corne_encoder_record a,
                                       struct corne_encoder_record b) {
    return a.keycode==b.keycode && a.tap_ms==b.tap_ms &&
           a.mode==b.mode && a.reserved==b.reserved;
}
static inline bool corne_encoder_parse_key(const char *name, unsigned layers,
                                           unsigned *layer, unsigned *direction) {
    /* Exact settings suffix l00/d0, no truncation or overflow. */
    if (!name || name[0]!='l' || name[1]<'0' || name[1]>'9' ||
        name[2]<'0' || name[2]>'9' || name[3]!='/' || name[4]!='d' ||
        (name[5]!='0' && name[5]!='1') || name[6]) return false;
    unsigned l=(unsigned)(name[1]-'0')*10U+(unsigned)(name[2]-'0');
    if (l>=layers) return false;
    *layer=l; *direction=(unsigned)(name[5]-'0');
    return true;
}
/* Validate 32-bit wire inputs BEFORE narrowing. 0 restores the DTS default.
 * This version deliberately supports only keypress and no-op, not arbitrary
 * stateful behaviors such as hold-tap or macros in a sensor tap context. */
static inline bool corne_encoder_from_request(uint32_t id, uint32_t kp_id,
    uint32_t none_id, uint32_t p1, uint32_t p2, uint32_t tap,
    struct corne_encoder_record *out) {
    if (!id) { *out=(struct corne_encoder_record){0}; return !p1 && !p2; }
    if (id>UINT16_MAX || id==UINT16_MAX || p2 || !tap ||
        tap>CORNE_ENCODER_MAX_TAP_MS) return false;
    struct corne_encoder_record r={.keycode=p1,.tap_ms=(uint16_t)tap};
    if (id==kp_id) r.mode=CORNE_ENC_KP;
    else if (id==none_id) r.mode=CORNE_ENC_NONE;
    else return false;
    if (!corne_encoder_record_valid(r)) return false;
    *out=r; return true;
}
