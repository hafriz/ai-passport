#include "badge_json.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 16U

typedef struct {
    const char *text;
    size_t length;
    size_t pos;
} json_parser_t;

static void json_skip_ws(json_parser_t *parser)
{
    while (parser->pos < parser->length) {
        char c = parser->text[parser->pos];

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++parser->pos;
        } else {
            break;
        }
    }
}

static bool json_consume(json_parser_t *parser, char expected)
{
    json_skip_ws(parser);
    if (parser->pos >= parser->length || parser->text[parser->pos] != expected) {
        return false;
    }
    ++parser->pos;
    return true;
}

static bool json_hex4(json_parser_t *parser, uint16_t *out)
{
    uint16_t value = 0;
    unsigned i;

    if (parser->length - parser->pos < 4U) {
        return false;
    }
    for (i = 0; i < 4U; ++i) {
        char c = parser->text[parser->pos++];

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

static size_t json_utf8_encode(uint32_t codepoint, char *out)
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

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} string_builder_t;

static bool sb_reserve(string_builder_t *sb, size_t extra)
{
    size_t needed = sb->length + extra + 1U;
    size_t capacity;
    char *next;

    if (needed <= sb->capacity) {
        return true;
    }
    capacity = sb->capacity == 0U ? 32U : sb->capacity;
    while (capacity < needed) {
        if (capacity > (size_t)-1 / 2U) {
            return false;
        }
        capacity *= 2U;
    }
    next = realloc(sb->data, capacity);
    if (next == NULL) {
        return false;
    }
    sb->data = next;
    sb->capacity = capacity;
    return true;
}

static bool sb_append(string_builder_t *sb, const char *data, size_t length)
{
    if (!sb_reserve(sb, length)) {
        return false;
    }
    memcpy(sb->data + sb->length, data, length);
    sb->length += length;
    sb->data[sb->length] = '\0';
    return true;
}

static char *json_parse_string_raw(json_parser_t *parser)
{
    string_builder_t sb = {0};
    char utf8[4];

    json_skip_ws(parser);
    if (parser->pos >= parser->length || parser->text[parser->pos] != '"') {
        return NULL;
    }
    ++parser->pos;
    while (parser->pos < parser->length) {
        unsigned char c = (unsigned char)parser->text[parser->pos++];

        if (c == '"') {
            if (sb.data == NULL) {
                sb.data = malloc(1U);
                if (sb.data == NULL) {
                    return NULL;
                }
                sb.data[0] = '\0';
            }
            return sb.data;
        }
        if (c < 0x20U) {
            free(sb.data);
            return NULL;
        }
        if (c == '\\') {
            uint32_t codepoint;
            char escape;

            if (parser->pos >= parser->length) {
                free(sb.data);
                return NULL;
            }
            escape = parser->text[parser->pos++];
            switch (escape) {
            case '"':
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

                if (!json_hex4(parser, &first)) {
                    free(sb.data);
                    return NULL;
                }
                if (first >= 0xd800U && first <= 0xdbffU) {
                    uint16_t second;

                    if (parser->length - parser->pos < 6U ||
                        parser->text[parser->pos] != '\\' ||
                        parser->text[parser->pos + 1U] != 'u') {
                        free(sb.data);
                        return NULL;
                    }
                    parser->pos += 2U;
                    if (!json_hex4(parser, &second) || second < 0xdc00U ||
                        second > 0xdfffU) {
                        free(sb.data);
                        return NULL;
                    }
                    codepoint = 0x10000U + (((uint32_t)first - 0xd800U) << 10) +
                                ((uint32_t)second - 0xdc00U);
                } else if (first >= 0xdc00U && first <= 0xdfffU) {
                    free(sb.data);
                    return NULL;
                } else {
                    codepoint = first;
                }
                break;
            }
            default:
                free(sb.data);
                return NULL;
            }
            if (codepoint == 0U) {
                free(sb.data);
                return NULL;
            }
            {
                size_t n = json_utf8_encode(codepoint, utf8);
                if (!sb_append(&sb, utf8, n)) {
                    free(sb.data);
                    return NULL;
                }
            }
            continue;
        }
        if (c < 0x80U) {
            if (!sb_append(&sb, (const char *)&c, 1U)) {
                free(sb.data);
                return NULL;
            }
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
                free(sb.data);
                return NULL;
            }
            if (parser->length - parser->pos < extra) {
                free(sb.data);
                return NULL;
            }
            for (i = 0; i < extra; ++i) {
                unsigned char cont = (unsigned char)parser->text[parser->pos + i];
                if (cont < 0x80U || cont > 0xbfU) {
                    free(sb.data);
                    return NULL;
                }
            }
            {
                size_t start = parser->pos - 1U;
                parser->pos += extra;
                if (!sb_append(&sb, parser->text + start, extra + 1U)) {
                    free(sb.data);
                    return NULL;
                }
            }
        }
    }
    free(sb.data);
    return NULL;
}

