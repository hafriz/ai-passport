// Minimal PNG decoder for badge avatars.
//
// The AI PASSPORT app sends a 96x156 8-bit RGB PNG encoded as one stored
// deflate block, the same shape the official firmware accepts. This decoder
// deliberately supports only what that transfer needs: no palette, no
// interlace, no compressed deflate blocks. Filter types 0-4 are supported so a
// re-encoded avatar still decodes. The output is a square RGB565 avatar
// (96x96 centre crop scaled to 60x60) ready for the profile header.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BADGE_AVATAR_SIZE 60

/* Decode `png` into `out_rgb565`, which must hold BADGE_AVATAR_SIZE squared
 * uint16_t values. Returns false on any unsupported or malformed input. */
bool badge_png_decode_avatar(const uint8_t *png, size_t length, uint16_t *out_rgb565);

/* Exposed for host tests: convert one 8-bit RGB pixel to RGB565. */
uint16_t badge_png_rgb565(uint8_t red, uint8_t green, uint8_t blue);
