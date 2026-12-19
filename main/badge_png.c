#include "badge_png.h"

#include <string.h>

#define PNG_SIGNATURE_SIZE 8U
#define PNG_SOURCE_W 96
#define PNG_SOURCE_H 156
#define PNG_COLOR_TYPE_RGB 2U
#define PNG_BIT_DEPTH 8U
#define PNG_ROW_BYTES ((size_t)PNG_SOURCE_W * 3U)
#define PNG_RAW_BYTES ((size_t)PNG_SOURCE_H * (1U + PNG_ROW_BYTES))
#define PNG_CROP_SIZE PNG_SOURCE_W
#define PNG_CROP_TOP ((PNG_SOURCE_H - PNG_CROP_SIZE) / 2)

static uint32_t read_be32(const uint8_t *data)
{
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t length)
{
    size_t i;

    for (i = 0; i < length; ++i) {
        unsigned bit;
        crc ^= data[i];
        for (bit = 0; bit < 8U; ++bit) {
            crc = (crc & 1U) != 0U ? (crc >> 1) ^ 0xedb88320U : crc >> 1;
        }
    }
    return crc;
}

static uint32_t png_chunk_crc(const uint8_t *type_and_data, size_t length)
{
    return crc32_update(0xffffffffU, type_and_data, length) ^ 0xffffffffU;
}

uint16_t badge_png_rgb565(uint8_t red, uint8_t green, uint8_t blue)
{
    return (uint16_t)(((uint16_t)(red >> 3) << 11) | ((uint16_t)(green >> 2) << 5) |
                      (uint16_t)(blue >> 3));
}

typedef struct {
    uint8_t prev[PNG_ROW_BYTES];
    uint8_t cur[PNG_ROW_BYTES];
    size_t feed_pos;
    size_t total_raw;
    uint8_t filter;
    int source_row;
    uint32_t adler_a;
    uint32_t adler_b;
    uint16_t *out;
    bool failed;
} row_decoder_t;

static uint8_t paeth_predictor(int left, int up, int up_left)
{
    int estimate = left + up - up_left;
    int distance_left = estimate - left;
    int distance_up = estimate - up;
    int distance_up_left = estimate - up_left;

    if (distance_left < 0) {
        distance_left = -distance_left;
    }
    if (distance_up < 0) {
        distance_up = -distance_up;
    }
    if (distance_up_left < 0) {
        distance_up_left = -distance_up_left;
    }
    if (distance_left <= distance_up && distance_left <= distance_up_left) {
        return (uint8_t)left;
    }
    if (distance_up <= distance_up_left) {
        return (uint8_t)up;
    }
    return (uint8_t)up_left;
}

static int downsample_coord(int destination)
{
    return ((destination * PNG_CROP_SIZE) + (BADGE_AVATAR_SIZE / 2)) / BADGE_AVATAR_SIZE;
}

static void row_decoder_finish_row(row_decoder_t *decoder)
{
    size_t i;
    int dy;

    switch (decoder->filter) {
    case 0:
        break;
    case 1:
        for (i = 3U; i < PNG_ROW_BYTES; ++i) {
            decoder->cur[i] = (uint8_t)(decoder->cur[i] + decoder->cur[i - 3U]);
        }
        break;
    case 2:
        for (i = 0; i < PNG_ROW_BYTES; ++i) {
            decoder->cur[i] = (uint8_t)(decoder->cur[i] + decoder->prev[i]);
        }
        break;
    case 3:
        for (i = 0; i < PNG_ROW_BYTES; ++i) {
            int left = i >= 3U ? decoder->cur[i - 3U] : 0;
            int up = decoder->prev[i];
            decoder->cur[i] = (uint8_t)(decoder->cur[i] + (uint8_t)((left + up) / 2));
        }
        break;
    case 4:
        for (i = 0; i < PNG_ROW_BYTES; ++i) {
            int left = i >= 3U ? decoder->cur[i - 3U] : 0;
            int up = decoder->prev[i];
            int up_left = i >= 3U ? decoder->prev[i - 3U] : 0;
            decoder->cur[i] = (uint8_t)(decoder->cur[i] + paeth_predictor(left, up, up_left));
        }
        break;
    default:
        decoder->failed = true;
        return;
    }

    for (dy = 0; dy < BADGE_AVATAR_SIZE; ++dy) {
        int cropped_row = decoder->source_row - PNG_CROP_TOP;
        int x;

        if (cropped_row < 0 || cropped_row >= PNG_CROP_SIZE ||
            downsample_coord(dy) != cropped_row) {
            continue;
        }
        for (x = 0; x < BADGE_AVATAR_SIZE; ++x) {
            size_t sx = (size_t)downsample_coord(x) * 3U;
            decoder->out[dy * BADGE_AVATAR_SIZE + x] = badge_png_rgb565(
                decoder->cur[sx], decoder->cur[sx + 1U], decoder->cur[sx + 2U]);
        }
    }

    memcpy(decoder->prev, decoder->cur, PNG_ROW_BYTES);
    ++decoder->source_row;
}

/* Note: downsample_coord() maps the original 96-pixel wide row to the 76-pixel
 * avatar using the full width; the cropped height maps 96 rows to 76 rows. */