static badge_json_t *json_new_node(badge_json_type_t type)
{
    badge_json_t *node = calloc(1U, sizeof(*node));

    if (node != NULL) {
        node->type = type;
    }
    return node;
}

static badge_json_t *json_parse_value(json_parser_t *parser, unsigned depth);

static badge_json_t *json_parse_array(json_parser_t *parser, unsigned depth)
{
    badge_json_t *array = json_new_node(BADGE_JSON_ARRAY);
    badge_json_t **tail = array != NULL ? &array->value.items : NULL;

    if (array == NULL || !json_consume(parser, '[')) {
        badge_json_free(array);
        return NULL;
    }
    json_skip_ws(parser);
    if (parser->pos < parser->length && parser->text[parser->pos] == ']') {
        ++parser->pos;
        return array;
    }
    for (;;) {
        badge_json_t *item = json_parse_value(parser, depth + 1U);
        if (item == NULL) {
            badge_json_free(array);
            return NULL;
        }
        *tail = item;
        tail = &item->next;
        json_skip_ws(parser);
        if (parser->pos >= parser->length) {
            badge_json_free(array);
            return NULL;
        }
        if (parser->text[parser->pos] == ',') {
            ++parser->pos;
        } else if (parser->text[parser->pos] == ']') {
            ++parser->pos;
            return array;
        } else {
            badge_json_free(array);
            return NULL;
        }
    }
}

static badge_json_t *json_parse_object(json_parser_t *parser, unsigned depth)
{
    badge_json_t *object = json_new_node(BADGE_JSON_OBJECT);
    badge_json_t **tail = object != NULL ? &object->value.items : NULL;

    if (object == NULL || !json_consume(parser, '{')) {
        badge_json_free(object);
        return NULL;
    }
    json_skip_ws(parser);
    if (parser->pos < parser->length && parser->text[parser->pos] == '}') {
        ++parser->pos;
        return object;
    }
    for (;;) {
        badge_json_t *member;
        char *key = json_parse_string_raw(parser);

        if (key == NULL || !json_consume(parser, ':')) {
            free(key);
            badge_json_free(object);
            return NULL;
        }
        member = json_parse_value(parser, depth + 1U);
        if (member == NULL) {
            free(key);
            badge_json_free(object);
            return NULL;
        }
        member->key = key;
        *tail = member;
        tail = &member->next;
        json_skip_ws(parser);
        if (parser->pos >= parser->length) {
            badge_json_free(object);
            return NULL;
        }
        if (parser->text[parser->pos] == ',') {
            ++parser->pos;
        } else if (parser->text[parser->pos] == '}') {
            ++parser->pos;
            return object;
        } else {
            badge_json_free(object);
            return NULL;
        }
    }
}

static badge_json_t *json_parse_number(json_parser_t *parser)
{
    size_t start = parser->pos;
    char buffer[64];
    char *end;
    size_t length;
    double value;
    badge_json_t *node;

    if (parser->pos < parser->length && parser->text[parser->pos] == '-') {
        ++parser->pos;
    }
    if (parser->pos >= parser->length) {
        return NULL;
    }
    if (parser->text[parser->pos] == '0') {
        ++parser->pos;
    } else if (parser->text[parser->pos] >= '1' && parser->text[parser->pos] <= '9') {
        while (parser->pos < parser->length &&
               parser->text[parser->pos] >= '0' && parser->text[parser->pos] <= '9') {
            ++parser->pos;
        }
    } else {
        return NULL;
    }
    if (parser->pos < parser->length && parser->text[parser->pos] == '.') {
        ++parser->pos;
        if (parser->pos >= parser->length || parser->text[parser->pos] < '0' ||
            parser->text[parser->pos] > '9') {
            return NULL;
        }
        while (parser->pos < parser->length &&
               parser->text[parser->pos] >= '0' && parser->text[parser->pos] <= '9') {
            ++parser->pos;
        }
    }
    if (parser->pos < parser->length &&
        (parser->text[parser->pos] == 'e' || parser->text[parser->pos] == 'E')) {
        ++parser->pos;
        if (parser->pos < parser->length &&
            (parser->text[parser->pos] == '+' || parser->text[parser->pos] == '-')) {
            ++parser->pos;
        }
        if (parser->pos >= parser->length || parser->text[parser->pos] < '0' ||
            parser->text[parser->pos] > '9') {
            return NULL;
        }
        while (parser->pos < parser->length &&
               parser->text[parser->pos] >= '0' && parser->text[parser->pos] <= '9') {
            ++parser->pos;
        }
    }
    length = parser->pos - start;
    if (length == 0U || length >= sizeof(buffer)) {
        return NULL;
    }
    memcpy(buffer, parser->text + start, length);
    buffer[length] = '\0';
    value = strtod(buffer, &end);
    if (end == NULL || *end != '\0') {
        return NULL;
    }
    node = json_new_node(BADGE_JSON_NUMBER);
    if (node != NULL) {
        node->value.number = value;
    }
    return node;
}

