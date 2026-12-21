#include "badge_workcard.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* JSON config frame                                                   */
/* ------------------------------------------------------------------ */

#define TC_JSON_MAX_DEPTH 8U

typedef struct {
    const uint8_t *data;
    size_t length;
    size_t pos;
} tc_json_t;

typedef enum {
    TC_STR_OK = 0,
    TC_STR_TOO_LONG,
    TC_STR_INVALID,
} tc_str_result_t;

static void tc_json_skip_ws(tc_json_t *json)
{
    while (json->pos < json->length) {
        uint8_t c = json->data[json->pos];

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++json->pos;
        } else {
            break;
        }
    }
}

static bool tc_json_hex4(tc_json_t *json, uint16_t *out)
{
    uint16_t value = 0;
    unsigned i;

    if (json->length - json->pos < 4U) {
        return false;
    }
    for (i = 0; i < 4U; ++i) {
        uint8_t c = json->data[json->pos++];

        value = (uint16_t)(value << 4);
        if (c >= '0' && c <= '9') {
            value |= (uint16_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= (uint16_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            value |= (uint16_t)(c - 'A' + 10);
        } else {
            return false;
        }
    }
    *out = value;
    return true;
}

static void tc_json_emit(char *dst, size_t capacity, size_t *length, bool *overflow,
                         uint32_t codepoint)
{
    char output;

    if (codepoint == '\n' || codepoint == '\r' || codepoint == '\t') {
        output = ' ';
    } else if (codepoint >= 0x20U && codepoint <= 0x7eU) {
        output = (char)codepoint;
    } else {
        output = '?';
    }
    if (dst != NULL && capacity > 0U) {
        if (*length + 1U < capacity) {
            dst[*length] = output;
        } else {
            *overflow = true;
        }
    }
    ++(*length);
}

/* Parses a JSON string starting at the opening quote (or with leading
 * whitespace). capacity==0 discards the value while validating syntax. */
static tc_str_result_t tc_json_string(tc_json_t *json, char *dst, size_t capacity)
{
    size_t length = 0;
    bool overflow = false;

    tc_json_skip_ws(json);
    if (json->pos >= json->length || json->data[json->pos] != '"') {
        return TC_STR_INVALID;
    }
    ++json->pos;
    if (dst != NULL && capacity > 0U) {
        dst[0] = '\0';
    }
    while (json->pos < json->length) {
        uint8_t c = json->data[json->pos++];

        if (c == '"') {
            if (dst != NULL && capacity > 0U) {
                const size_t at = length < capacity ? length : capacity - 1U;
                dst[at] = '\0';
            }
            return overflow ? TC_STR_TOO_LONG : TC_STR_OK;
        }
        if (c < 0x20U) {
            return TC_STR_INVALID;
        }
        if (c == '\\') {
            uint32_t codepoint;
            uint8_t escape;

            if (json->pos >= json->length) {
                return TC_STR_INVALID;
            }
            escape = json->data[json->pos++];
            switch (escape) {
            case '"':
            case '\\':
            case '/':
                codepoint = escape;
                break;
            case 'b':
                codepoint = 0x08U;
                break;
            case 'f':
                codepoint = 0x0cU;
                break;
            case 'n':
                codepoint = '\n';
                break;
            case 'r':
                codepoint = '\r';
                break;
            case 't':
                codepoint = '\t';
                break;
            case 'u': {
                uint16_t first;

                if (!tc_json_hex4(json, &first)) {
                    return TC_STR_INVALID;
                }
                if (first >= 0xd800U && first <= 0xdbffU) {
                    uint16_t second;

                    if (json->length - json->pos < 6U ||
                        json->data[json->pos] != '\\' ||
                        json->data[json->pos + 1U] != 'u') {
                        return TC_STR_INVALID;
                    }
                    json->pos += 2U;
                    if (!tc_json_hex4(json, &second) || second < 0xdc00U ||
                        second > 0xdfffU) {
                        return TC_STR_INVALID;
                    }
                    codepoint = 0x10000U + (((uint32_t)first - 0xd800U) << 10) +
                                ((uint32_t)second - 0xdc00U);
                } else if (first >= 0xdc00U && first <= 0xdfffU) {
                    return TC_STR_INVALID;
                } else {
                    codepoint = first;
                }
                break;
            }
            default:
                return TC_STR_INVALID;
            }
            tc_json_emit(dst, capacity, &length, &overflow, codepoint);
            continue;
        }
        if (c < 0x80U) {
            tc_json_emit(dst, capacity, &length, &overflow, c);
            continue;
        }
        {
            size_t extra;
            size_t i;

            if (c >= 0xc2U && c <= 0xdfU) {
                extra = 1U;
            } else if (c >= 0xe0U && c <= 0xefU) {
                extra = 2U;
            } else if (c >= 0xf0U && c <= 0xf4U) {
                extra = 3U;
            } else {
                return TC_STR_INVALID;
            }
            if (json->length - json->pos < extra) {
                return TC_STR_INVALID;
            }
            for (i = 0; i < extra; ++i) {
                uint8_t cont = json->data[json->pos + i];
                if (cont < 0x80U || cont > 0xbfU) {
                    return TC_STR_INVALID;
                }
            }
            json->pos += extra;
            tc_json_emit(dst, capacity, &length, &overflow, 0xfffdU);
        }
    }
    return TC_STR_INVALID;
}

static bool tc_json_number(tc_json_t *json)
{
    size_t start;

    tc_json_skip_ws(json);
    start = json->pos;
    if (json->pos < json->length && json->data[json->pos] == '-') {
        ++json->pos;
    }
    if (json->pos >= json->length) {
        return false;
    }
    if (json->data[json->pos] == '0') {
        ++json->pos;
    } else if (json->data[json->pos] >= '1' && json->data[json->pos] <= '9') {
        while (json->pos < json->length && json->data[json->pos] >= '0' &&
               json->data[json->pos] <= '9') {
            ++json->pos;
        }
    } else {
        return false;
    }
    if (json->pos < json->length && json->data[json->pos] == '.') {
        ++json->pos;
        if (json->pos >= json->length || json->data[json->pos] < '0' ||
            json->data[json->pos] > '9') {
            return false;
        }
        while (json->pos < json->length && json->data[json->pos] >= '0' &&
               json->data[json->pos] <= '9') {
            ++json->pos;
        }
    }
    if (json->pos < json->length &&
        (json->data[json->pos] == 'e' || json->data[json->pos] == 'E')) {
        ++json->pos;
        if (json->pos < json->length &&
            (json->data[json->pos] == '+' || json->data[json->pos] == '-')) {
            ++json->pos;
        }
        if (json->pos >= json->length || json->data[json->pos] < '0' ||
            json->data[json->pos] > '9') {
            return false;
        }
        while (json->pos < json->length && json->data[json->pos] >= '0' &&
               json->data[json->pos] <= '9') {
            ++json->pos;
        }
    }
    return json->pos > start;
}

typedef enum {
    TC_UINT_OK = 0,
    TC_UINT_INVALID,
    TC_UINT_TOO_LONG,
} tc_uint_result_t;

/* Parses a non-negative JSON integer (no sign, fraction or exponent). */
static tc_uint_result_t tc_json_uint(tc_json_t *json, uint32_t *out)
{
    uint64_t value = 0;
    bool overflow = false;
    size_t digits = 0;

    tc_json_skip_ws(json);
    if (json->pos >= json->length) {
        return TC_UINT_INVALID;
    }
    if (json->data[json->pos] == '0') {
        ++json->pos;
        ++digits;
        if (json->pos < json->length && json->data[json->pos] >= '0' &&
            json->data[json->pos] <= '9') {
            return TC_UINT_INVALID;
        }
    } else if (json->data[json->pos] >= '1' && json->data[json->pos] <= '9') {
        while (json->pos < json->length && json->data[json->pos] >= '0' &&
               json->data[json->pos] <= '9') {
            uint32_t digit = (uint32_t)(json->data[json->pos] - '0');
            value = value * 10U + digit;
            if (value > UINT32_MAX) {
                overflow = true;
                value = UINT32_MAX;
            }
            ++json->pos;
            ++digits;
        }
    } else {
        return TC_UINT_INVALID;
    }
    (void)digits;
    if (json->pos < json->length &&
        (json->data[json->pos] == '.' || json->data[json->pos] == 'e' ||
         json->data[json->pos] == 'E')) {
        return TC_UINT_INVALID;
    }
    if (overflow) {
        return TC_UINT_TOO_LONG;
    }
    if (out != NULL) {
        *out = (uint32_t)value;
    }
    return TC_UINT_OK;
}

static bool tc_json_literal(tc_json_t *json, const char *literal)
{
    size_t length = strlen(literal);

    tc_json_skip_ws(json);
    if (json->length - json->pos < length ||
        memcmp(json->data + json->pos, literal, length) != 0) {
        return false;
    }
    json->pos += length;
    return true;
}

static bool tc_json_skip_value(tc_json_t *json, unsigned depth);

static bool tc_json_skip_object(tc_json_t *json, unsigned depth)
{
    tc_json_skip_ws(json);
    if (json->pos >= json->length || json->data[json->pos] != '{') {
        return false;
    }
    ++json->pos;
    tc_json_skip_ws(json);
    if (json->pos < json->length && json->data[json->pos] == '}') {
        ++json->pos;
        return true;
    }
    for (;;) {
        if (tc_json_string(json, NULL, 0U) != TC_STR_OK) {
            return false;
        }
        tc_json_skip_ws(json);
        if (json->pos >= json->length || json->data[json->pos] != ':') {
            return false;
        }
        ++json->pos;
        if (!tc_json_skip_value(json, depth + 1U)) {
            return false;
        }
        tc_json_skip_ws(json);
        if (json->pos >= json->length) {
            return false;
        }
        if (json->data[json->pos] == '}') {
            ++json->pos;
            return true;
        }
        if (json->data[json->pos] != ',') {
            return false;
        }
        ++json->pos;
    }
}

static bool tc_json_skip_array(tc_json_t *json, unsigned depth)
{
    tc_json_skip_ws(json);
    if (json->pos >= json->length || json->data[json->pos] != '[') {
        return false;
    }
    ++json->pos;
    tc_json_skip_ws(json);
    if (json->pos < json->length && json->data[json->pos] == ']') {
        ++json->pos;
        return true;
    }
    for (;;) {
        if (!tc_json_skip_value(json, depth + 1U)) {
            return false;
        }
        tc_json_skip_ws(json);
        if (json->pos >= json->length) {
            return false;
        }
        if (json->data[json->pos] == ']') {
            ++json->pos;
            return true;
        }
        if (json->data[json->pos] != ',') {
            return false;
        }
        ++json->pos;
    }
}

static bool tc_json_skip_value(tc_json_t *json, unsigned depth)
{
    if (depth > TC_JSON_MAX_DEPTH) {
        return false;
    }
    tc_json_skip_ws(json);
    if (json->pos >= json->length) {
        return false;
    }
    switch (json->data[json->pos]) {
    case '"':
        return tc_json_string(json, NULL, 0U) == TC_STR_OK;
    case '{':
        return tc_json_skip_object(json, depth);
    case '[':
        return tc_json_skip_array(json, depth);
    case 't':
        return tc_json_literal(json, "true");
    case 'f':
        return tc_json_literal(json, "false");
    case 'n':
        return tc_json_literal(json, "null");
    default:
        return tc_json_number(json);
    }
}

bool badge_tc_config_has_changes(const badge_tc_config_t *config)
{
    return config != NULL &&
           (config->has_name || config->has_title || config->has_email ||
            config->has_sleep_min || config->has_time);
}

uint8_t badge_tc_parse_config(const uint8_t *json_bytes, size_t length, badge_tc_config_t *out)
{
    tc_json_t json = { .data = json_bytes, .length = length, .pos = 0 };
    badge_tc_config_t parsed;
    char intro[16];
    bool has_intro = false;

    if (json_bytes == NULL || out == NULL) {
        return BADGE_TC_STATUS_PARSE;
    }
    memset(&parsed, 0, sizeof(parsed));
    memset(intro, 0, sizeof(intro));

    tc_json_skip_ws(&json);
    if (json.pos >= json.length || json.data[json.pos] != '{') {
        return BADGE_TC_STATUS_PARSE;
    }
    ++json.pos;
    tc_json_skip_ws(&json);
    if (json.pos < json.length && json.data[json.pos] == '}') {
        ++json.pos;
    } else {
        for (;;) {
            char key[16];
            tc_str_result_t key_result;
            bool string_field = false;
            bool sleep_min_field = false;
            bool time_field = false;
            char *destination = NULL;
            size_t capacity = 0U;
            bool is_intro = false;

            key_result = tc_json_string(&json, key, sizeof(key));
            if (key_result == TC_STR_INVALID) {
                return BADGE_TC_STATUS_PARSE;
            }
            tc_json_skip_ws(&json);
            if (json.pos >= json.length || json.data[json.pos] != ':') {
                return BADGE_TC_STATUS_PARSE;
            }
            ++json.pos;

            if (key_result == TC_STR_OK) {
                if (strcmp(key, "nickname") == 0 || strcmp(key, "name") == 0) {
                    string_field = true;
                    destination = parsed.name;
                    capacity = sizeof(parsed.name);
                } else if (strcmp(key, "title") == 0) {
                    string_field = true;
                    destination = parsed.title;
                    capacity = sizeof(parsed.title);
                } else if (strcmp(key, "email") == 0) {
                    string_field = true;
                    destination = parsed.email;
                    capacity = sizeof(parsed.email);
                } else if (strcmp(key, "intro") == 0) {
                    string_field = true;
                    destination = intro;
                    capacity = sizeof(intro);
                    is_intro = true;
                } else if (strcmp(key, "sleep_min") == 0) {
                    sleep_min_field = true;
                } else if (strcmp(key, "time") == 0) {
                    time_field = true;
                }
            }

            if (string_field) {
                tc_str_result_t value_result;

                tc_json_skip_ws(&json);
                if (json.pos >= json.length || json.data[json.pos] != '"') {
                    return BADGE_TC_STATUS_PARSE;
                }
                value_result = tc_json_string(&json, destination, capacity);
                if (value_result == TC_STR_INVALID) {
                    return BADGE_TC_STATUS_PARSE;
                }
                if (value_result == TC_STR_TOO_LONG) {
                    return BADGE_TC_STATUS_TOO_LONG;
                }
                if (is_intro) {
                    if (strlen(intro) > 15U) {
                        return BADGE_TC_STATUS_TOO_LONG;
                    }
                    has_intro = true;
                } else if (destination == parsed.name) {
                    parsed.has_name = true;
                } else if (destination == parsed.title) {
                    parsed.has_title = true;
                } else {
                    parsed.has_email = true;
                }
            } else if (sleep_min_field || time_field) {
                uint32_t integer_value = 0U;
                tc_uint_result_t value_result = tc_json_uint(&json, &integer_value);

                if (value_result == TC_UINT_INVALID) {
                    return BADGE_TC_STATUS_PARSE;
                }
                if (value_result == TC_UINT_TOO_LONG) {
                    return BADGE_TC_STATUS_TOO_LONG;
                }
                if (sleep_min_field) {
                    parsed.has_sleep_min = true;
                    parsed.sleep_min = integer_value;
                } else {
                    parsed.has_time = true;
                    parsed.time_epoch = integer_value;
                }
            } else if (!tc_json_skip_value(&json, 1U)) {
                return BADGE_TC_STATUS_PARSE;
            }

            tc_json_skip_ws(&json);
            if (json.pos >= json.length) {
                return BADGE_TC_STATUS_PARSE;
            }
            if (json.data[json.pos] == '}') {
                ++json.pos;
                break;
            }
            if (json.data[json.pos] != ',') {
                return BADGE_TC_STATUS_PARSE;
            }
            ++json.pos;
        }
    }
    tc_json_skip_ws(&json);
    if (json.pos != json.length) {
        return BADGE_TC_STATUS_PARSE;
    }
    if (has_intro && !parsed.has_email) {
        memcpy(parsed.email, intro, sizeof(intro));
        parsed.has_email = true;
    }
    *out = parsed;
    return BADGE_TC_STATUS_DONE;
}

/* ------------------------------------------------------------------ */
/* Identity                                                            */
/* ------------------------------------------------------------------ */

static bool tc_is_hex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

size_t badge_tc_build_identity(const char *sn, const char *hardware, bool provisioned,
                               uint8_t *out, size_t capacity)
{
    size_t sn_length;
    size_t hardware_length = 0U;

    if (sn == NULL || out == NULL || capacity < BADGE_TC_IDENTITY_LENGTH) {
        return 0U;
    }
    sn_length = strlen(sn);
    if (sn_length != 12U) {
        return 0U;
    }
    for (size_t i = 0; i < sn_length; ++i) {
        if (!tc_is_hex(sn[i])) {
            return 0U;
        }
    }
    memset(out, 0, BADGE_TC_IDENTITY_LENGTH);
    out[0] = 1U;
    out[1] = provisioned ? 1U : 0U;
    memcpy(out + 2, sn, sn_length);
    if (hardware != NULL) {
        while (hardware_length < 8U && hardware[hardware_length] != '\0') {
            out[58U + hardware_length] = (uint8_t)hardware[hardware_length];
            ++hardware_length;
        }
    }
    return BADGE_TC_IDENTITY_LENGTH;
}

/* ------------------------------------------------------------------ */
/* Frame parser                                                        */
/* ------------------------------------------------------------------ */

void badge_tc_frame_parser_init(badge_tc_frame_parser_t *parser)
{
    if (parser != NULL) {
        memset(parser, 0, sizeof(*parser));
    }
}

bool badge_tc_frame_parser_feed(badge_tc_frame_parser_t *parser, const uint8_t *data,
                                size_t length, badge_tc_frame_fn_t on_frame,
                                badge_tc_error_fn_t on_error, void *context)
{
    size_t i = 0U;

    if (parser == NULL) {
        return false;
    }
    while (i < length) {
        if (!parser->in_payload) {
            parser->header[parser->header_length++] = data[i++];
            if (parser->header_length < sizeof(parser->header)) {
                continue;
            }
            parser->payload_expected =
                (size_t)parser->header[2] | ((size_t)parser->header[3] << 8);
            if (parser->header[0] != BADGE_TC_FRAME_VERSION ||
                parser->payload_expected > BADGE_TC_MAX_PAYLOAD) {
                const uint8_t type = parser->header[1];
                badge_tc_frame_parser_init(parser);
                if (on_error != NULL) {
                    on_error(context, type, BADGE_TC_STATUS_BAD_FRAME);
                }
                return false;
            }
            parser->payload_length = 0U;
            parser->header_length = 0U;
            if (parser->payload_expected == 0U) {
                const uint8_t type = parser->header[1];
                if (on_frame != NULL) {
                    on_frame(context, type, parser->payload, 0U);
                }
            } else {
                parser->in_payload = true;
            }
        } else {
            parser->payload[parser->payload_length++] = data[i++];
            if (parser->payload_length == parser->payload_expected) {
                const uint8_t type = parser->header[1];
                parser->in_payload = false;
                parser->payload_expected = 0U;
                if (on_frame != NULL) {
                    on_frame(context, type, parser->payload, parser->payload_length);
                }
                parser->payload_length = 0U;
            }
        }
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* Image stream                                                        */
/* ------------------------------------------------------------------ */

void badge_tc_image_stream_init(badge_tc_image_stream_t *stream,
                                badge_tc_stream_data_fn_t data_cb, void *data_context)
{
    if (stream != NULL) {
        memset(stream, 0, sizeof(*stream));
        stream->data_cb = data_cb;
        stream->data_context = data_context;
    }
}

void badge_tc_image_stream_reset(badge_tc_image_stream_t *stream)
{
    if (stream != NULL) {
        stream->length = 0U;
        stream->expected = 0U;
        stream->active = false;
    }
}

static uint32_t tc_read_le32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16) |
           ((uint32_t)data[3] << 24);
}

static badge_tc_stream_result_t tc_stream_error(badge_tc_image_stream_t *stream, uint8_t *status,
                                                uint8_t code)
{
    if (status != NULL) {
        *status = code;
    }
    badge_tc_image_stream_reset(stream);
    return BADGE_TC_STREAM_ERROR;
}

badge_tc_stream_result_t badge_tc_image_stream_feed(badge_tc_image_stream_t *stream,
                                                    const uint8_t *payload, size_t length,
                                                    uint8_t *status)
{
    if (stream == NULL || payload == NULL || length == 0U) {
        if (status != NULL) {
            *status = BADGE_TC_STATUS_BAD_FRAME;
        }
        return BADGE_TC_STREAM_ERROR;
    }
    switch (payload[0]) {
    case 0x00: { /* BEGIN */
        uint32_t expected;

        if (length != 5U) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_BAD_FRAME);
        }
        if (stream->active) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_SEQUENCE);
        }
        expected = tc_read_le32(payload + 1U);
        if (expected == 0U) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_IMAGE_INCOMPLETE);
        }
        if ((size_t)expected > BADGE_TC_IMAGE_MAX) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_TOO_LONG);
        }
        stream->expected = (size_t)expected;
        stream->length = 0U;
        stream->active = true;
        if (status != NULL) {
            *status = BADGE_TC_STATUS_ACK;
        }
        return BADGE_TC_STREAM_MORE;
    }
    case 0x01: { /* DATA */
        size_t chunk;

        if (!stream->active) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_SEQUENCE);
        }
        if (length < 2U) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_BAD_FRAME);
        }
        chunk = length - 1U;
        if (chunk > BADGE_TC_STREAM_CHUNK || chunk > stream->expected - stream->length) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_TOO_LONG);
        }
        if (stream->data_cb != NULL &&
            !stream->data_cb(stream->data_context, payload + 1U, chunk)) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_DECODE);
        }
        stream->length += chunk;
        if (status != NULL) {
            *status = BADGE_TC_STATUS_ACK;
        }
        return BADGE_TC_STREAM_MORE;
    }
    case 0x02: /* END */
        if (length != 1U) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_BAD_FRAME);
        }
        if (!stream->active) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_SEQUENCE);
        }
        if (stream->length != stream->expected) {
            return tc_stream_error(stream, status, BADGE_TC_STATUS_IMAGE_INCOMPLETE);
        }
        stream->active = false;
        if (status != NULL) {
            *status = BADGE_TC_STATUS_DONE;
        }
        return BADGE_TC_STREAM_DONE;
    default:
        return tc_stream_error(stream, status, BADGE_TC_STATUS_BAD_FRAME);
    }
}
