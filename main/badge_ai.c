#include "badge_ai.h"

#include <string.h>

#include "freertos/FreeRTOS.h"

#include "badge_protocol.h"
#include "badge_state.h"

static portMUX_TYPE s_ai_mux = portMUX_INITIALIZER_UNLOCKED;
static badge_ai_msg_t s_parse_msg;
static char s_question[BADGE_AI_QUESTION_MAX];
static char s_answer[BADGE_AI_TEXT_MAX];
static uint8_t s_phase = BADGE_AI_IDLE;
static uint32_t s_revision;

static uint8_t page_count_for(const char *text)
{
    size_t length = strlen(text);
    size_t pages;

    if (length == 0U) {
        return 1U;
    }
    pages = (length + BADGE_AI_PAGE_CHARS - 1U) / BADGE_AI_PAGE_CHARS;
    if (pages > BADGE_AI_MAX_PAGES) {
        pages = BADGE_AI_MAX_PAGES;
    }
    return (uint8_t)pages;
}

void badge_ai_init(void)
{
    taskENTER_CRITICAL(&s_ai_mux);
    memset(s_question, 0, sizeof(s_question));
    memset(s_answer, 0, sizeof(s_answer));
    s_phase = BADGE_AI_IDLE;
    s_revision = 0U;
    taskEXIT_CRITICAL(&s_ai_mux);
}

bool badge_ai_handle_line(const char *line, size_t length)
{
    badge_ai_phase_t next_phase;

    if (!badge_protocol_parse_ai(line, length, &s_parse_msg)) {
        return false;
    }
    taskENTER_CRITICAL(&s_ai_mux);
    if (s_parse_msg.kind == BADGE_AI_KIND_ASK) {
        size_t qlen = strlen(s_parse_msg.text);
        if (qlen >= sizeof(s_question)) {
            qlen = sizeof(s_question) - 1U;
        }
        memcpy(s_question, s_parse_msg.text, qlen);
        s_question[qlen] = '\0';
        s_answer[0] = '\0';
        next_phase = BADGE_AI_THINKING;
    } else {
        memcpy(s_answer, s_parse_msg.text, sizeof(s_answer));
        s_answer[sizeof(s_answer) - 1U] = '\0';
        next_phase = s_parse_msg.kind == BADGE_AI_KIND_ERROR ? BADGE_AI_ERROR
                                                             : BADGE_AI_ANSWER;
    }
    s_phase = (uint8_t)next_phase;
    ++s_revision;
    if (s_revision == 0U) {
        s_revision = 1U;
    }
    taskEXIT_CRITICAL(&s_ai_mux);
    return true;
}

uint8_t badge_ai_phase(void)
{
    uint8_t phase;

    taskENTER_CRITICAL(&s_ai_mux);
    phase = s_phase;
    taskEXIT_CRITICAL(&s_ai_mux);
    return phase;
}

uint32_t badge_ai_revision(void)
{
    uint32_t revision;

    taskENTER_CRITICAL(&s_ai_mux);
    revision = s_revision;
    taskEXIT_CRITICAL(&s_ai_mux);
    return revision;
}

void badge_ai_get(char *question, size_t question_capacity, char *answer,
                  size_t answer_capacity)
{
    taskENTER_CRITICAL(&s_ai_mux);
    if (question != NULL && question_capacity > 0U) {
        size_t length = strlen(s_question);
        if (length >= question_capacity) {
            length = question_capacity - 1U;
        }
        memcpy(question, s_question, length);
        question[length] = '\0';
    }
    if (answer != NULL && answer_capacity > 0U) {
        size_t length = strlen(s_answer);
        if (length >= answer_capacity) {
            length = answer_capacity - 1U;
        }
        memcpy(answer, s_answer, length);
        answer[length] = '\0';
    }
    taskEXIT_CRITICAL(&s_ai_mux);
}

uint8_t badge_ai_page_count(void)
{
    uint8_t pages;

    taskENTER_CRITICAL(&s_ai_mux);
    pages = page_count_for(s_answer);
    taskEXIT_CRITICAL(&s_ai_mux);
    return pages;
}
