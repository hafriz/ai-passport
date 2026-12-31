#include "badge_protocol.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#define JSON_MAX_DEPTH 8U

typedef struct {
    const char *data;
    size_t length;
    size_t pos;
    unsigned depth;
} parser_t;

static void skip_ws(parser_t *parser)
{
    while (parser->pos < parser->length) {
        char c = parser->data[parser->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++parser->pos;
        } else {
            break;
        }
    }
}

static bool peek_char(const parser_t *parser, char *out)
{
    skip_ws((parser_t *)parser);
    if (parser->pos >= parser->length) {
        return false;
    }
    *out = parser->data[parser->pos];
    return true;
}

static bool consume_char(parser_t *parser, char expected)
{
    skip_ws(parser);
    if (parser->pos >= parser->length || parser->data[parser->pos] != expected) {
        return false;
    }
    ++parser->pos;
    return true;
}

static bool parse_hex4(parser_t *parser, uint16_t *out)
{
    uint16_t value = 0;
    unsigned i;

    if (parser->length - parser->pos < 4U) {
        return false;
    }
    for (i = 0; i < 4U; ++i) {
        char c = parser->data[parser->pos++];
        value <<= 4;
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

static void emit_codepoint(char *dst, size_t capacity, size_t *length, uint32_t codepoint)
{
    char output;

    if (codepoint == '\n' || codepoint == '\r' || codepoint == '\t') {
        output = ' ';
    } else if (codepoint >= 0x20U && codepoint <= 0x7eU) {
        output = (char)codepoint;
    } else {
        output = '?';
    }
    if (dst != NULL && capacity > 0U && *length + 1U < capacity) {
        dst[*length] = output;
    }
    if (capacity > 0U && *length < capacity - 1U) {
        ++*length;
    }
}

static bool parse_string(parser_t *parser, char *dst, size_t capacity)
{
    size_t length = 0;

    if (!consume_char(parser, '\"')) {
        return false;
    }
    if (dst != NULL && capacity > 0U) {
        dst[0] = '\0';
    }
    while (parser->pos < parser->length) {
        unsigned char c = (unsigned char)parser->data[parser->pos++];

        if (c == '\"') {
            if (dst != NULL && capacity > 0U) {
                dst[length < capacity ? length : capacity - 1U] = '\0';
            }
            return true;
        }
        if (c < 0x20U) {
            return false;
        }
        if (c == '\\') {
            uint32_t codepoint;
            char escape;

            if (parser->pos >= parser->length) {
                return false;
            }
            escape = parser->data[parser->pos++];
            switch (escape) {
            case '\"':
            case '\\':
            case '/':
                codepoint = (unsigned char)escape;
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
                if (!parse_hex4(parser, &first)) {
                    return false;
                }
                if (first >= 0xd800U && first <= 0xdbffU) {
                    uint16_t second;
                    if (parser->length - parser->pos < 6U ||
                        parser->data[parser->pos] != '\\' ||
                        parser->data[parser->pos + 1U] != 'u') {
                        return false;
                    }
                    parser->pos += 2U;
                    if (!parse_hex4(parser, &second) || second < 0xdc00U ||
                        second > 0xdfffU) {
                        return false;
                    }
                    codepoint = 0x10000U + (((uint32_t)first - 0xd800U) << 10) +
                                ((uint32_t)second - 0xdc00U);
                } else if (first >= 0xdc00U && first <= 0xdfffU) {
                    return false;
                } else {
                    codepoint = first;
                }
                break;
            }
            default:
                return false;
            }
            emit_codepoint(dst, capacity, &length, codepoint);
            continue;
        }
        if (c < 0x80U) {
            emit_codepoint(dst, capacity, &length, c);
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
                return false;
            }
            if (parser->length - parser->pos < extra) {
                return false;
            }
            for (i = 0; i < extra; ++i) {
                unsigned char cont = (unsigned char)parser->data[parser->pos + i];
                if (cont < 0x80U || cont > 0xbfU) {
                    return false;
                }
            }
            parser->pos += extra;
            emit_codepoint(dst, capacity, &length, 0xfffdU);
        }
    }
    return false;
}

