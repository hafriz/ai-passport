#include "badge_png.h"

#include <string.h>

#define PNG_SOURCE_W 96
#define PNG_SOURCE_H 156
#define PNG_ROW_BYTES BADGE_PNG_ROW_BYTES
#define PNG_RAW_BYTES BADGE_PNG_RAW_BYTES
#define PNG_CROP_SIZE PNG_SOURCE_W
#define PNG_CROP_TOP ((PNG_SOURCE_H - PNG_CROP_SIZE) / 2)
#define PNG_CHUNK_MAX (256U * 1024U)

enum {
    PNG_STATE_SIGNATURE = 0,
    PNG_STATE_CHUNK_HEADER,
    PNG_STATE_CHUNK_DATA,
    PNG_STATE_CHUNK_CRC,
    PNG_STATE_DONE,
    PNG_STATE_FAILED,
};

enum {
    ZLIB_STATE_HEADER0 = 0,
    ZLIB_STATE_HEADER1,
    ZLIB_STATE_BLOCK_HEADER,
    ZLIB_STATE_BLOCK_LEN,
    ZLIB_STATE_BLOCK_DATA,
    ZLIB_STATE_ADLER,
    ZLIB_STATE_DONE,
};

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

uint16_t badge_png_rgb565(uint8_t red, uint8_t green, uint8_t blue)
{
    return (uint16_t)(((uint16_t)(red >> 3) << 11) | ((uint16_t)(green >> 2) << 5) |
                      (uint16_t)(blue >> 3));
}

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

static bool finish_row(badge_png_stream_t *stream)
{
    size_t i;
    int dy;

    switch (stream->filter) {
    case 0:
        break;
    case 1:
        for (i = 3U; i < PNG_ROW_BYTES; ++i) {
            stream->cur[i] = (uint8_t)(stream->cur[i] + stream->cur[i - 3U]);
        }
        break;
    case 2:
        for (i = 0; i < PNG_ROW_BYTES; ++i) {
            stream->cur[i] = (uint8_t)(stream->cur[i] + stream->prev[i]);
        }
        break;
    case 3:
        for (i = 0; i < PNG_ROW_BYTES; ++i) {
            int left = i >= 3U ? stream->cur[i - 3U] : 0;
            int up = stream->prev[i];
            stream->cur[i] = (uint8_t)(stream->cur[i] + (uint8_t)((left + up) / 2));
        }
        break;
    case 4:
        for (i = 0; i < PNG_ROW_BYTES; ++i) {
            int left = i >= 3U ? stream->cur[i - 3U] : 0;
            int up = stream->prev[i];
            int up_left = i >= 3U ? stream->prev[i - 3U] : 0;
            stream->cur[i] = (uint8_t)(stream->cur[i] + paeth_predictor(left, up, up_left));
        }
        break;
    default:
        return false;
    }

    for (dy = 0; dy < BADGE_AVATAR_SIZE; ++dy) {
        int cropped_row = stream->source_row - PNG_CROP_TOP;
        int x;

        if (cropped_row < 0 || cropped_row >= PNG_CROP_SIZE ||
            downsample_coord(dy) != cropped_row) {
            continue;
        }
        for (x = 0; x < BADGE_AVATAR_SIZE; ++x) {
            size_t sx = (size_t)downsample_coord(x) * 3U;
            stream->out[dy * BADGE_AVATAR_SIZE + x] = badge_png_rgb565(
                stream->cur[sx], stream->cur[sx + 1U], stream->cur[sx + 2U]);
        }
    }

    memcpy(stream->prev, stream->cur, PNG_ROW_BYTES);
    ++stream->source_row;
    return true;
}

static bool feed_raw_byte(badge_png_stream_t *stream, uint8_t value)
{
    stream->adler_a = (stream->adler_a + value) % 65521U;
    stream->adler_b = (stream->adler_b + stream->adler_a) % 65521U;
    if (stream->feed_pos == 0U) {
        stream->filter = value;
        stream->feed_pos = 1U;
    } else {
        stream->cur[stream->feed_pos - 1U] = value;
        ++stream->feed_pos;
        if (stream->feed_pos == PNG_ROW_BYTES + 1U) {
            if (!finish_row(stream)) {
                return false;
            }
            stream->feed_pos = 0U;
        }
    }
    return stream->source_row <= PNG_SOURCE_H;
}

