static void zmk_rgb_underglow_effect_solid(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(state.color));
    }
}

/* 1: Whole-strip breathing. */
static void zmk_rgb_underglow_effect_breathe(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.b = (uint8_t)(((uint16_t)state.color.b * abs(state.animation_step - 1200)) / 1200U);
        pixels[i] = hsb_to_rgb(hsb_scale_zero_max(hsb));
    }

    state.animation_step += state.animation_speed * 10;

    if (state.animation_step > 2400) {
        state.animation_step = 0;
    }
}

/* 2: Whole-strip hue spectrum. */
static void zmk_rgb_underglow_effect_spectrum(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.h = state.animation_step;
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step = (state.animation_step + state.animation_speed) % HUE_MAX;
}

/* 3: Rainbow swirl across seven columns. */
static void zmk_rgb_underglow_effect_swirl(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.h = (HUE_MAX / EYELASH_LOGICAL_COLUMNS * i + state.animation_step) % HUE_MAX;
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step = (state.animation_step + state.animation_speed * 2U) % HUE_MAX;
}

/* 4: Static seven-column rainbow. HUI/HUD rotates the palette. */
static void zmk_rgb_underglow_effect_column_rainbow(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const int hue = state.color.h + (HUE_MAX * col) / EYELASH_LOGICAL_COLUMNS;
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, 100);
    }
}

/* 5: Moving rainbow wave across seven logical columns. */
static void zmk_rgb_underglow_effect_rainbow_wave(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const int hue = state.color.h + (HUE_MAX * col) / EYELASH_LOGICAL_COLUMNS +
                        state.animation_step;
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, 100);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % HUE_MAX;
}

/* 6: Smooth Scanner / Cylon with a continuous sub-column position. */
static void zmk_rgb_underglow_effect_scanner(void) {
    const uint16_t sub = 32U;
    const uint16_t edge = (EYELASH_LOGICAL_COLUMNS - 1U) * sub;
    const uint16_t path = edge * 2U;
    uint16_t phase = state.animation_step % path;
    uint16_t head = (phase <= edge) ? phase : (path - phase);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t col_pos = eyelash_logical_column(i) * sub;
        const uint16_t distance = (head > col_pos) ? (head - col_pos) : (col_pos - head);
        const uint8_t pct = eyelash_peak_percent(distance, sub * 3U, 3U);
        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % path;
}

/* 7: Soft ring travels from the center toward both edges. */
static void zmk_rgb_underglow_effect_center_out(void) {
    const uint16_t sub = 32U;
    const uint8_t center = EYELASH_LOGICAL_COLUMNS / 2U;
    const uint16_t max_radius = center * sub;
    const uint16_t cycle = max_radius + sub * 2U;
    const uint16_t ring = state.animation_step % cycle;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t distance =
            (uint16_t)abs((int)eyelash_logical_column(i) - (int)center) * sub;
        const uint16_t delta = (distance > ring) ? (distance - ring) : (ring - distance);
        const uint8_t pct = eyelash_peak_percent(delta, sub + sub / 2U, 2U);
        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % cycle;
}

/* 8: Continuous meteor with a soft directed tail. */
static void zmk_rgb_underglow_effect_meteor(void) {
    const uint16_t sub = 32U;
    const uint16_t period = EYELASH_LOGICAL_COLUMNS * sub;
    const uint16_t head = state.animation_step % period;
    const uint16_t tail = sub * 4U;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t pos = eyelash_logical_column(i) * sub;
        const uint16_t behind = (head + period - pos) % period;
        uint8_t pct = 2U;

        if (behind <= tail) {
            pct = 8U + (uint8_t)(((uint32_t)92U * (tail - behind)) / tail);
        }

        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % period;
}

/* 9: Soft user-color brightness wave across columns. */
static void zmk_rgb_underglow_effect_pulse_wave(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint16_t phase =
            (state.animation_step + (200U * col) / EYELASH_LOGICAL_COLUMNS) % 200U;
        const uint8_t wave = eyelash_triangle_percent(phase, 200U);
        const uint8_t pct = 12U + (uint8_t)((wave * 88U) / 100U);
        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed * 2U) % 200U;
}

