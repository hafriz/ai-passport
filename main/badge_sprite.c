#include "badge_sprite.h"

#include <string.h>

enum {
    PIX_BG = 0,
    PIX_INK = 1,
    PIX_DIM = 2,
    PIX_LINE = 3,
    PIX_PANEL = 4,
    PIX_ACCENT = 5,
    PIX_ORANGE = 6,
    PIX_GREEN = 7,
    PIX_YELLOW = 8,
    PIX_RED = 9,
    PIX_BLUE = 10,
    PIX_PURPLE = 11,
    PIX_CREAM = 12,
    PIX_WHITE = 13,
    PIX_SHADE = 14,
    PIX_DARK = 15,
};

#define GRID_SIZE 24
#define GRID_SCALE 3
#define GRID_OFFSET ((BADGE_SPRITE_CANVAS_W - GRID_SIZE * GRID_SCALE) / 2)

void badge_surface_init(badge_surface_t *surface, uint8_t *pixels, int width, int height)
{
    if (surface == NULL) {
        return;
    }
    surface->pixels = pixels;
    surface->width = width > 0 ? width : 0;
    surface->height = height > 0 ? height : 0;
    surface->stride = (surface->width + 1) / 2;
}

void badge_surface_fill_rect(badge_surface_t *surface, int x, int y, int width, int height,
                             uint8_t color_index)
{
    int py;
    int px;
    int left;
    int top;
    int right;
    int bottom;

    if (surface == NULL || surface->pixels == NULL || width <= 0 || height <= 0) {
        return;
    }
    left = x < 0 ? 0 : x;
    top = y < 0 ? 0 : y;
    right = x + width > surface->width ? surface->width : x + width;
    bottom = y + height > surface->height ? surface->height : y + height;
    for (py = top; py < bottom; ++py) {
        for (px = left; px < right; ++px) {
            uint32_t offset = (uint32_t)py * (uint32_t)surface->stride + (uint32_t)px / 2U;
            uint8_t shift = (px & 1) ? 0U : 4U;
            surface->pixels[offset] = (uint8_t)(
                (surface->pixels[offset] & ~(0x0fU << shift)) |
                ((color_index & 0x0fU) << shift));
        }
    }
}

void badge_surface_clear(badge_surface_t *surface, uint8_t color_index)
{
    if (surface == NULL) {
        return;
    }
    badge_surface_fill_rect(surface, 0, 0, surface->width, surface->height, color_index);
}

uint8_t badge_surface_get(const badge_surface_t *surface, int x, int y)
{
    uint32_t offset;
    uint8_t shift;

    if (surface == NULL || surface->pixels == NULL || x < 0 || y < 0 ||
        x >= surface->width || y >= surface->height) {
        return 0U;
    }
    offset = (uint32_t)y * (uint32_t)surface->stride + (uint32_t)x / 2U;
    shift = (x & 1) ? 0U : 4U;
    return (uint8_t)((surface->pixels[offset] >> shift) & 0x0fU);
}

static void grid_rect(badge_surface_t *surface, int x, int y, int w, int h, uint8_t color)
{
    badge_surface_fill_rect(surface, GRID_OFFSET + x * GRID_SCALE,
                            GRID_OFFSET + y * GRID_SCALE, w * GRID_SCALE, h * GRID_SCALE,
                            color);
}

