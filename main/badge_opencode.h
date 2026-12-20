// Pure OpenCode API response parsing and snapshot construction for the badge.
// No ESP-IDF/LVGL dependencies so host tests cover the mapping directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_types.h"

#define BADGE_OC_DETAIL_MAX 3U

typedef struct {
    char session_id[BADGE_ID_MAX];
    char agent[BADGE_AGENT_MAX];
    char model[BADGE_MODEL_MAX];
    char tool[BADGE_TOOL_MAX];
    uint32_t tokens;
} badge_oc_detail_t;

/* Returns up to three session ids ordered by most recently updated. */
bool badge_opencode_select_sessions(const char *sessions, size_t length,
                                    char ids[BADGE_OC_DETAIL_MAX][BADGE_ID_MAX], size_t *count);

/* Extracts latest assistant agent/model/tool/tokens from a
 * /session/{id}/message response. Missing fields stay empty/zero. */
bool badge_opencode_extract_detail(const char *messages, size_t length,
                                   badge_oc_detail_t *out);

/* Builds the badge snapshot from the OpenCode API payloads. Optional payloads
 * (statuses, permissions, questions) may be NULL/0 when unavailable. */
bool badge_opencode_build_snapshot(const char *sessions, size_t sessions_len,
                                   const char *statuses, size_t statuses_len,
                                   const char *permissions, size_t permissions_len,
                                   const char *questions, size_t questions_len,
                                   const badge_oc_detail_t *details, size_t detail_count,
                                   uint32_t seq, uint32_t now_unix, const char *host,
                                   badge_snapshot_t *out);

/* Parses an HTTP "Date" header (RFC 7231 IMF-fixdate). */
bool badge_opencode_parse_http_date(const char *value, uint32_t *unix_time);

/* Builds "Basic <base64(opencode:password)>". */
bool badge_opencode_basic_auth(const char *password, char *out, size_t capacity);

/* Sanitizes API text to printable ASCII (for host tests / URL host cleanup). */
void badge_opencode_sanitize(const char *source, char *destination, size_t capacity);
