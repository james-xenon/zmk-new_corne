/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define CORNE_LCD_WIDTH 160
#define CORNE_LCD_HEIGHT 68
#define CORNE_LCD_STRIDE (CORNE_LCD_WIDTH / 8)
#define CORNE_LCD_BYTES (CORNE_LCD_STRIDE * CORNE_LCD_HEIGHT)
#define CORNE_LCD_ART_WIDTH 140
#define CORNE_LCD_ART_STRIDE ((CORNE_LCD_ART_WIDTH + 7) / 8)
#define CORNE_LCD_ART_BYTES (CORNE_LCD_ART_STRIDE * CORNE_LCD_HEIGHT)
#define CORNE_LCD_LABEL_BYTES 33
#define CORNE_LCD_PROFILES 5
enum corne_lcd_link { CORNE_LCD_USB, CORNE_LCD_CONNECTED, CORNE_LCD_BONDED, CORNE_LCD_OPEN };
struct corne_lcd_state {
    uint8_t battery, active_profile, layer, wpm[10];
    bool charging, connected[CORNE_LCD_PROFILES], bonded[CORNE_LCD_PROFILES];
    enum corne_lcd_link link;
    char layer_name[CORNE_LCD_LABEL_BYTES];
};
void corne_lcd_render_left(uint8_t frame[CORNE_LCD_BYTES], const struct corne_lcd_state *s, bool invert);
void corne_lcd_render_right(uint8_t frame[CORNE_LCD_BYTES], const struct corne_lcd_state *s,
                           const uint8_t art[CORNE_LCD_ART_BYTES], bool invert);
bool corne_lcd_dirty_rows(const uint8_t *frame,const uint8_t *last,bool valid,
                         unsigned *first,unsigned *count);