static bool raw_emit(char *dst, size_t capacity, size_t *length, const char *bytes, size_t count)
{
    if (dst == NULL || capacity == 0U) {
        return false;
    }
    if (*length + count >= capacity) {
        return false;
    }
    memcpy(dst + *length, bytes, count);
    *length += count;
    dst[*length] = '\0';
    return true;
}

static size_t json_utf8_bytes(uint32_t codepoint, char *out)
{
    if (codepoint <= 0x7fU) {
        out[0] = (char)codepoint;
        return 1U;
    }
    if (codepoint <= 0x7ffU) {
        out[0] = (char)(0xc0U | (codepoint >> 6));
        out[1] = (char)(0x80U | (codepoint & 0x3fU));
        return 2U;
    }
    if (codepoint <= 0xffffU) {
        out[0] = (char)(0xe0U | (codepoint >> 12));
        out[1] = (char)(0x80U | ((codepoint >> 6) & 0x3fU));
        out[2] = (char)(0x80U | (codepoint & 0x3fU));
        return 3U;
    }
    out[0] = (char)(0xf0U | (codepoint >> 18));
    out[1] = (char)(0x80U | ((codepoint >> 12) & 0x3fU));
    out[2] = (char)(0x80U | ((codepoint >> 6) & 0x3fU));
    out[3] = (char)(0x80U | (codepoint & 0x3fU));
    return 4U;
}

/* Preserves the decoded UTF-8 string (credentials must not be sanitized). */
static bool parse_raw_string(parser_t *parser, char *dst, size_t capacity)
{
    size_t length = 0U;
    char utf8[4];

    if (!consume_char(parser, '\"')) {
        return false;
    }
    if (dst == NULL || capacity == 0U) {
        return false;
    }
    dst[0] = '\0';
    while (parser->pos < parser->length) {
        unsigned char c = (unsigned char)parser->data[parser->pos++];

        if (c == '\"') {
            return true;
        }
        if (c < 0x20U) {
            return false;
        }
        if (c == '\\') {
            uint32_t codepoint;
            char escape;

            if (parser->pos >= parser->length) {
                return false;
            }
            escape = parser->data[parser->pos++];
            switch (escape) {
            case '\"':
            case '\\':
            case '/':
                codepoint = (unsigned char)escape;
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

                if (!parse_hex4(parser, &first)) {
                    return false;
                }
                if (first >= 0xd800U && first <= 0xdbffU) {
                    uint16_t second;

                    if (parser->length - parser->pos < 6U ||
                        parser->data[parser->pos] != '\\' ||
                        parser->data[parser->pos + 1U] != 'u') {
                        return false;
                    }
                    parser->pos += 2U;
                    if (!parse_hex4(parser, &second) || second < 0xdc00U ||
                        second > 0xdfffU) {
                        return false;
                    }
                    codepoint = 0x10000U + (((uint32_t)first - 0xd800U) << 10) +
                                ((uint32_t)second - 0xdc00U);
                } else if (first >= 0xdc00U && first <= 0xdfffU) {
                    return false;
                } else {
                    codepoint = first;
                }
                break;
            }
            default:
                return false;
            }
            if (codepoint == 0U) {
                return false;
            }
            {
                size_t count = json_utf8_bytes(codepoint, utf8);
                if (!raw_emit(dst, capacity, &length, utf8, count)) {
                    return false;
                }
            }
            continue;
        }
        if (c < 0x80U) {
            char byte = (char)c;
            if (!raw_emit(dst, capacity, &length, &byte, 1U)) {
                return false;
            }
            continue;
        }
        {
            size_t extra;
            size_t i;
            size_t start;

            if (c >= 0xc2U && c <= 0xdfU) {
                extra = 1U;
            } else if (c >= 0xe0U && c <= 0xefU) {
                extra = 2U;
            } else if (c >= 0xf0U && c <= 0xf4U) {
                extra = 3U;
            } else {
                return false;
            }
            if (parser->length - parser->pos < extra) {
                return false;
            }
            for (i = 0; i < extra; ++i) {
                unsigned char cont = (unsigned char)parser->data[parser->pos + i];
                if (cont < 0x80U || cont > 0xbfU) {
                    return false;
                }
            }
            start = parser->pos - 1U;
            parser->pos += extra;
            if (!raw_emit(dst, capacity, &length, parser->data + start, extra + 1U)) {
                return false;
            }
        }
    }
    return false;
}

