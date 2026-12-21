// Shared protocol and snapshot types for the OpenCode Badge application.
// This header deliberately avoids ESP-IDF and LVGL so host tests can compile
// the state machine and parser directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BADGE_PROTO_VERSION 1U
#define BADGE_FW_VERSION "1.0.0"

/* The badge keeps only the most relevant items so a snapshot fits in one BLE
 * notification burst well below BADGE_JSON_LINE_MAX. */
#define BADGE_SESSION_MAX 3U
#define BADGE_PROMPT_MAX 3U

#define BADGE_ID_MAX 28U
#define BADGE_SESSION_TITLE_MAX 40U
#define BADGE_AGENT_MAX 16U
#define BADGE_MODEL_MAX 24U
#define BADGE_TOOL_MAX 16U
#define BADGE_PROMPT_TITLE_MAX 48U
#define BADGE_HOST_MAX 24U
#define BADGE_VERSION_MAX 16U
#define BADGE_DEVICE_NAME_MAX 24U

/* Profile shown on the first screen. Limits match the AI Passport app:
 * name and title up to 47 bytes each; email/contact accepts up to 63 bytes. */
#define BADGE_PROFILE_NAME_MAX 48U
#define BADGE_PROFILE_TITLE_MAX 48U
#define BADGE_PROFILE_EMAIL_MAX 64U

/* Default auto screen-off time in minutes, matching the AI Passport app. */
#define BADGE_SLEEP_MIN_DEFAULT 15U

typedef struct {
    char name[BADGE_PROFILE_NAME_MAX];
    char title[BADGE_PROFILE_TITLE_MAX];
    char email[BADGE_PROFILE_EMAIL_MAX];
} badge_profile_text_t;

/* Network/OpenCode configuration sent from the host config script over NUS. */
#define BADGE_WIFI_SSID_MAX 33U
#define BADGE_WIFI_PASSWORD_MAX 65U
#define BADGE_OPENCODE_URL_MAX 129U
#define BADGE_OPENCODE_PASSWORD_MAX 129U
#define BADGE_NET_INTERVAL_DEFAULT 2U
#define BADGE_NET_INTERVAL_MIN 1U
#define BADGE_NET_INTERVAL_MAX 3600U

typedef enum {
    BADGE_NET_DISABLED = 0,
    BADGE_NET_CONNECTING,
    BADGE_NET_CONNECTED,
    BADGE_NET_ERROR,
} badge_net_state_t;

typedef struct {
    bool has_wifi_ssid;
    bool has_wifi_password;
    bool has_opencode_url;
    bool has_opencode_password;
    bool has_interval;
    bool clear_wifi;
    bool clear_opencode;
    uint16_t interval_s;
    char wifi_ssid[BADGE_WIFI_SSID_MAX];
    char wifi_password[BADGE_WIFI_PASSWORD_MAX];
    char opencode_url[BADGE_OPENCODE_URL_MAX];
    char opencode_password[BADGE_OPENCODE_PASSWORD_MAX];
} badge_netcfg_t;

typedef enum {
    BADGE_OVERALL_OFFLINE = 0,
    BADGE_OVERALL_IDLE,
    BADGE_OVERALL_WORKING,
    BADGE_OVERALL_WAITING,
} badge_overall_t;

typedef enum {
    BADGE_SESSION_IDLE = 0,
    BADGE_SESSION_BUSY,
    BADGE_SESSION_RETRY,
} badge_session_state_t;

typedef enum {
    BADGE_PROMPT_PERMISSION = 0,
    BADGE_PROMPT_QUESTION,
    BADGE_PROMPT_UPTIME,
} badge_prompt_kind_t;

typedef struct {
    char id[BADGE_ID_MAX];
    char title[BADGE_SESSION_TITLE_MAX];
    char agent[BADGE_AGENT_MAX];
    char model[BADGE_MODEL_MAX];
    char tool[BADGE_TOOL_MAX];
    uint32_t tokens;
    uint32_t updated_unix; /* Seconds since epoch on the host clock. */
    uint32_t age_s;        /* Seconds between last update and snapshot time. */
    uint8_t state;         /* badge_session_state_t */
} badge_session_t;

typedef struct {
    char id[BADGE_ID_MAX];
    char session_id[BADGE_ID_MAX];
    char title[BADGE_PROMPT_TITLE_MAX];
    uint8_t kind; /* badge_prompt_kind_t */
} badge_prompt_t;

typedef struct {
    uint32_t seq;
    uint32_t host_time;
    char host[BADGE_HOST_MAX];
    char oc_version[BADGE_VERSION_MAX];
    uint8_t overall; /* badge_overall_t reported by the bridge. */
    uint8_t session_count;
    uint8_t prompt_count;
    uint32_t busy_count;
    uint32_t idle_count;
    uint32_t total_sessions;
    uint32_t total_tokens;
    badge_session_t sessions[BADGE_SESSION_MAX];
    badge_prompt_t prompts[BADGE_PROMPT_MAX];
} badge_snapshot_t;

static inline uint8_t badge_overall_from_u8(uint8_t value)
{
    return value <= (uint8_t)BADGE_OVERALL_WAITING ? value : (uint8_t)BADGE_OVERALL_OFFLINE;
}

static inline uint8_t badge_session_state_from_u8(uint8_t value)
{
    return value <= (uint8_t)BADGE_SESSION_RETRY ? value : (uint8_t)BADGE_SESSION_IDLE;
}

static inline uint8_t badge_prompt_kind_from_u8(uint8_t value)
{
    return value <= (uint8_t)BADGE_PROMPT_UPTIME ? value : (uint8_t)BADGE_PROMPT_PERMISSION;
}