static void row_decoder_feed(row_decoder_t *decoder, const uint8_t *data, size_t length)
{
    size_t i;

    if (decoder->failed) {
        return;
    }
    for (i = 0; i < length; ++i) {
        uint8_t value = data[i];

        decoder->adler_a = (decoder->adler_a + value) % 65521U;
        decoder->adler_b = (decoder->adler_b + decoder->adler_a) % 65521U;
        if (decoder->feed_pos == 0U) {
            decoder->filter = value;
            decoder->feed_pos = 1U;
        } else {
            decoder->cur[decoder->feed_pos - 1U] = value;
            ++decoder->feed_pos;
            if (decoder->feed_pos == PNG_ROW_BYTES + 1U) {
                row_decoder_finish_row(decoder);
                decoder->feed_pos = 0U;
                if (decoder->failed) {
                    return;
                }
            }
        }
    }
}

bool badge_png_decode_avatar(const uint8_t *png, size_t length, uint16_t *out_rgb565)
{
    static const uint8_t signature[PNG_SIGNATURE_SIZE] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a,
    };
    const uint8_t *idat = NULL;
    size_t idat_length = 0;
    size_t offset = PNG_SIGNATURE_SIZE;
    bool seen_ihdr = false;
    bool seen_iend = false;
    size_t zlib_pos;
    bool final_block = false;
    row_decoder_t decoder;

    if (png == NULL || out_rgb565 == NULL || length < PNG_SIGNATURE_SIZE ||
        memcmp(png, signature, PNG_SIGNATURE_SIZE) != 0) {
        return false;
    }

    while (offset + 12U <= length && !seen_iend) {
        uint32_t chunk_length = read_be32(png + offset);
        const uint8_t *chunk_type = png + offset + 4U;
        const uint8_t *chunk_data = png + offset + 8U;
        size_t chunk_total;

        if (chunk_length > length - offset - 12U) {
            return false;
        }
        chunk_total = (size_t)chunk_length + 12U;
        if (read_be32(chunk_data + chunk_length) !=
            png_chunk_crc(chunk_type, (size_t)chunk_length + 4U)) {
            return false;
        }

        if (memcmp(chunk_type, "IHDR", 4U) == 0) {
            if (seen_ihdr || chunk_length != 13U) {
                return false;
            }
            if (read_be32(chunk_data) != (uint32_t)PNG_SOURCE_W ||
                read_be32(chunk_data + 4U) != (uint32_t)PNG_SOURCE_H ||
                chunk_data[8] != PNG_BIT_DEPTH || chunk_data[9] != PNG_COLOR_TYPE_RGB ||
                chunk_data[10] != 0U || chunk_data[11] != 0U || chunk_data[12] != 0U) {
                return false;
            }
            seen_ihdr = true;
        } else if (memcmp(chunk_type, "IDAT", 4U) == 0) {
            if (!seen_ihdr || idat != NULL || chunk_length == 0U) {
                return false;
            }
            idat = chunk_data;
            idat_length = chunk_length;
        } else if (memcmp(chunk_type, "IEND", 4U) == 0) {
            if (!seen_ihdr || idat == NULL || chunk_length != 0U) {
                return false;
            }
            seen_iend = true;
        } else if ((chunk_type[0] & 0x20U) == 0U) {
            /* Unknown critical chunk cannot be safely ignored. */
            return false;
        }
        offset += chunk_total;
    }
    if (!seen_ihdr || idat == NULL || !seen_iend || offset != length) {
        return false;
    }
    if (idat_length < 6U || idat[0] != 0x78U || (idat[1] & 0x20U) != 0U ||
        ((((unsigned)idat[0] << 8) | idat[1]) % 31U) != 0U) {
        return false;
    }

    memset(&decoder, 0, sizeof(decoder));
    decoder.adler_a = 1U;
    decoder.out = out_rgb565;

    zlib_pos = 2U;
    while (!final_block) {
        unsigned block_type;
        uint16_t block_length;
        uint16_t complement;

        if (zlib_pos >= idat_length) {
            return false;
        }
        final_block = (idat[zlib_pos] & 1U) != 0U;
        block_type = (idat[zlib_pos] >> 1) & 3U;
        ++zlib_pos;
        if (block_type != 0U) {
            /* Only stored deflate blocks are emitted by the AI Passport app. */
            return false;
        }
        if (idat_length - zlib_pos < 4U) {
            return false;
        }
        block_length = (uint16_t)((uint16_t)idat[zlib_pos] |
                                  ((uint16_t)idat[zlib_pos + 1U] << 8));
        complement = (uint16_t)((uint16_t)idat[zlib_pos + 2U] |
                                ((uint16_t)idat[zlib_pos + 3U] << 8));
        zlib_pos += 4U;
        if ((uint16_t)~block_length != complement ||
            block_length > idat_length - zlib_pos ||
            (size_t)block_length > PNG_RAW_BYTES - decoder.total_raw) {
            return false;
        }
        row_decoder_feed(&decoder, idat + zlib_pos, block_length);
        if (decoder.failed) {
            return false;
        }
        decoder.total_raw += block_length;
        zlib_pos += block_length;
    }
    if (decoder.source_row != PNG_SOURCE_H || decoder.feed_pos != 0U ||
        decoder.total_raw != PNG_RAW_BYTES || idat_length - zlib_pos != 4U) {
        return false;
    }
    if (read_be32(idat + zlib_pos) !=
        ((decoder.adler_b << 16) | decoder.adler_a)) {
        return false;
    }
    return true;
}