static bool feed_zlib_byte(badge_png_stream_t *stream, uint8_t value)
{
    switch (stream->zlib_state) {
    case ZLIB_STATE_HEADER0:
        stream->zlib_cmf = value;
        stream->zlib_state = ZLIB_STATE_HEADER1;
        return true;
    case ZLIB_STATE_HEADER1:
        if ((stream->zlib_cmf & 0x0fU) != 8U || (value & 0x20U) != 0U ||
            ((((unsigned)stream->zlib_cmf << 8) | value) % 31U) != 0U) {
            return false;
        }
        stream->zlib_state = ZLIB_STATE_BLOCK_HEADER;
        return true;
    case ZLIB_STATE_BLOCK_HEADER:
        stream->final_block = (value & 1U) != 0U;
        if (((value >> 1) & 3U) != 0U) {
            return false;
        }
        stream->block_len_pos = 0U;
        stream->zlib_state = ZLIB_STATE_BLOCK_LEN;
        return true;
    case ZLIB_STATE_BLOCK_LEN: {
        uint16_t length;
        uint16_t complement;

        stream->block_len_bytes[stream->block_len_pos++] = value;
        if (stream->block_len_pos < 4U) {
            return true;
        }
        length = (uint16_t)((uint16_t)stream->block_len_bytes[0] |
                            ((uint16_t)stream->block_len_bytes[1] << 8));
        complement = (uint16_t)((uint16_t)stream->block_len_bytes[2] |
                                ((uint16_t)stream->block_len_bytes[3] << 8));
        if ((uint16_t)~length != complement) {
            return false;
        }
        if ((size_t)length > PNG_RAW_BYTES - stream->total_raw) {
            return false;
        }
        stream->stored_remaining = length;
        if (length == 0U) {
            stream->zlib_state = stream->final_block ? ZLIB_STATE_ADLER
                                                     : ZLIB_STATE_BLOCK_HEADER;
            if (stream->zlib_state == ZLIB_STATE_ADLER) {
                stream->adler_pos = 0U;
            }
        } else {
            stream->zlib_state = ZLIB_STATE_BLOCK_DATA;
        }
        return true;
    }
    case ZLIB_STATE_BLOCK_DATA:
        if (stream->stored_remaining == 0U) {
            return false;
        }
        if (stream->total_raw >= PNG_RAW_BYTES) {
            return false;
        }
        if (!feed_raw_byte(stream, value)) {
            return false;
        }
        ++stream->total_raw;
        --stream->stored_remaining;
        if (stream->stored_remaining == 0U) {
            if (stream->final_block) {
                stream->zlib_state = ZLIB_STATE_ADLER;
                stream->adler_pos = 0U;
            } else {
                stream->zlib_state = ZLIB_STATE_BLOCK_HEADER;
            }
        }
        return true;
    case ZLIB_STATE_ADLER:
        stream->adler_bytes[stream->adler_pos++] = value;
        if (stream->adler_pos < 4U) {
            return true;
        }
        {
            uint32_t expected = ((uint32_t)stream->adler_bytes[0] << 24) |
                                ((uint32_t)stream->adler_bytes[1] << 16) |
                                ((uint32_t)stream->adler_bytes[2] << 8) |
                                stream->adler_bytes[3];
            if (expected != ((stream->adler_b << 16) | stream->adler_a)) {
                return false;
            }
        }
        stream->zlib_done = true;
        stream->zlib_state = ZLIB_STATE_DONE;
        return true;
    case ZLIB_STATE_DONE:
        return false;
    default:
        return false;
    }
}