static bool parse_bool_field(parser_t *parser, bool *out)
{
    skip_ws(parser);
    if (parser->length - parser->pos >= 4U &&
        memcmp(parser->data + parser->pos, "true", 4U) == 0) {
        parser->pos += 4U;
        *out = true;
        return true;
    }
    if (parser->length - parser->pos >= 5U &&
        memcmp(parser->data + parser->pos, "false", 5U) == 0) {
        parser->pos += 5U;
        *out = false;
        return true;
    }
    return false;
}

static bool parse_number(parser_t *parser, uint32_t *out)
{
    uint64_t value = 0;
    bool negative = false;
    bool has_digit = false;
    size_t start = parser->pos;

    skip_ws(parser);
    if (parser->pos < parser->length && parser->data[parser->pos] == '-') {
        negative = true;
        ++parser->pos;
    }
    if (parser->pos >= parser->length) {
        return false;
    }
    if (parser->data[parser->pos] == '0') {
        ++parser->pos;
        has_digit = true;
        if (parser->pos < parser->length && parser->data[parser->pos] >= '0' &&
            parser->data[parser->pos] <= '9') {
            return false;
        }
    } else if (parser->data[parser->pos] >= '1' && parser->data[parser->pos] <= '9') {
        while (parser->pos < parser->length && parser->data[parser->pos] >= '0' &&
               parser->data[parser->pos] <= '9') {
            unsigned digit = (unsigned)(parser->data[parser->pos] - '0');
            if (value <= (UINT32_MAX - digit) / 10U) {
                value = value * 10U + digit;
            } else {
                value = UINT32_MAX;
            }
            has_digit = true;
            ++parser->pos;
        }
    }
    if (!has_digit) {
        parser->pos = start;
        return false;
    }
    if (parser->pos < parser->length && parser->data[parser->pos] == '.') {
        bool frac_digit = false;
        ++parser->pos;
        while (parser->pos < parser->length && parser->data[parser->pos] >= '0' &&
               parser->data[parser->pos] <= '9') {
            frac_digit = true;
            ++parser->pos;
        }
        if (!frac_digit) {
            return false;
        }
    }
    if (parser->pos < parser->length &&
        (parser->data[parser->pos] == 'e' || parser->data[parser->pos] == 'E')) {
        bool exp_digit = false;
        ++parser->pos;
        if (parser->pos < parser->length &&
            (parser->data[parser->pos] == '+' || parser->data[parser->pos] == '-')) {
            ++parser->pos;
        }
        while (parser->pos < parser->length && parser->data[parser->pos] >= '0' &&
               parser->data[parser->pos] <= '9') {
            exp_digit = true;
            ++parser->pos;
        }
        if (!exp_digit) {
            return false;
        }
    }
    if (out != NULL) {
        *out = negative ? 0U : (uint32_t)value;
    }
    return true;
}

static bool parse_uint_field(parser_t *parser, uint32_t *out)
{
    char c = 0;

    if (!peek_char(parser, &c) || (c != '-' && (c < '0' || c > '9'))) {
        return false;
    }
    return parse_number(parser, out);
}

static bool skip_value(parser_t *parser, unsigned depth);

static bool skip_object(parser_t *parser, unsigned depth)
{
    char c;

    if (depth > JSON_MAX_DEPTH || !consume_char(parser, '{')) {
        return false;
    }
    if (!peek_char(parser, &c)) {
        return false;
    }
    if (c == '}') {
        ++parser->pos;
        return true;
    }
    for (;;) {
        if (!parse_string(parser, NULL, 0) || !consume_char(parser, ':') ||
            !skip_value(parser, depth + 1U)) {
            return false;
        }
        if (!peek_char(parser, &c)) {
            return false;
        }
        if (c == ',') {
            ++parser->pos;
            continue;
        }
        if (c == '}') {
            ++parser->pos;
            return true;
        }
        return false;
    }
}

