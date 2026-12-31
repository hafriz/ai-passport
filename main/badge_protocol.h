// Wire protocol between the host bridge and the badge over BLE NUS.
// Pure C (no ESP-IDF/LVGL) so host tests exercise it directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_types.h"

/* Parses one newline-stripped snapshot line into out. Returns false for
 * malformed JSON, a non-snapshot type, or an unsupported protocol version.
 * On failure out is cleared. Unknown fields are skipped; strings are reduced
 * to printable ASCII (non-ASCII becomes '?', line-break controls become a
 * space) because the badge UI only carries Montserrat Latin fonts. */
bool badge_protocol_parse_snapshot(const char *line, size_t length,
                                   badge_snapshot_t *out);

/* Parses a {"type":"config","v":1,...} line from the host config script.
 * Credential strings preserve raw UTF-8 bytes (Wi-Fi SSIDs/passwords); keys
 * are wifi_ssid, wifi_password, opencode_url, opencode_password, interval,
 * clear_wifi, clear_opencode. */
bool badge_protocol_parse_config(const char *line, size_t length, badge_netcfg_t *out);

/* AI Bot lines from the Android bridge:
 * {"type":"ai","v":1,"phase":"ask"|"answer"|"error","text":"..."} */
#define BADGE_AI_TEXT_MAX 1024U
#define BADGE_AI_QUESTION_MAX 160U
#define BADGE_AI_PAGE_CHARS 240U
typedef enum {
    BADGE_AI_KIND_ASK = 0,
    BADGE_AI_KIND_ANSWER,
    BADGE_AI_KIND_ERROR,
} badge_ai_kind_t;
typedef struct {
    uint8_t kind;
    char text[BADGE_AI_TEXT_MAX];
} badge_ai_msg_t;
bool badge_protocol_parse_ai(const char *line, size_t length, badge_ai_msg_t *out);

void badge_snapshot_clear(badge_snapshot_t *snapshot);

/* Format outbound lines (including the trailing '\n'). Return the number of
 * bytes written, or 0 when the buffer is too small. */
size_t badge_protocol_format_hello(char *buffer, size_t capacity,
                                   const char *device_name, const char *fw_version);
size_t badge_protocol_format_ack(char *buffer, size_t capacity, uint32_t seq);
size_t badge_protocol_format_refresh(char *buffer, size_t capacity);
size_t badge_protocol_format_config_ack(char *buffer, size_t capacity, bool ok,
                                        const char *error);
