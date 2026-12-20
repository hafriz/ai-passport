// Minimal streaming PNG decoder for badge avatars.
//
// The AI PASSPORT app sends a 96x156 8-bit RGB PNG encoded as one stored
// deflate block, the same shape the official firmware accepts. This decoder
// deliberately supports only what that transfer needs: no palette, no
// interlace, no compressed deflate blocks. Filter types 0-4 are supported so a
// re-encoded avatar still decodes. The output is a square RGB565 avatar
// (96x96 centre crop scaled to 96x96) ready for the profile header.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BADGE_AVATAR_SIZE 112

#define BADGE_PNG_ROW_BYTES 288U
#define BADGE_PNG_RAW_BYTES (156U * 289U)

typedef struct {
    uint16_t *out;
    uint8_t prev[BADGE_PNG_ROW_BYTES];
    uint8_t cur[BADGE_PNG_ROW_BYTES];
    size_t feed_pos;
    size_t total_raw;
    uint32_t adler_a;
    uint32_t adler_b;
    uint8_t filter;
    int source_row;
    bool failed;

    uint8_t state;
    uint8_t signature[8];
    uint8_t signature_pos;
    uint8_t header[8];
    uint8_t header_pos;
    uint32_t chunk_length;
    uint32_t chunk_pos;
    uint8_t chunk_type[4];
    uint32_t crc;
    uint8_t crc_bytes[4];
    uint8_t crc_pos;
    uint8_t ihdr[13];
    uint8_t ihdr_pos;
    bool seen_ihdr;
    bool seen_idat;
    bool seen_iend;
    bool last_chunk_iend;

    uint8_t zlib_state;
    uint8_t zlib_cmf;
    uint8_t zlib_pos;
    uint8_t block_len_bytes[4];
    uint8_t block_len_pos;
    uint32_t stored_remaining;
    bool final_block;
    bool zlib_done;
    uint8_t adler_bytes[4];
    uint8_t adler_pos;
} badge_png_stream_t;

void badge_png_stream_init(badge_png_stream_t *stream, uint16_t *out_rgb565);
bool badge_png_stream_feed(badge_png_stream_t *stream, const uint8_t *data, size_t length);
bool badge_png_stream_finish(badge_png_stream_t *stream);

/* Decode a complete PNG in one call. Returns false on any unsupported or
 * malformed input. out_rgb565 holds BADGE_AVATAR_SIZE squared values. */
bool badge_png_decode_avatar(const uint8_t *png, size_t length, uint16_t *out_rgb565);

/* Exposed for host tests: convert one 8-bit RGB pixel to RGB565. */
uint16_t badge_png_rgb565(uint8_t red, uint8_t green, uint8_t blue);