static bool skip_array(parser_t *parser, unsigned depth)
{
    char c;

    if (depth > JSON_MAX_DEPTH || !consume_char(parser, '[')) {
        return false;
    }
    if (!peek_char(parser, &c)) {
        return false;
    }
    if (c == ']') {
        ++parser->pos;
        return true;
    }
    for (;;) {
        if (!skip_value(parser, depth + 1U)) {
            return false;
        }
        if (!peek_char(parser, &c)) {
            return false;
        }
        if (c == ',') {
            ++parser->pos;
            continue;
        }
        if (c == ']') {
            ++parser->pos;
            return true;
        }
        return false;
    }
}

static bool skip_value(parser_t *parser, unsigned depth)
{
    char c = 0;

    if (!peek_char(parser, &c)) {
        return false;
    }
    if (depth > JSON_MAX_DEPTH) {
        return false;
    }
    if (c == '\"') {
        return parse_string(parser, NULL, 0);
    }
    if (c == '{') {
        return skip_object(parser, depth);
    }
    if (c == '[') {
        return skip_array(parser, depth);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return parse_number(parser, NULL);
    }
    if (parser->length - parser->pos >= 4U &&
        memcmp(parser->data + parser->pos, "true", 4U) == 0) {
        parser->pos += 4U;
        return true;
    }
    if (parser->length - parser->pos >= 5U &&
        memcmp(parser->data + parser->pos, "false", 5U) == 0) {
        parser->pos += 5U;
        return true;
    }
    if (parser->length - parser->pos >= 4U &&
        memcmp(parser->data + parser->pos, "null", 4U) == 0) {
        parser->pos += 4U;
        return true;
    }
    return false;
}

static bool parse_session(parser_t *parser, badge_session_t *session, unsigned depth)
{
    char key[24];
    char c;

    if (depth > JSON_MAX_DEPTH || !consume_char(parser, '{')) {
        return false;
    }
    memset(session, 0, sizeof(*session));
    if (!peek_char(parser, &c)) {
        return false;
    }
    if (c == '}') {
        ++parser->pos;
        return true;
    }
    for (;;) {
        uint32_t value = 0;

        if (!parse_string(parser, key, sizeof(key)) || !consume_char(parser, ':') ||
            !peek_char(parser, &c)) {
            return false;
        }
        if (strcmp(key, "id") == 0) {
            if (!parse_string(parser, session->id, sizeof(session->id))) {
                return false;
            }
        } else if (strcmp(key, "title") == 0) {
            if (!parse_string(parser, session->title, sizeof(session->title))) {
                return false;
            }
        } else if (strcmp(key, "agent") == 0) {
            if (!parse_string(parser, session->agent, sizeof(session->agent))) {
                return false;
            }
        } else if (strcmp(key, "model") == 0) {
            if (!parse_string(parser, session->model, sizeof(session->model))) {
                return false;
            }
        } else if (strcmp(key, "tool") == 0) {
            if (!parse_string(parser, session->tool, sizeof(session->tool))) {
                return false;
            }
        } else if (strcmp(key, "tokens") == 0) {
            if (!parse_uint_field(parser, &value)) {
                return false;
            }
            session->tokens = value;
        } else if (strcmp(key, "updated") == 0) {
            if (!parse_uint_field(parser, &value)) {
                return false;
            }
            session->updated_unix = value;
        } else if (strcmp(key, "age") == 0) {
            if (!parse_uint_field(parser, &value)) {
                return false;
            }
            session->age_s = value;
        } else if (strcmp(key, "state") == 0) {
            if (!parse_uint_field(parser, &value)) {
                return false;
            }
            session->state = badge_session_state_from_u8((uint8_t)(value > UINT8_MAX
                                                                  ? UINT8_MAX
                                                                  : value));
        } else if (!skip_value(parser, depth + 1U)) {
            return false;
        }
        if (!peek_char(parser, &c)) {
            return false;
        }
        if (c == ',') {
            ++parser->pos;
            continue;
        }
        if (c == '}') {
            ++parser->pos;
            return true;
        }
        return false;
    }
}