void badge_sprite_render(badge_surface_t *surface, badge_sprite_mood_t mood, uint32_t frame)
{
    int bob = 0;
    uint8_t antenna;
    uint8_t chest;
    uint8_t core;
    bool eyes_closed;
    bool alert = mood == BADGE_SPRITE_ALERT;
    bool focus = mood == BADGE_SPRITE_FOCUS;
    bool sleep = mood == BADGE_SPRITE_SLEEP;

    if (surface == NULL || surface->pixels == NULL) {
        return;
    }
    if (mood >= BADGE_SPRITE_MOOD_COUNT) {
        mood = BADGE_SPRITE_IDLE;
    }
    alert = mood == BADGE_SPRITE_ALERT;
    focus = mood == BADGE_SPRITE_FOCUS;
    sleep = mood == BADGE_SPRITE_SLEEP;

    if (focus || alert) {
        bob = (frame & 1U) ? -1 : 0;
    }

    switch (mood) {
    case BADGE_SPRITE_SLEEP:
        antenna = PIX_DIM;
        chest = PIX_DIM;
        core = PIX_LINE;
        break;
    case BADGE_SPRITE_FOCUS:
        antenna = PIX_ACCENT;
        chest = PIX_ACCENT;
        core = (frame & 1U) ? PIX_WHITE : PIX_ACCENT;
        break;
    case BADGE_SPRITE_ALERT:
        antenna = (frame & 1U) ? PIX_YELLOW : PIX_RED;
        chest = PIX_YELLOW;
        core = (frame & 1U) ? PIX_RED : PIX_YELLOW;
        break;
    default:
        antenna = PIX_GREEN;
        chest = PIX_GREEN;
        core = (frame % 4U) == 0U ? PIX_WHITE : PIX_GREEN;
        break;
    }

    badge_surface_clear(surface, PIX_BG);

    /* Ground shadow. */
    grid_rect(surface, 6, 22, 12, 1, PIX_PANEL);
    grid_rect(surface, 8, 23, 8, 1, PIX_DARK);

    /* Tail behind the body. */
    grid_rect(surface, 18, 17 + bob, 3, 2, PIX_CREAM);
    grid_rect(surface, 20, 15 + bob, 2, 3, PIX_CREAM);
    grid_rect(surface, 21, 15 + bob, 1, 1, PIX_ORANGE);

    /* Ears. */
    grid_rect(surface, 5, 4 + bob, 3, 4, PIX_CREAM);
    grid_rect(surface, 6, 5 + bob, 1, 2, PIX_ORANGE);
    grid_rect(surface, 16, 4 + bob, 3, 4, PIX_CREAM);
    grid_rect(surface, 17, 5 + bob, 1, 2, PIX_ORANGE);

    /* Antenna with mood lamp. */
    grid_rect(surface, 11, 2 + bob, 2, 3, PIX_LINE);
    grid_rect(surface, 10, 1 + bob, 4, 2, antenna);
    if (!sleep) {
        grid_rect(surface, 11, 1 + bob, 1, 1, PIX_WHITE);
    }

    /* Head with rounded corners. */
    grid_rect(surface, 5, 6 + bob, 14, 9, PIX_CREAM);
    grid_rect(surface, 4, 8 + bob, 16, 5, PIX_CREAM);
    grid_rect(surface, 5, 6 + bob, 1, 1, PIX_BG);
    grid_rect(surface, 18, 6 + bob, 1, 1, PIX_BG);
    grid_rect(surface, 4, 12 + bob, 1, 1, PIX_BG);
    grid_rect(surface, 19, 12 + bob, 1, 1, PIX_BG);
    /* Soft chin shade. */
    grid_rect(surface, 6, 14 + bob, 12, 1, PIX_SHADE);

    /* Body and feet. */
    grid_rect(surface, 7, 15 + bob, 10, 5, PIX_CREAM);
    grid_rect(surface, 7, 20 + bob, 10, 1, PIX_CREAM);
    grid_rect(surface, 8, 19 + bob, 1, 1, PIX_BG);
    grid_rect(surface, 15, 19 + bob, 1, 1, PIX_BG);
    grid_rect(surface, 15, 16 + bob, 1, 3, PIX_SHADE);
    grid_rect(surface, 8, 21 + bob, 2, 1, PIX_CREAM);
    grid_rect(surface, 14, 21 + bob, 2, 1, PIX_CREAM);

    /* Chest light. */
    grid_rect(surface, 11, 16 + bob, 2, 2, chest);
    grid_rect(surface, 11, 16 + bob, 1, 1, core);

    /* Cheeks. */
    if (!sleep) {
        grid_rect(surface, 6, 12 + bob, 2, 1, PIX_ORANGE);
        grid_rect(surface, 16, 12 + bob, 2, 1, PIX_ORANGE);
    }

    /* Eyes. */
    eyes_closed = sleep || (mood == BADGE_SPRITE_IDLE && (frame % 12U) == 11U);
    if (eyes_closed) {
        grid_rect(surface, 8, 11 + bob, 3, 1, PIX_INK);
        grid_rect(surface, 13, 11 + bob, 3, 1, PIX_INK);
    } else if (alert) {
        grid_rect(surface, 8, 10 + bob, 3, 3, PIX_INK);
        grid_rect(surface, 13, 10 + bob, 3, 3, PIX_INK);
        grid_rect(surface, 8, 10 + bob, 1, 1, PIX_WHITE);
        grid_rect(surface, 13, 10 + bob, 1, 1, PIX_WHITE);
    } else {
        grid_rect(surface, 8, 10 + bob, 2, 3, PIX_INK);
        grid_rect(surface, 14, 10 + bob, 2, 3, PIX_INK);
        grid_rect(surface, 8, 10 + bob, 1, 1, PIX_WHITE);
        grid_rect(surface, 14, 10 + bob, 1, 1, PIX_WHITE);
        if (focus) {
            grid_rect(surface, 8, 9 + bob, 2, 1, PIX_INK);
            grid_rect(surface, 14, 9 + bob, 2, 1, PIX_INK);
        }
    }

    /* Mouth. */
    if (alert) {
        grid_rect(surface, 11, 13 + bob, 2, 2, PIX_INK);
    } else if (focus) {
        grid_rect(surface, 11, 13 + bob, 2, 1, PIX_INK);
    } else if (sleep) {
        grid_rect(surface, 11, 13 + bob, 2, 1, PIX_INK);
    } else {
        grid_rect(surface, 10, 13 + bob, 1, 1, PIX_INK);
        grid_rect(surface, 11, 13 + bob, 2, 1, PIX_INK);
        grid_rect(surface, 13, 12 + bob, 1, 1, PIX_INK);
    }

    /* Mood extras around the head. */
    if (alert) {
        uint8_t mark = (frame & 1U) ? PIX_YELLOW : PIX_RED;
        grid_rect(surface, 20, 3, 2, 4, mark);
        grid_rect(surface, 20, 8, 2, 1, mark);
    } else if (sleep) {
        grid_rect(surface, 18, 3, 4, 1, PIX_DIM);
        grid_rect(surface, 20, 4, 2, 1, PIX_DIM);
        grid_rect(surface, 18, 5, 4, 1, PIX_DIM);
        grid_rect(surface, 21, 1, 2, 1, PIX_PURPLE);
        grid_rect(surface, 21, 2, 2, 1, PIX_PURPLE);
    } else if (focus) {
        if ((frame & 1U) == 0U) {
            grid_rect(surface, 2, 4, 2, 1, PIX_ACCENT);
            grid_rect(surface, 1, 6, 1, 1, PIX_ACCENT);
        } else {
            grid_rect(surface, 2, 6, 1, 1, PIX_ACCENT);
            grid_rect(surface, 3, 5, 1, 1, PIX_ACCENT);
        }
    } else if ((frame % 8U) == 4U) {
        grid_rect(surface, 2, 5, 1, 1, PIX_GREEN);
        grid_rect(surface, 2, 7, 1, 1, PIX_GREEN);
    }
}
