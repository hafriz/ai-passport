#include "badge_jpeg.h"

#include <string.h>

static uint16_t read_be16(const uint8_t *data)
{
    return (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
}

bool badge_jpeg_check_album(const uint8_t *data, size_t length)
{
    size_t pos = 2U;

    if (data == NULL || length < 4U || data[0] != 0xFFU || data[1] != 0xD8U) {
        return false;
    }
    while (pos + 3U < length) {
        uint8_t marker;
        uint16_t segment_length;

        if (data[pos] != 0xFFU) {
            return false;
        }
        while (pos < length && data[pos] == 0xFFU) {
            ++pos;
        }
        if (pos >= length) {
            return false;
        }
        marker = data[pos++];
        if (marker == 0x00U || marker == 0x01U ||
            (marker >= 0xD0U && marker <= 0xD7U)) {
            continue;
        }
        if (marker == 0xD9U || marker == 0xDAU) {
            return false;
        }
        if (pos + 2U > length) {
            return false;
        }
        segment_length = read_be16(data + pos);
        if (segment_length < 2U || (size_t)segment_length > length - pos) {
            return false;
        }
        if (marker == 0xC0U) {
            const uint8_t *segment = data + pos + 2U;

            if (segment_length < 8U) {
                return false;
            }
            if (segment[0] != 8U ||
                read_be16(segment + 1U) != BADGE_ALBUM_HEIGHT ||
                read_be16(segment + 3U) != BADGE_ALBUM_WIDTH) {
                return false;
            }
            if (segment[5] != 1U && segment[5] != 3U) {
                return false;
            }
            return (size_t)segment_length >= 8U + 3U * (size_t)segment[5];
        }
        if (marker == 0xC1U || marker == 0xC2U || marker == 0xC3U ||
            marker == 0xC5U || marker == 0xC6U || marker == 0xC7U ||
            marker == 0xC9U || marker == 0xCAU || marker == 0xCBU ||
            marker == 0xCDU || marker == 0xCEU || marker == 0xCFU) {
            return false;
        }
        pos += segment_length;
    }
    return false;
}
