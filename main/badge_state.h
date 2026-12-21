// Pure application state machine and view-model helpers for OpenCode Badge.
// No ESP-IDF or LVGL dependencies so host tests cover timing, navigation,
// power saving, and staleness logic directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_types.h"

#define BADGE_STALE_MS 10000ULL
#define BADGE_DIM_AFTER_MS 15000ULL
#define BADGE_REFRESH_TOAST_MS 1500ULL
#define BADGE_PASSKEY_TIMEOUT_MS 90000ULL
/* UMT / Malaysia local time (UTC+8) for the header clock. */
#define BADGE_CLOCK_TZ_OFFSET_SECONDS (8U * 3600U)

#define BADGE_BACKLIGHT_ON 100U
#define BADGE_BACKLIGHT_DIM 15U
#define BADGE_BACKLIGHT_OFF 0U

typedef enum {
    BADGE_SCREEN_PROFILE = 0,
    BADGE_SCREEN_COMPANION,
    BADGE_SCREEN_SESSIONS,
    BADGE_SCREEN_ALERTS,
    BADGE_SCREEN_LINK,
    BADGE_SCREEN_ALBUM,
    BADGE_SCREEN_COUNT,
} badge_screen_t;

typedef enum {
    BADGE_POWER_ON = 0,
    BADGE_POWER_DIM,
    BADGE_POWER_OFF,
} badge_power_t;

typedef enum {
    BADGE_LINK_UNAVAILABLE = 0,
    BADGE_LINK_ADVERTISING,
    BADGE_LINK_PAIRING,
    BADGE_LINK_SECURE,
} badge_link_t;

typedef enum {
    BADGE_BATTERY_UNAVAILABLE = 0,
    BADGE_BATTERY_LOW,
    BADGE_BATTERY_WARN,
    BADGE_BATTERY_GOOD,
} badge_battery_bucket_t;

typedef enum {
    BADGE_EVENT_TICK = 0,
    BADGE_EVENT_KEY_UP,
    BADGE_EVENT_KEY_DOWN,
    BADGE_EVENT_KEY_OK,
    BADGE_EVENT_KEY_OK_LONG,
    BADGE_EVENT_SNAPSHOT,
    BADGE_EVENT_BLE_CONNECTED,
    BADGE_EVENT_BLE_DISCONNECTED,
    BADGE_EVENT_BLE_PASSKEY,
    BADGE_EVENT_BLE_SECURE,
    BADGE_EVENT_BLE_UNSECURE,
    BADGE_EVENT_PROFILE,
    BADGE_EVENT_ALBUM,
    BADGE_EVENT_NET_STATE,
    BADGE_EVENT_SNAPSHOT_LOCAL,
} badge_event_type_t;

typedef struct {
    badge_event_type_t type;
    union {
        badge_snapshot_t snapshot;
        badge_profile_text_t profile;
        uint32_t passkey;
        int status;
        uint8_t net_state;
    } data;
} badge_event_t;

typedef struct {
    bool update_backlight;
    uint8_t backlight;
    bool send_hello;
    bool send_ack;
    uint32_t ack_seq;
    bool send_refresh;
} badge_action_t;

typedef struct {
    badge_snapshot_t snapshot;
    bool has_snapshot;
    uint64_t snapshot_ms;
    uint32_t snapshot_seq;
    bool ble_ready;
    bool ble_connected;
    bool ble_secure;
    bool passkey_visible;
    uint32_t passkey;
    uint64_t passkey_ms;
    badge_screen_t screen;
    badge_power_t power;
    uint64_t last_activity_ms;
    uint64_t refresh_until_ms;
    badge_profile_text_t profile;
    uint8_t net_state;
    uint32_t sleep_min;
    bool clock_valid;
    uint32_t clock_epoch;
    uint64_t clock_ms;
} badge_state_t;

typedef struct {
    bool available;
    uint8_t percent;
} badge_battery_input_t;

typedef struct {
    badge_screen_t screen;
    badge_power_t power;
    bool passkey_visible;
    uint32_t passkey;
    bool refresh_active;
    badge_link_t link;
    bool stale;
    bool has_snapshot;
    uint8_t overall;
    bool ble_connected;
    bool ble_secure;
    bool ble_ready;
    char host[BADGE_HOST_MAX];
    char oc_version[BADGE_VERSION_MAX];
    uint32_t seq;
    uint32_t snapshot_age_s;
    uint32_t busy_count;
    uint32_t idle_count;
    uint32_t total_sessions;
    uint32_t total_tokens;
    uint8_t session_count;
    uint8_t prompt_count;
    badge_session_t sessions[BADGE_SESSION_MAX];
    badge_prompt_t prompts[BADGE_PROMPT_MAX];
    bool battery_available;
    uint8_t battery_percent;
    badge_battery_bucket_t battery_bucket;
    badge_profile_text_t profile;
    const uint16_t *avatar_pixels;
    bool avatar_present;
    uint32_t avatar_revision;
    bool album_present;
    uint32_t album_revision;
    bool clock_valid;
    uint32_t clock_local_epoch;
    uint8_t net_state;
} badge_view_t;

void badge_state_init(badge_state_t *state, uint64_t now_ms);
void badge_state_set_ble_ready(badge_state_t *state, bool ready);
/* Auto screen-off time in minutes; 0 disables automatic screen-off. */
void badge_state_set_sleep_min(badge_state_t *state, uint32_t minutes);
/* Sets the wall clock (UTC epoch seconds) from the app or bridge snapshot. */
void badge_state_set_clock(badge_state_t *state, uint32_t epoch_seconds, uint64_t now_ms);
void badge_state_apply(badge_state_t *state, const badge_event_t *event, uint64_t now_ms,
                       badge_action_t *action);
void badge_state_view(const badge_state_t *state, uint64_t now_ms,
                      const badge_battery_input_t *battery, badge_view_t *view);

uint8_t badge_battery_bucket_for(uint8_t percent);
void badge_format_age(uint32_t age_s, char *buffer, size_t capacity);
void badge_format_tokens(uint32_t tokens, char *buffer, size_t capacity);
/* Formats a UTC epoch as "DD/MM HH:MM" (caller adds the local timezone). */
void badge_format_clock(uint32_t epoch_seconds, char *buffer, size_t capacity);
const char *badge_overall_label(uint8_t overall);
const char *badge_session_state_label(uint8_t state);
const char *badge_prompt_kind_label(uint8_t kind);
const char *badge_link_label(badge_link_t link);
const char *badge_net_state_label(uint8_t state);
