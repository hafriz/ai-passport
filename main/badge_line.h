#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Maximum length of one newline-delimited bridge message (excluding NUL).
 * Snapshots are capped by the host bridge below this bound; overlong lines are
 * discarded up to the next newline so a noisy link cannot wedge the parser. */
#define BADGE_JSON_LINE_MAX 3072U

typedef enum {
    BADGE_LINE_OK,
    BADGE_LINE_OVERFLOW,
    BADGE_LINE_ABORTED,
} badge_line_result_t;

typedef bool (*badge_line_callback_t)(const char *line, size_t length, void *context);

typedef struct {
    char data[BADGE_JSON_LINE_MAX + 1];
    size_t length;
    bool discarding;
} badge_line_buffer_t;

void badge_line_init(badge_line_buffer_t *buffer);
badge_line_result_t badge_line_push(badge_line_buffer_t *buffer, const uint8_t *bytes,
                                    size_t length, badge_line_callback_t callback, void *context);