static bool parse_prompt(parser_t *parser, badge_prompt_t *prompt, unsigned depth)
{
    char key[24];
    char c;

    if (depth > JSON_MAX_DEPTH || !consume_char(parser, '{')) {
        return false;
    }
    memset(prompt, 0, sizeof(*prompt));
    if (!peek_char(parser, &c)) {
        return false;
    }
    if (c == '}') {
        ++parser->pos;
        return true;
    }
    for (;;) {
        uint32_t value = 0;

        if (!parse_string(parser, key, sizeof(key)) || !consume_char(parser, ':') ||
            !peek_char(parser, &c)) {
            return false;
        }
        if (strcmp(key, "id") == 0) {
            if (!parse_string(parser, prompt->id, sizeof(prompt->id))) {
                return false;
            }
        } else if (strcmp(key, "session_id") == 0) {
            if (!parse_string(parser, prompt->session_id, sizeof(prompt->session_id))) {
                return false;
            }
        } else if (strcmp(key, "title") == 0) {
            if (!parse_string(parser, prompt->title, sizeof(prompt->title))) {
                return false;
            }
        } else if (strcmp(key, "kind") == 0) {
            if (!parse_uint_field(parser, &value)) {
                return false;
            }
            prompt->kind = badge_prompt_kind_from_u8((uint8_t)(value > UINT8_MAX
                                                               ? UINT8_MAX
                                                               : value));
        } else if (!skip_value(parser, depth + 1U)) {
            return false;
        }
        if (!peek_char(parser, &c)) {
            return false;
        }
        if (c == ',') {
            ++parser->pos;
            continue;
        }
        if (c == '}') {
            ++parser->pos;
            return true;
        }
        return false;
    }
}

static bool parse_sessions(parser_t *parser, badge_snapshot_t *out, unsigned depth)
{
    char c;

    if (depth > JSON_MAX_DEPTH || !consume_char(parser, '[')) {
        return false;
    }
    if (!peek_char(parser, &c)) {
        return false;
    }
    if (c == ']') {
        ++parser->pos;
        return true;
    }
    for (;;) {
        badge_session_t session;
        if (!parse_session(parser, &session, depth + 1U)) {
            return false;
        }
        if (out->session_count < BADGE_SESSION_MAX) {
            out->sessions[out->session_count++] = session;
        }
        if (!peek_char(parser, &c)) {
            return false;
        }
        if (c == ',') {
            ++parser->pos;
            continue;
        }
        if (c == ']') {
            ++parser->pos;
            return true;
        }
        return false;
    }
}

static bool parse_prompts(parser_t *parser, badge_snapshot_t *out, unsigned depth)
{
    char c;

    if (depth > JSON_MAX_DEPTH || !consume_char(parser, '[')) {
        return false;
    }
    if (!peek_char(parser, &c)) {
        return false;
    }
    if (c == ']') {
        ++parser->pos;
        return true;
    }
    for (;;) {
        badge_prompt_t prompt;
        if (!parse_prompt(parser, &prompt, depth + 1U)) {
            return false;
        }
        if (out->prompt_count < BADGE_PROMPT_MAX) {
            out->prompts[out->prompt_count++] = prompt;
        }
        if (!peek_char(parser, &c)) {
            return false;
        }
        if (c == ',') {
            ++parser->pos;
            continue;
        }
        if (c == ']') {
            ++parser->pos;
            return true;
        }
        return false;
    }
}

void badge_snapshot_clear(badge_snapshot_t *snapshot)
{
    if (snapshot != NULL) {
        memset(snapshot, 0, sizeof(*snapshot));
    }
}