static badge_json_t *json_parse_literal(json_parser_t *parser, const char *literal,
                                        badge_json_t *node)
{
    size_t length = strlen(literal);

    if (parser->length - parser->pos < length ||
        memcmp(parser->text + parser->pos, literal, length) != 0) {
        badge_json_free(node);
        return NULL;
    }
    parser->pos += length;
    return node;
}

static badge_json_t *json_parse_value(json_parser_t *parser, unsigned depth)
{
    char c;

    if (depth > JSON_MAX_DEPTH) {
        return NULL;
    }
    json_skip_ws(parser);
    if (parser->pos >= parser->length) {
        return NULL;
    }
    c = parser->text[parser->pos];
    if (c == '"') {
        char *string = json_parse_string_raw(parser);
        badge_json_t *node;

        if (string == NULL) {
            return NULL;
        }
        node = json_new_node(BADGE_JSON_STRING);
        if (node == NULL) {
            free(string);
            return NULL;
        }
        node->value.string = string;
        return node;
    }
    if (c == '{') {
        return json_parse_object(parser, depth);
    }
    if (c == '[') {
        return json_parse_array(parser, depth);
    }
    if (c == 't') {
        badge_json_t *node = json_new_node(BADGE_JSON_BOOL);
        if (node == NULL) {
            return NULL;
        }
        node->value.boolean = true;
        ++parser->pos;
        return json_parse_literal(parser, "rue", node);
    }
    if (c == 'f') {
        badge_json_t *node = json_new_node(BADGE_JSON_BOOL);
        if (node == NULL) {
            return NULL;
        }
        node->value.boolean = false;
        ++parser->pos;
        return json_parse_literal(parser, "alse", node);
    }
    if (c == 'n') {
        badge_json_t *node = json_new_node(BADGE_JSON_NULL);
        if (node == NULL) {
            return NULL;
        }
        ++parser->pos;
        return json_parse_literal(parser, "ull", node);
    }
    return json_parse_number(parser);
}

badge_json_t *badge_json_parse(const char *text, size_t length)
{
    json_parser_t parser = { .text = text, .length = length, .pos = 0U };
    badge_json_t *root;

    if (text == NULL) {
        return NULL;
    }
    root = json_parse_value(&parser, 0U);
    if (root == NULL) {
        return NULL;
    }
    json_skip_ws(&parser);
    if (parser.pos != parser.length) {
        badge_json_free(root);
        return NULL;
    }
    return root;
}

void badge_json_free(badge_json_t *node)
{
    while (node != NULL) {
        badge_json_t *next = node->next;

        if (node->type == BADGE_JSON_STRING) {
            free(node->value.string);
        } else if (node->type == BADGE_JSON_ARRAY || node->type == BADGE_JSON_OBJECT) {
            badge_json_free(node->value.items);
        }
        free(node->key);
        free(node);
        node = next;
    }
}

const badge_json_t *badge_json_object_get(const badge_json_t *object, const char *key)
{
    const badge_json_t *member;

    if (object == NULL || object->type != BADGE_JSON_OBJECT || key == NULL) {
        return NULL;
    }
    for (member = object->value.items; member != NULL; member = member->next) {
        if (member->key != NULL && strcmp(member->key, key) == 0) {
            return member;
        }
    }
    return NULL;
}

const badge_json_t *badge_json_array_first(const badge_json_t *array)
{
    if (array == NULL || array->type != BADGE_JSON_ARRAY) {
        return NULL;
    }
    return array->value.items;
}

const char *badge_json_string(const badge_json_t *node)
{
    if (node == NULL || node->type != BADGE_JSON_STRING) {
        return NULL;
    }
    return node->value.string;
}

double badge_json_number(const badge_json_t *node, bool *ok)
{
    if (ok != NULL) {
        *ok = false;
    }
    if (node == NULL || node->type != BADGE_JSON_NUMBER) {
        return 0.0;
    }
    if (ok != NULL) {
        *ok = true;
    }
    return node->value.number;
}

bool badge_json_bool(const badge_json_t *node, bool *ok)
{
    if (ok != NULL) {
        *ok = false;
    }
    if (node == NULL || node->type != BADGE_JSON_BOOL) {
        return false;
    }
    if (ok != NULL) {
        *ok = true;
    }
    return node->value.boolean;
}