static bool process_chunk_data_byte(badge_png_stream_t *stream, uint8_t value)
{
    const uint8_t *type = stream->chunk_type;

    if (memcmp(type, "IDAT", 4U) == 0) {
        return feed_zlib_byte(stream, value);
    }
    if (memcmp(type, "IHDR", 4U) == 0) {
        if (stream->ihdr_pos < sizeof(stream->ihdr)) {
            stream->ihdr[stream->ihdr_pos] = value;
        }
        ++stream->ihdr_pos;
        return true;
    }
    /* Ancillary chunk data is ignored after CRC validation. */
    return true;
}

bool badge_png_stream_feed(badge_png_stream_t *stream, const uint8_t *data, size_t length)
{
    static const uint8_t signature[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
    size_t i;

    if (stream == NULL || stream->out == NULL) {
        return false;
    }
    if (stream->state == PNG_STATE_FAILED || stream->state == PNG_STATE_DONE) {
        if (length > 0U) {
            stream->state = PNG_STATE_FAILED;
            stream->failed = true;
            return false;
        }
        return !stream->failed;
    }
    for (i = 0; i < length; ++i) {
        uint8_t value = data[i];

        if (stream->state == PNG_STATE_SIGNATURE) {
            stream->signature[stream->signature_pos++] = value;
            if (stream->signature_pos < sizeof(stream->signature)) {
                continue;
            }
            if (memcmp(stream->signature, signature, sizeof(signature)) != 0) {
                stream->state = PNG_STATE_FAILED;
                stream->failed = true;
                return false;
            }
            stream->state = PNG_STATE_CHUNK_HEADER;
            stream->header_pos = 0U;
        } else if (stream->state == PNG_STATE_CHUNK_HEADER) {
            stream->header[stream->header_pos++] = value;
            if (stream->header_pos < sizeof(stream->header)) {
                continue;
            }
            stream->chunk_length = ((uint32_t)stream->header[0] << 24) |
                                   ((uint32_t)stream->header[1] << 16) |
                                   ((uint32_t)stream->header[2] << 8) |
                                   stream->header[3];
            memcpy(stream->chunk_type, stream->header + 4, 4U);
            if (stream->chunk_length > PNG_CHUNK_MAX) {
                stream->state = PNG_STATE_FAILED;
                stream->failed = true;
                return false;
            }
            stream->crc = crc32_update(0xffffffffU, stream->chunk_type, 4U);
            stream->chunk_pos = 0U;
            if (memcmp(stream->chunk_type, "IHDR", 4U) == 0) {
                if (stream->seen_ihdr || stream->chunk_length != 13U) {
                    stream->state = PNG_STATE_FAILED;
                    stream->failed = true;
                    return false;
                }
                stream->ihdr_pos = 0U;
            } else if (memcmp(stream->chunk_type, "IDAT", 4U) == 0) {
                if (!stream->seen_ihdr || stream->seen_idat || stream->chunk_length == 0U ||
                    stream->seen_iend) {
                    stream->state = PNG_STATE_FAILED;
                    stream->failed = true;
                    return false;
                }
                stream->seen_idat = true;
                stream->zlib_state = ZLIB_STATE_HEADER0;
            } else if (memcmp(stream->chunk_type, "IEND", 4U) == 0) {
                if (!stream->seen_ihdr || !stream->seen_idat || stream->chunk_length != 0U ||
                    stream->seen_iend) {
                    stream->state = PNG_STATE_FAILED;
                    stream->failed = true;
                    return false;
                }
                stream->seen_iend = true;
            } else if ((stream->chunk_type[0] & 0x20U) == 0U) {
                stream->state = PNG_STATE_FAILED;
                stream->failed = true;
                return false;
            }
            stream->state = stream->chunk_length == 0U ? PNG_STATE_CHUNK_CRC
                                                       : PNG_STATE_CHUNK_DATA;
            stream->crc_pos = 0U;
        } else if (stream->state == PNG_STATE_CHUNK_DATA) {
            stream->crc = crc32_update(stream->crc, &value, 1U);
            if (!process_chunk_data_byte(stream, value)) {
                stream->state = PNG_STATE_FAILED;
                stream->failed = true;
                return false;
            }
            ++stream->chunk_pos;
            if (stream->chunk_pos == stream->chunk_length) {
                if (memcmp(stream->chunk_type, "IHDR", 4U) == 0) {
                    if (stream->ihdr_pos != 13U || stream->ihdr[0] != 0U ||
                        stream->ihdr[1] != 0U || stream->ihdr[2] != 0U ||
                        stream->ihdr[3] != 96U || stream->ihdr[4] != 0U ||
                        stream->ihdr[5] != 0U || stream->ihdr[6] != 0U ||
                        stream->ihdr[7] != 156U || stream->ihdr[8] != 8U ||
                        stream->ihdr[9] != 2U || stream->ihdr[10] != 0U ||
                        stream->ihdr[11] != 0U || stream->ihdr[12] != 0U) {
                        stream->state = PNG_STATE_FAILED;
                        stream->failed = true;
                        return false;
                    }
                    stream->seen_ihdr = true;
                } else if (memcmp(stream->chunk_type, "IDAT", 4U) == 0 &&
                           (!stream->zlib_done ||
                            stream->zlib_state != ZLIB_STATE_DONE)) {
                    stream->state = PNG_STATE_FAILED;
                    stream->failed = true;
                    return false;
                }
                stream->state = PNG_STATE_CHUNK_CRC;
                stream->crc_pos = 0U;
            }
        } else if (stream->state == PNG_STATE_CHUNK_CRC) {
            stream->crc_bytes[stream->crc_pos++] = value;
            if (stream->crc_pos < 4U) {
                continue;
            }
            {
                uint32_t expected = ((uint32_t)stream->crc_bytes[0] << 24) |
                                    ((uint32_t)stream->crc_bytes[1] << 16) |
                                    ((uint32_t)stream->crc_bytes[2] << 8) |
                                    stream->crc_bytes[3];
                if (expected != (stream->crc ^ 0xffffffffU)) {
                    stream->state = PNG_STATE_FAILED;
                    stream->failed = true;
                    return false;
                }
            }
            stream->last_chunk_iend = memcmp(stream->chunk_type, "IEND", 4U) == 0;
            if (stream->last_chunk_iend) {
                stream->state = PNG_STATE_DONE;
            } else {
                stream->state = PNG_STATE_CHUNK_HEADER;
                stream->header_pos = 0U;
            }
        } else {
            stream->state = PNG_STATE_FAILED;
            stream->failed = true;
            return false;
        }
    }
    return !stream->failed;
}

void badge_png_stream_init(badge_png_stream_t *stream, uint16_t *out_rgb565)
{
    if (stream == NULL) {
        return;
    }
    memset(stream, 0, sizeof(*stream));
    stream->out = out_rgb565;
    stream->adler_a = 1U;
    stream->state = PNG_STATE_SIGNATURE;
}

bool badge_png_stream_finish(badge_png_stream_t *stream)
{
    if (stream == NULL || stream->out == NULL) {
        return false;
    }
    if (stream->state == PNG_STATE_FAILED || stream->failed ||
        stream->state != PNG_STATE_DONE || !stream->seen_ihdr || !stream->seen_idat ||
        !stream->seen_iend || !stream->last_chunk_iend || !stream->zlib_done ||
        stream->source_row != PNG_SOURCE_H || stream->feed_pos != 0U ||
        stream->total_raw != PNG_RAW_BYTES) {
        if (stream != NULL) {
            stream->state = PNG_STATE_FAILED;
            stream->failed = true;
        }
        return false;
    }
    return true;
}

bool badge_png_decode_avatar(const uint8_t *png, size_t length, uint16_t *out_rgb565)
{
    badge_png_stream_t stream;

    if (png == NULL || out_rgb565 == NULL) {
        return false;
    }
    badge_png_stream_init(&stream, out_rgb565);
    if (!badge_png_stream_feed(&stream, png, length)) {
        return false;
    }
    return badge_png_stream_finish(&stream);
}
