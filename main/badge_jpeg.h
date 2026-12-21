// Minimal JPEG header validation for the AI Passport album image transfer.
// Pure C so host tests exercise the parser directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BADGE_ALBUM_WIDTH 240U
#define BADGE_ALBUM_HEIGHT 320U

/* Returns true when data starts with a baseline 8-bit SOF0 JPEG header whose
 * image size is exactly 240x320. Progressive and non-baseline JPEGs are
 * rejected, matching the official AI Passport app's album constraint. */
bool badge_jpeg_check_album(const uint8_t *data, size_t length);
