// Small JSON DOM parser used for OpenCode HTTP API responses.
// Pure C (no ESP-IDF/LVGL) so host tests exercise response parsing directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    BADGE_JSON_NULL = 0,
    BADGE_JSON_BOOL,
    BADGE_JSON_NUMBER,
    BADGE_JSON_STRING,
    BADGE_JSON_ARRAY,
    BADGE_JSON_OBJECT,
} badge_json_type_t;

typedef struct badge_json {
    badge_json_type_t type;
    char *key; /* Set for object members; NULL for array items/root. */
    union {
        bool boolean;
        double number;
        char *string;
        struct badge_json *items; /* Array items or object members. */
    } value;
    struct badge_json *next;
} badge_json_t;

/* Parses one complete JSON value. Returns NULL on malformed input. */
badge_json_t *badge_json_parse(const char *text, size_t length);
void badge_json_free(badge_json_t *node);

const badge_json_t *badge_json_object_get(const badge_json_t *object, const char *key);
const badge_json_t *badge_json_array_first(const badge_json_t *array);
const char *badge_json_string(const badge_json_t *node);
double badge_json_number(const badge_json_t *node, bool *ok);
bool badge_json_bool(const badge_json_t *node, bool *ok);
