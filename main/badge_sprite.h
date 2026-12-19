// Tiny pixel companion drawn directly into an LVGL I4 canvas buffer.
// Pure C (no LVGL/ESP-IDF) so the drawing math is covered by host tests.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BADGE_SPRITE_CANVAS_W 96
#define BADGE_SPRITE_CANVAS_H 96

typedef enum {
    BADGE_SPRITE_SLEEP = 0,
    BADGE_SPRITE_IDLE,
    BADGE_SPRITE_FOCUS,
    BADGE_SPRITE_ALERT,
    BADGE_SPRITE_MOOD_COUNT,
} badge_sprite_mood_t;

/* I4 surface: two pixels per byte, even x in the high nibble (LVGL I4
 * layout after the 16-entry palette). */
typedef struct {
    uint8_t *pixels;
    int width;
    int height;
    int stride;
} badge_surface_t;

void badge_surface_init(badge_surface_t *surface, uint8_t *pixels, int width, int height);
void badge_surface_clear(badge_surface_t *surface, uint8_t color_index);
void badge_surface_fill_rect(badge_surface_t *surface, int x, int y, int width, int height,
                             uint8_t color_index);
uint8_t badge_surface_get(const badge_surface_t *surface, int x, int y);

void badge_sprite_render(badge_surface_t *surface, badge_sprite_mood_t mood, uint32_t frame);
