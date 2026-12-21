// TRAECARD (FoloToy AI Passport) BLE protocol helpers.
// Pure C (no ESP-IDF/LVGL) so host tests cover frame reassembly, the image
// stream, profile config parsing, and identity encoding directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_types.h"

#define BADGE_TC_FRAME_VERSION 0x01U
#define BADGE_TC_MAX_PAYLOAD 256U
#define BADGE_TC_STREAM_CHUNK 220U
#define BADGE_TC_IMAGE_MAX (48U * 1024U)
#define BADGE_TC_IDENTITY_LENGTH 72U

#define BADGE_TC_TYPE_FRAME 0x00U
#define BADGE_TC_TYPE_CONFIG 0x01U
#define BADGE_TC_TYPE_IMAGE 0x02U
#define BADGE_TC_TYPE_SCORE 0x03U
#define BADGE_TC_TYPE_CONTROL 0x07U

#define BADGE_TC_STATUS_ACK 0x00U
#define BADGE_TC_STATUS_DONE 0x01U
#define BADGE_TC_STATUS_BAD_FRAME 0x10U
#define BADGE_TC_STATUS_TIMEOUT 0x11U
#define BADGE_TC_STATUS_SEQUENCE 0x12U
#define BADGE_TC_STATUS_PARSE 0x13U
#define BADGE_TC_STATUS_NO_FIELDS 0x14U
#define BADGE_TC_STATUS_TOO_LONG 0x15U
#define BADGE_TC_STATUS_STORAGE 0x16U
#define BADGE_TC_STATUS_DECODE 0x17U
#define BADGE_TC_STATUS_UNSUPPORTED 0x18U
#define BADGE_TC_STATUS_IMAGE_FORMAT 0x19U
#define BADGE_TC_STATUS_IMAGE_INCOMPLETE 0x1aU
#define BADGE_TC_STATUS_BUSY 0x1bU
#define BADGE_TC_STATUS_NOT_READY 0x1cU
#define BADGE_TC_STATUS_AVATAR_NAME 0x1dU

/* Profile fields changed by one JSON config frame. Absent fields keep their
 * stored value. The official app edits nickname/title/intro; intro maps to the
 * badge's email/contact line, and an extended "email" key overrides it. */
typedef struct {
    bool has_name;
    bool has_title;
    bool has_email;
    char name[BADGE_PROFILE_NAME_MAX];
    char title[BADGE_PROFILE_TITLE_MAX];
    char email[BADGE_PROFILE_EMAIL_MAX];
    bool has_sleep_min;
    uint32_t sleep_min;
    bool has_time;
    uint32_t time_epoch;
} badge_tc_config_t;

/* Parses one JSON config frame. Returns BADGE_TC_STATUS_DONE on success or
 * BADGE_TC_STATUS_PARSE / BADGE_TC_STATUS_TOO_LONG. sleep_min is the official
 * app's auto screen-off time in minutes (0 disables automatic screen-off).
 * Unknown keys (time, img_mode, volume, ...) are validated and ignored. */
uint8_t badge_tc_parse_config(const uint8_t *json, size_t length, badge_tc_config_t *out);
bool badge_tc_config_has_changes(const badge_tc_config_t *config);

/* Builds the 72-byte identity value read by the AI Passport app. Returns the
 * number of bytes written (72) or 0 on invalid arguments. */
size_t badge_tc_build_identity(const char *sn, const char *hardware, bool provisioned,
                               uint8_t *out, size_t capacity);

/* Frame reassembler: [0x01][type][len lo][len hi][payload <= 256]. Writes may
 * split frames or pack several frames. A malformed header resets the parser
 * and reports BAD_FRAME through on_error. */
typedef struct {
    uint8_t header[4];
    size_t header_length;
    uint8_t payload[BADGE_TC_MAX_PAYLOAD];
    size_t payload_length;
    size_t payload_expected;
    bool in_payload;
} badge_tc_frame_parser_t;

typedef void (*badge_tc_frame_fn_t)(void *context, uint8_t type, const uint8_t *payload,
                                    size_t length);
typedef void (*badge_tc_error_fn_t)(void *context, uint8_t type, uint8_t status);

void badge_tc_frame_parser_init(badge_tc_frame_parser_t *parser);
bool badge_tc_frame_parser_feed(badge_tc_frame_parser_t *parser, const uint8_t *data,
                                size_t length, badge_tc_frame_fn_t on_frame,
                                badge_tc_error_fn_t on_error, void *context);

/* Image stream payloads: BEGIN [0x00][u32 LE length], DATA [0x01][<=220 bytes],
 * END [0x02]. The caller receives DATA bytes incrementally through a callback
 * (used to feed the streaming PNG decoder without buffering the whole image). */
typedef enum {
    BADGE_TC_STREAM_MORE = 0,
    BADGE_TC_STREAM_DONE,
    BADGE_TC_STREAM_ERROR,
} badge_tc_stream_result_t;

typedef bool (*badge_tc_stream_data_fn_t)(void *context, const uint8_t *data, size_t length);

typedef struct {
    badge_tc_stream_data_fn_t data_cb;
    void *data_context;
    size_t length;
    size_t expected;
    bool active;
} badge_tc_image_stream_t;

void badge_tc_image_stream_init(badge_tc_image_stream_t *stream,
                                badge_tc_stream_data_fn_t data_cb, void *data_context);
void badge_tc_image_stream_reset(badge_tc_image_stream_t *stream);
badge_tc_stream_result_t badge_tc_image_stream_feed(badge_tc_image_stream_t *stream,
                                                    const uint8_t *payload, size_t length,
                                                    uint8_t *status);