bool badge_protocol_parse_snapshot(const char *line, size_t length, badge_snapshot_t *out)
{
    parser_t parser;
    char key[32];
    char c;
    bool has_type = false;
    bool has_version = false;
    uint32_t version = 0;

    if (out == NULL) {
        return false;
    }
    badge_snapshot_clear(out);
    if (line == NULL || length == 0U) {
        return false;
    }
    parser.data = line;
    parser.length = length;
    parser.pos = 0U;
    parser.depth = 0U;

    if (!consume_char(&parser, '{')) {
        return false;
    }
    if (!peek_char(&parser, &c)) {
        return false;
    }
    if (c == '}') {
        return false;
    }
    for (;;) {
        uint32_t value = 0;

        if (!parse_string(&parser, key, sizeof(key)) || !consume_char(&parser, ':') ||
            !peek_char(&parser, &c)) {
            goto fail;
        }
        if (strcmp(key, "type") == 0) {
            char type[16];
            if (!parse_string(&parser, type, sizeof(type)) ||
                strcmp(type, "snapshot") != 0) {
                goto fail;
            }
            has_type = true;
        } else if (strcmp(key, "v") == 0) {
            if (!parse_uint_field(&parser, &version)) {
                goto fail;
            }
            has_version = true;
        } else if (strcmp(key, "seq") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->seq = value;
        } else if (strcmp(key, "host") == 0) {
            if (!parse_string(&parser, out->host, sizeof(out->host))) {
                goto fail;
            }
        } else if (strcmp(key, "oc") == 0) {
            if (!parse_string(&parser, out->oc_version, sizeof(out->oc_version))) {
                goto fail;
            }
        } else if (strcmp(key, "time") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->host_time = value;
        } else if (strcmp(key, "overall") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->overall = badge_overall_from_u8((uint8_t)(value > UINT8_MAX ? UINT8_MAX
                                                                             : value));
        } else if (strcmp(key, "busy") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->busy_count = value;
        } else if (strcmp(key, "idle") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->idle_count = value;
        } else if (strcmp(key, "total") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->total_sessions = value;
        } else if (strcmp(key, "tokens") == 0) {
            if (!parse_uint_field(&parser, &value)) {
                goto fail;
            }
            out->total_tokens = value;
        } else if (strcmp(key, "sessions") == 0) {
            if (!parse_sessions(&parser, out, 1U)) {
                goto fail;
            }
        } else if (strcmp(key, "prompts") == 0) {
            if (!parse_prompts(&parser, out, 1U)) {
                goto fail;
            }
        } else if (!skip_value(&parser, 1U)) {
            goto fail;
        }
        if (!peek_char(&parser, &c)) {
            goto fail;
        }
        if (c == ',') {
            ++parser.pos;
            continue;
        }
        if (c == '}') {
            ++parser.pos;
            break;
        }
        goto fail;
    }
    skip_ws(&parser);
    if (parser.pos != parser.length) {
        goto fail;
    }
    if (!has_type || !has_version || version != BADGE_PROTO_VERSION) {
        goto fail;
    }
    return true;

fail:
    badge_snapshot_clear(out);
    return false;
}

