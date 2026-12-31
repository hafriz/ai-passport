// AI Bot screen data received from the Android bridge over BLE NUS.
// The bridge app talks to the OpenCode Go API; the badge only stores and
// displays the latest question/answer (no TLS or API key on the ESP32-C3).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_protocol.h"

typedef enum {
    BADGE_AI_IDLE = 0,
    BADGE_AI_THINKING,
    BADGE_AI_ANSWER,
    BADGE_AI_ERROR,
} badge_ai_phase_t;

void badge_ai_init(void);
/* Parses one {"type":"ai",...} line and stores it. Callable from the BLE
 * callback task. Returns true when the line was an AI message. */
bool badge_ai_handle_line(const char *line, size_t length);

uint8_t badge_ai_phase(void);
uint32_t badge_ai_revision(void);
void badge_ai_get(char *question, size_t question_capacity, char *answer,
                  size_t answer_capacity);
uint8_t badge_ai_page_count(void);