/* 10: Two alternating hue families smoothly trade places. */
static void zmk_rgb_underglow_effect_alternating(void) {
    const uint8_t mix = eyelash_triangle_percent(state.animation_step, 200U);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const bool odd = (col & 1U) != 0;
        const int offset = odd ? (180 - (180 * mix) / 100) : ((180 * mix) / 100);
        pixels[i] = eyelash_effect_rgb(state.color.h + offset, state.color.s, 100U);
    }

    state.animation_step = (state.animation_step + state.animation_speed * 2U) % 200U;
}

/* 11: Compact moving hue gradient. */
static void zmk_rgb_underglow_effect_moving_gradient(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const int hue = state.color.h + col * 28 + state.animation_step;
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, 100);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % HUE_MAX;
}

/* 12: Slow neighboring hue/brightness curtains. */
static void zmk_rgb_underglow_effect_aurora(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint16_t phase = (state.animation_step + col * 23U + row * 11U) % 180U;
        const uint8_t wave = eyelash_triangle_percent(phase, 180U);
        const int hue_offset = ((int)wave - 50) / 2;
        const int hue = state.color.h + col * 8 + hue_offset;
        const uint8_t pct = 38U + (uint8_t)((wave * 62U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 180U;
}

/* 13: Column-synchronized sparkle, now interpolated between random keyframes. */
static void zmk_rgb_underglow_effect_sparkle(void) {
    const uint16_t key_len = 18U;
    const uint32_t frame = state.animation_step / key_len;
    const uint8_t frac =
        (uint8_t)(((state.animation_step % key_len) * 100U) / key_len);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint32_t seed = col * 0x85ebca6bU;
        const uint32_t r0 = eyelash_hash32(seed + frame * 0x9e3779b9U);
        const uint32_t r1 = eyelash_hash32(seed + (frame + 1U) * 0x9e3779b9U);

        const uint8_t a = ((r0 & 0x7U) < 2U) ? 100U : (uint8_t)(12U + ((r0 >> 8) % 18U));
        const uint8_t b = ((r1 & 0x7U) < 2U) ? 100U : (uint8_t)(12U + ((r1 >> 8) % 18U));
        const uint8_t pct = eyelash_lerp_u8(a, b, frac);
        const int hue = state.color.h + (int)((r0 >> 16) % 25U) - 12;

        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 14: Warm flame with slow interpolated heat variation. */
static void zmk_rgb_underglow_effect_fire(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint32_t seed = col * 0x165667b1U + row * 0x27d4eb2dU;
        const uint8_t pct =
            eyelash_interpolated_random_level(seed, state.animation_step, 14U, 42U, 100U);
        const uint16_t flame_frame = state.animation_step / 14U;
        const uint8_t hue_frac = (uint8_t)(((state.animation_step % 14U) * 100U) / 14U);
        const uint32_t hue_rnd0 = eyelash_hash32(seed + flame_frame * 0x9e3779b9U);
        const uint32_t hue_rnd1 = eyelash_hash32(seed + (flame_frame + 1U) * 0x9e3779b9U);
        const int jitter0 = (int)(hue_rnd0 % 11U) - 5;
        const int jitter1 = (int)(hue_rnd1 % 11U) - 5;
        const int jitter = jitter0 + ((jitter1 - jitter0) * hue_frac) / 100;
        /* Brighter/hotter flame trends toward yellow; cooler areas stay red-orange. */
        const int thermal_hue = 4 + (((int)pct - 42) * 34) / 58;
        const int hue = eyelash_palette_hue(thermal_hue + jitter);

        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(100U), pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 15: Smooth green Matrix head with a fading directed tail. */
static void zmk_rgb_underglow_effect_matrix(void) {
    const uint16_t sub = 32U;
    const uint16_t period = EYELASH_LOGICAL_COLUMNS * sub;
    const uint16_t head = state.animation_step % period;
    const uint16_t tail = sub * 4U;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t pos = eyelash_logical_column(i) * sub;
        const uint16_t behind = (head + period - pos) % period;
        uint8_t pct = 2U;

        if (behind <= tail) {
            pct = 6U + (uint8_t)(((uint32_t)94U * (tail - behind)) / tail);
        }

        pixels[i] = eyelash_effect_rgb(eyelash_palette_hue(120), state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % period;
}

/* --------------------------------------------------------------------------
 * New smooth effects 16..35.
 * -------------------------------------------------------------------------- */

/* 16: Low-saturation pastel color flow. */
static void zmk_rgb_underglow_effect_pastel_flow(void) {
    const uint8_t sat = (uint8_t)(((uint16_t)state.color.s * 48U) / SAT_MAX);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const int hue = state.color.h + col * 24 + row * 12 + state.animation_step;
        const uint8_t wave =
            eyelash_triangle_percent(state.animation_step + col * 17U + row * 9U, 220U);
        const uint8_t pct = 72U + (uint8_t)((wave * 28U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, sat, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % HUE_MAX;
}

/* 17: Blue/teal ocean swell. */
static void zmk_rgb_underglow_effect_ocean(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint8_t wave =
            eyelash_triangle_percent(state.animation_step + col * 22U + row * 37U, 240U);
        const int hue = eyelash_palette_hue(175 + (int)((wave * 55U) / 100U));
        const uint8_t pct = 28U + (uint8_t)((wave * 72U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(88U), pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 240U;
}

/* 18: Warm sunset gradient, slowly breathing. */
static void zmk_rgb_underglow_effect_sunset(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const int hue = eyelash_palette_hue(330 + (55 * col) / (EYELASH_LOGICAL_COLUMNS - 1U) + row * 3);
        const uint8_t wave =
            eyelash_triangle_percent(state.animation_step + col * 8U, 260U);
        const uint8_t pct = 62U + (uint8_t)((wave * 38U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(92U), pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 260U;
}

/* 19: Red/orange lava currents. */
static void zmk_rgb_underglow_effect_lava(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint8_t wave1 =
            eyelash_triangle_percent(state.animation_step + col * 29U + row * 41U, 220U);
        const uint8_t wave2 =
            eyelash_triangle_percent(state.animation_step * 2U + col * 13U, 170U);
        const uint8_t mix = (uint8_t)(((uint16_t)wave1 + wave2) / 2U);
        const int hue = eyelash_palette_hue(2 + (int)((mix * 42U) / 100U));
        const uint8_t pct = 30U + (uint8_t)((mix * 70U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(100U), pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 600U;
}

/* 20: Deep green forest canopy movement. */
static void zmk_rgb_underglow_effect_forest(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint8_t wave =
            eyelash_triangle_percent(state.animation_step + col * 31U + row * 47U, 300U);
        const int hue = eyelash_palette_hue(92 + (int)((wave * 48U) / 100U));
        const uint8_t pct = 22U + (uint8_t)((wave * 68U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(90U), pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 300U;
}

/* 21: Multi-axis plasma using two smooth triangle fields. */
static void zmk_rgb_underglow_effect_plasma(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint8_t a =
            eyelash_triangle_percent(state.animation_step + col * 35U + row * 21U, 240U);
        const uint8_t b =
            eyelash_triangle_percent(state.animation_step * 2U + col * 17U + (3U - row) * 29U, 190U);
        const uint8_t mix = (uint8_t)(((uint16_t)a + b) / 2U);
        const int hue = state.color.h + (int)((mix * 240U) / 100U);
        const uint8_t pct = 45U + (uint8_t)((mix * 55U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 1000U;
}

/* 22: Long single comet, softer and longer than Meteor. */
static void zmk_rgb_underglow_effect_comet(void) {
    const uint16_t sub = 32U;
    const uint16_t period = EYELASH_LOGICAL_COLUMNS * sub;
    const uint16_t head = state.animation_step % period;
    const uint16_t tail = sub * 6U;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t pos = eyelash_logical_column(i) * sub;
        const uint16_t behind = (head + period - pos) % period;
        const uint8_t pct =
            (behind <= tail) ? (8U + (uint8_t)(((uint32_t)92U * (tail - behind)) / tail)) : 4U;
        const int hue = state.color.h + (int)(eyelash_logical_row(i) * 5U);
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % period;
}

/* 23: Two opposite comets orbiting the strip. */
static void zmk_rgb_underglow_effect_dual_comet(void) {
    const uint16_t sub = 32U;
    const uint16_t period = EYELASH_LOGICAL_COLUMNS * sub;
    const uint16_t head1 = state.animation_step % period;
    const uint16_t head2 = (head1 + period / 2U) % period;
    const uint16_t tail = sub * 3U;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t pos = eyelash_logical_column(i) * sub;
        const uint16_t d1 = (head1 + period - pos) % period;
        const uint16_t d2 = (head2 + period - pos) % period;
        uint8_t p1 = (d1 <= tail) ? (uint8_t)(10U + (90U * (tail - d1)) / tail) : 3U;
        uint8_t p2 = (d2 <= tail) ? (uint8_t)(10U + (90U * (tail - d2)) / tail) : 3U;
        const uint8_t pct = MAX(p1, p2);
        const int hue = state.color.h + ((p2 > p1) ? 80 : 0);
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % period;
}

/* 24: Two mirrored scanner heads. */
static void zmk_rgb_underglow_effect_dual_scanner(void) {
    const uint16_t sub = 32U;
    const uint16_t edge = (EYELASH_LOGICAL_COLUMNS - 1U) * sub;
    const uint16_t path = edge * 2U;
    uint16_t phase = state.animation_step % path;
    uint16_t head1 = (phase <= edge) ? phase : (path - phase);
    uint16_t head2 = edge - head1;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t pos = eyelash_logical_column(i) * sub;
        const uint16_t d1 = (head1 > pos) ? (head1 - pos) : (pos - head1);
        const uint16_t d2 = (head2 > pos) ? (head2 - pos) : (pos - head2);
        const uint8_t p1 = eyelash_peak_percent(d1, sub * 2U, 2U);
        const uint8_t p2 = eyelash_peak_percent(d2, sub * 2U, 2U);
        const uint8_t pct = MAX(p1, p2);
        pixels[i] = eyelash_effect_rgb(state.color.h + ((p2 > p1) ? 55 : 0),
                                       state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % path;
}

/* 25: Two bright fronts move from outer edges to the center and back. */
static void zmk_rgb_underglow_effect_edge_in(void) {
    const uint16_t sub = 32U;
    const uint16_t edge = (EYELASH_LOGICAL_COLUMNS - 1U) * sub;
    const uint16_t half_edge = edge / 2U;
    const uint16_t cycle = half_edge * 2U;
    uint16_t phase = state.animation_step % cycle;
    uint16_t inset = (phase <= half_edge) ? phase : (cycle - phase);
    uint16_t left = inset;
    uint16_t right = edge - inset;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t pos = eyelash_logical_column(i) * sub;
        const uint16_t dl = (left > pos) ? (left - pos) : (pos - left);
        const uint16_t dr = (right > pos) ? (right - pos) : (pos - right);
        const uint8_t pct = MAX(eyelash_peak_percent(dl, sub * 2U, 4U),
                                eyelash_peak_percent(dr, sub * 2U, 4U));
        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % cycle;
}

/* 26: Center glow smoothly expands and contracts. */
static void zmk_rgb_underglow_effect_center_glow(void) {
    const uint8_t center = EYELASH_LOGICAL_COLUMNS / 2U;
    const uint8_t wave = eyelash_triangle_percent(state.animation_step, 240U);
    const uint16_t radius = 24U + (uint16_t)((wave * 120U) / 100U);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint16_t distance =
            (uint16_t)abs((int)eyelash_logical_column(i) - (int)center) * 32U;
        const uint8_t pct = eyelash_peak_percent(distance, radius, 8U);
        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed * 2U) % 240U;
}

/* 27: Repeating soft ripple bands centered on the middle column. */
static void zmk_rgb_underglow_effect_ripple(void) {
    const uint8_t center = EYELASH_LOGICAL_COLUMNS / 2U;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t dist =
            (uint8_t)abs((int)eyelash_logical_column(i) - (int)center);
        const uint16_t phase = (state.animation_step + dist * 46U) % 220U;
        const uint8_t wave = eyelash_triangle_percent(phase, 220U);
        const uint8_t pct = 8U + (uint8_t)((wave * 92U) / 100U);
        const int hue = state.color.h + dist * 12;
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed * 2U) % 220U;
}

/* 28: Independent per-LED smooth twinkles. */
static void zmk_rgb_underglow_effect_twinkle(void) {
    const uint16_t key_len = 28U;
    const uint32_t frame = state.animation_step / key_len;
    const uint8_t frac =
        (uint8_t)(((state.animation_step % key_len) * 100U) / key_len);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint32_t seed = (uint32_t)i * 0x27d4eb2dU;
        const uint32_t r0 = eyelash_hash32(seed + frame * 0x9e3779b9U);
        const uint32_t r1 = eyelash_hash32(seed + (frame + 1U) * 0x9e3779b9U);
        const uint8_t a = ((r0 & 0x0FU) < 3U) ? (uint8_t)(65U + ((r0 >> 8) % 36U))
                                             : (uint8_t)(6U + ((r0 >> 8) % 12U));
        const uint8_t b = ((r1 & 0x0FU) < 3U) ? (uint8_t)(65U + ((r1 >> 8) % 36U))
                                             : (uint8_t)(6U + ((r1 >> 8) % 12U));
        const uint8_t pct = eyelash_lerp_u8(a, b, frac);
        const int hue = state.color.h + (int)((r0 >> 16) % 41U) - 20;
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 29: Sparse slow green/gold fireflies on a dark background. */
static void zmk_rgb_underglow_effect_fireflies(void) {
    const uint16_t key_len = 36U;
    const uint32_t frame = state.animation_step / key_len;
    const uint8_t frac =
        (uint8_t)(((state.animation_step % key_len) * 100U) / key_len);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint32_t seed = (uint32_t)i * 0x165667b1U + 0x1234U;
        const uint32_t r0 = eyelash_hash32(seed + frame * 0x85ebca6bU);
        const uint32_t r1 = eyelash_hash32(seed + (frame + 1U) * 0x85ebca6bU);
        const uint8_t a = ((r0 & 0x1FU) < 5U) ? (uint8_t)(55U + ((r0 >> 8) % 46U)) : 3U;
        const uint8_t b = ((r1 & 0x1FU) < 5U) ? (uint8_t)(55U + ((r1 >> 8) % 46U)) : 3U;
        const uint8_t pct = eyelash_lerp_u8(a, b, frac);
        const int hue = eyelash_palette_hue(70 + (int)((r0 >> 16) % 55U));
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(92U), pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 30: Gentle warm candlelight, no hard flicker. */
static void zmk_rgb_underglow_effect_candle(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint32_t seed = (uint32_t)i * 0x85ebca6bU;
        const uint8_t pct =
            eyelash_interpolated_random_level(seed, state.animation_step, 24U, 52U, 88U);
        const uint32_t r =
            eyelash_hash32(seed + (state.animation_step / 24U) * 0x27d4eb2dU);
        const int hue = eyelash_palette_hue(24 + (int)(r % 14U));
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(88U), pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 31: Sparse red/orange embers over a very dim warm bed. */
static void zmk_rgb_underglow_effect_embers(void) {
    const uint16_t key_len = 32U;
    const uint32_t frame = state.animation_step / key_len;
    const uint8_t frac =
        (uint8_t)(((state.animation_step % key_len) * 100U) / key_len);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint32_t seed = (uint32_t)i * 0x9e3779b9U;
        const uint32_t r0 = eyelash_hash32(seed + frame * 0x165667b1U);
        const uint32_t r1 = eyelash_hash32(seed + (frame + 1U) * 0x165667b1U);
        const uint8_t a = ((r0 & 0x0FU) < 4U) ? (uint8_t)(50U + ((r0 >> 8) % 51U)) : 8U;
        const uint8_t b = ((r1 & 0x0FU) < 4U) ? (uint8_t)(50U + ((r1 >> 8) % 51U)) : 8U;
        const uint8_t pct = eyelash_lerp_u8(a, b, frac);
        const int hue = eyelash_palette_hue(2 + (int)((r0 >> 16) % 32U));
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(100U), pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 32: Blue/cyan curtains move through the seven logical columns. */
static void zmk_rgb_underglow_effect_soft_rain(void) {
    const uint16_t sub = 40U;
    const uint16_t period = EYELASH_LOGICAL_COLUMNS * sub;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint16_t head = state.animation_step % period;
        const uint16_t pos = col * sub;
        const uint16_t behind = (head + period - pos) % period;
        uint8_t pct = 5U;

        if (behind <= sub * 2U) {
            pct = 10U + (uint8_t)((90U * (sub * 2U - behind)) / (sub * 2U));
        }

        const int hue = eyelash_palette_hue(185 + col * 4);
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(82U), pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed * 2U) % period;
}

/* 33: Purple/blue galaxy with slow independent stars. */
static void zmk_rgb_underglow_effect_galaxy(void) {
    const uint16_t key_len = 40U;
    const uint32_t frame = state.animation_step / key_len;
    const uint8_t frac =
        (uint8_t)(((state.animation_step % key_len) * 100U) / key_len);

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint32_t seed = (uint32_t)i * 0x85ebca6bU + 0x777U;
        const uint32_t r0 = eyelash_hash32(seed + frame * 0x27d4eb2dU);
        const uint32_t r1 = eyelash_hash32(seed + (frame + 1U) * 0x27d4eb2dU);
        const uint8_t a = ((r0 & 0x1FU) < 4U) ? (uint8_t)(60U + ((r0 >> 8) % 41U))
                                             : (uint8_t)(15U + ((col + row) % 12U));
        const uint8_t b = ((r1 & 0x1FU) < 4U) ? (uint8_t)(60U + ((r1 >> 8) % 41U))
                                             : (uint8_t)(15U + ((col + row) % 12U));
        const uint8_t pct = eyelash_lerp_u8(a, b, frac);
        const int hue = eyelash_palette_hue(225 + (int)((r0 >> 16) % 70U));
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(82U), pct);
    }

    state.animation_step =
        (state.animation_step + state.animation_speed) % 60000U;
}

/* 34: Near-solid user color with a subtle traveling shimmer. */
static void zmk_rgb_underglow_effect_shimmer(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint8_t wave =
            eyelash_triangle_percent(state.animation_step + col * 21U + row * 17U, 180U);
        const uint8_t pct = 68U + (uint8_t)((wave * 32U) / 100U);
        const int hue = state.color.h + ((int)wave - 50) / 10;
        pixels[i] = eyelash_effect_rgb(hue, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 180U;
}

/* 35: Fixed green/cyan/blue northern-light curtains. */
static void zmk_rgb_underglow_effect_northern_lights(void) {
    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint8_t row = eyelash_logical_row(i);
        const uint8_t wave1 =
            eyelash_triangle_percent(state.animation_step + col * 27U + row * 19U, 260U);
        const uint8_t wave2 =
            eyelash_triangle_percent(state.animation_step * 2U + col * 11U, 210U);
        const uint8_t mix = (uint8_t)(((uint16_t)wave1 + wave2) / 2U);
        const int hue = eyelash_palette_hue(115 + (int)((mix * 95U) / 100U));
        const uint8_t pct = 24U + (uint8_t)((mix * 76U) / 100U);
        pixels[i] = eyelash_effect_rgb(hue, eyelash_palette_saturation(90U), pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed) % 1000U;
}

/* 36: Seven smooth column pulses with phase offsets; one column is a visual group. */
static void zmk_rgb_underglow_effect_column_pulse(void) {
    const uint16_t period = 280U;
    const uint16_t phase_step = period / EYELASH_LOGICAL_COLUMNS;

    for (int i = 0; i < EYELASH_LOGICAL_COLUMNS; i++) {
        const uint8_t col = eyelash_logical_column(i);
        const uint16_t phase = (state.animation_step + col * phase_step) % period;
        const uint8_t wave = eyelash_triangle_percent(phase, period);
        const uint8_t pct = 6U + (uint8_t)((wave * 94U) / 100U);
        pixels[i] = eyelash_effect_rgb(state.color.h, state.color.s, pct);
    }

    state.animation_step = (state.animation_step + state.animation_speed * 2U) % period;
}