bool badge_protocol_parse_config(const char *line, size_t length, badge_netcfg_t *out)
{
    parser_t parser;
    char key[32];
    char type[16];
    char c;
    bool has_type = false;
    bool has_version = false;
    uint32_t version = 0U;

    if (line == NULL || length == 0U || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    parser.data = line;
    parser.length = length;
    parser.pos = 0U;
    parser.depth = 0U;

    if (!consume_char(&parser, '{')) {
        return false;
    }
    if (!peek_char(&parser, &c)) {
        return false;
    }
    if (c == '}') {
        return false;
    }
    for (;;) {
        if (!parse_string(&parser, key, sizeof(key)) || !consume_char(&parser, ':') ||
            !peek_char(&parser, &c)) {
            goto fail;
        }
        if (strcmp(key, "type") == 0) {
            if (!parse_string(&parser, type, sizeof(type)) ||
                strcmp(type, "config") != 0) {
                goto fail;
            }
            has_type = true;
        } else if (strcmp(key, "v") == 0) {
            if (!parse_uint_field(&parser, &version)) {
                goto fail;
            }
            has_version = true;
        } else if (strcmp(key, "wifi_ssid") == 0) {
            if (!parse_raw_string(&parser, out->wifi_ssid, sizeof(out->wifi_ssid))) {
                goto fail;
            }
            out->has_wifi_ssid = true;
        } else if (strcmp(key, "wifi_password") == 0) {
            if (!parse_raw_string(&parser, out->wifi_password, sizeof(out->wifi_password))) {
                goto fail;
            }
            out->has_wifi_password = true;
        } else if (strcmp(key, "opencode_url") == 0) {
            if (!parse_raw_string(&parser, out->opencode_url, sizeof(out->opencode_url))) {
                goto fail;
            }
            out->has_opencode_url = true;
        } else if (strcmp(key, "opencode_password") == 0) {
            if (!parse_raw_string(&parser, out->opencode_password,
                                  sizeof(out->opencode_password))) {
                goto fail;
            }
            out->has_opencode_password = true;
        } else if (strcmp(key, "interval") == 0) {
            uint32_t interval = 0U;

            if (!parse_uint_field(&parser, &interval) ||
                interval < BADGE_NET_INTERVAL_MIN || interval > BADGE_NET_INTERVAL_MAX) {
                goto fail;
            }
            out->interval_s = (uint16_t)interval;
            out->has_interval = true;
        } else if (strcmp(key, "clear_wifi") == 0) {
            if (!parse_bool_field(&parser, &out->clear_wifi)) {
                goto fail;
            }
        } else if (strcmp(key, "clear_opencode") == 0) {
            if (!parse_bool_field(&parser, &out->clear_opencode)) {
                goto fail;
            }
        } else if (!skip_value(&parser, 1U)) {
            goto fail;
        }
        if (!peek_char(&parser, &c)) {
            goto fail;
        }
        if (c == ',') {
            ++parser.pos;
            continue;
        }
        if (c == '}') {
            ++parser.pos;
            break;
        }
        goto fail;
    }
    skip_ws(&parser);
    if (parser.pos != parser.length) {
        goto fail;
    }
    return has_type && has_version && version == BADGE_PROTO_VERSION;

fail:
    memset(out, 0, sizeof(*out));
    return false;
}

static size_t append_text(char *buffer, size_t capacity, size_t pos, const char *text)
{
    size_t length = strlen(text);

    if (pos + length >= capacity) {
        return 0U;
    }
    memcpy(buffer + pos, text, length + 1U);
    return pos + length;
}

static size_t append_escaped(char *buffer, size_t capacity, size_t pos, const char *text)
{
    size_t i;

    for (i = 0; text[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)text[i];
        char piece[7];
        const char *add = piece;
        size_t length;

        if (c == '\"' || c == '\\') {
            piece[0] = '\\';
            piece[1] = (char)c;
            piece[2] = '\0';
        } else if (c < 0x20U || c > 0x7eU) {
            (void)snprintf(piece, sizeof(piece), "\\u%04x", c);
        } else {
            piece[0] = (char)c;
            piece[1] = '\0';
        }
        length = strlen(add);
        if (pos + length >= capacity) {
            return 0U;
        }
        memcpy(buffer + pos, add, length);
        buffer[pos + length] = '\0';
        pos += length;
    }
    return pos;
}

size_t badge_protocol_format_hello(char *buffer, size_t capacity, const char *device_name,
                                   const char *fw_version)
{
    size_t pos;

    if (buffer == NULL || capacity == 0U || device_name == NULL || fw_version == NULL) {
        return 0U;
    }
    pos = append_text(buffer, capacity, 0U, "{\"type\":\"hello\",\"v\":1,\"device\":\"");
    if (pos == 0U) {
        return 0U;
    }
    pos = append_escaped(buffer, capacity, pos, device_name);
    if (pos == 0U) {
        return 0U;
    }
    pos = append_text(buffer, capacity, pos, "\",\"fw\":\"");
    if (pos == 0U) {
        return 0U;
    }
    pos = append_escaped(buffer, capacity, pos, fw_version);
    if (pos == 0U) {
        return 0U;
    }
    pos = append_text(buffer, capacity, pos, "\"}\n");
    return pos == 0U ? 0U : pos;
}

size_t badge_protocol_format_ack(char *buffer, size_t capacity, uint32_t seq)
{
    int written;

    if (buffer == NULL || capacity == 0U) {
        return 0U;
    }
    written = snprintf(buffer, capacity, "{\"type\":\"ack\",\"v\":1,\"seq\":%lu}\n",
                       (unsigned long)seq);
    if (written < 0 || (size_t)written >= capacity) {
        if (capacity > 0U) {
            buffer[0] = '\0';
        }
        return 0U;
    }
    return (size_t)written;
}

size_t badge_protocol_format_refresh(char *buffer, size_t capacity)
{
    static const char line[] = "{\"type\":\"refresh\",\"v\":1}\n";

    if (buffer == NULL || capacity < sizeof(line)) {
        return 0U;
    }
    memcpy(buffer, line, sizeof(line));
    return sizeof(line) - 1U;
}

size_t badge_protocol_format_config_ack(char *buffer, size_t capacity, bool ok,
                                        const char *error)
{
    size_t pos;

    if (buffer == NULL || capacity == 0U) {
        return 0U;
    }
    pos = append_text(buffer, capacity, 0U, "{\"type\":\"config_ack\",\"v\":1,\"ok\":");
    if (pos == 0U) {
        return 0U;
    }
    pos = append_text(buffer, capacity, pos, ok ? "true" : "false");
    if (pos == 0U) {
        return 0U;
    }
    if (!ok && error != NULL && error[0] != '\0') {
        pos = append_text(buffer, capacity, pos, ",\"error\":\"");
        if (pos == 0U) {
            return 0U;
        }
        pos = append_escaped(buffer, capacity, pos, error);
        if (pos == 0U) {
            return 0U;
        }
        pos = append_text(buffer, capacity, pos, "\"");
        if (pos == 0U) {
            return 0U;
        }
    }
    pos = append_text(buffer, capacity, pos, "}\n");
    return pos == 0U ? 0U : pos;
}

bool badge_protocol_parse_ai(const char *line, size_t length, badge_ai_msg_t *out)
{
    parser_t parser;
    char key[24];
    char type[16];
    char phase[16];
    char c;
    bool has_type = false;
    bool has_version = false;
    bool has_phase = false;
    uint32_t version = 0U;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (line == NULL || length == 0U) {
        return false;
    }
    type[0] = '\0';
    phase[0] = '\0';
    parser.data = line;
    parser.length = length;
    parser.pos = 0U;
    parser.depth = 0U;

    if (!consume_char(&parser, '{')) {
        return false;
    }
    if (!peek_char(&parser, &c)) {
        return false;
    }
    if (c == '}') {
        return false;
    }
    for (;;) {
        if (!parse_string(&parser, key, sizeof(key)) || !consume_char(&parser, ':') ||
            !peek_char(&parser, &c)) {
            goto fail;
        }
        if (strcmp(key, "type") == 0) {
            if (!parse_string(&parser, type, sizeof(type)) || strcmp(type, "ai") != 0) {
                goto fail;
            }
            has_type = true;
        } else if (strcmp(key, "v") == 0) {
            if (!parse_uint_field(&parser, &version)) {
                goto fail;
            }
            has_version = true;
        } else if (strcmp(key, "phase") == 0) {
            if (!parse_string(&parser, phase, sizeof(phase))) {
                goto fail;
            }
            has_phase = true;
        } else if (strcmp(key, "text") == 0) {
            if (!parse_string(&parser, out->text, sizeof(out->text))) {
                goto fail;
            }
        } else if (!skip_value(&parser, 1U)) {
            goto fail;
        }
        if (!peek_char(&parser, &c)) {
            goto fail;
        }
        if (c == ',') {
            ++parser.pos;
            continue;
        }
        if (c == '}') {
            ++parser.pos;
            break;
        }
        goto fail;
    }
    skip_ws(&parser);
    if (parser.pos != parser.length) {
        goto fail;
    }
    if (!has_type || !has_version || version != BADGE_PROTO_VERSION || !has_phase) {
        goto fail;
    }
    if (strcmp(phase, "ask") == 0) {
        out->kind = BADGE_AI_KIND_ASK;
    } else if (strcmp(phase, "answer") == 0) {
        out->kind = BADGE_AI_KIND_ANSWER;
    } else if (strcmp(phase, "error") == 0) {
        out->kind = BADGE_AI_KIND_ERROR;
    } else {
        goto fail;
    }
    return true;

fail:
    memset(out, 0, sizeof(*out));
    return false;
}
