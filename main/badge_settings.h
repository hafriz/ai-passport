// Persistent Wi-Fi and OpenCode server settings (NVS).
// Stored separately from the profile; secrets are never logged.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "badge_types.h"

typedef struct {
    char wifi_ssid[BADGE_WIFI_SSID_MAX];
    char wifi_password[BADGE_WIFI_PASSWORD_MAX];
    char opencode_url[BADGE_OPENCODE_URL_MAX];
    char opencode_password[BADGE_OPENCODE_PASSWORD_MAX];
    uint16_t interval_s;
} badge_settings_t;

typedef enum {
    BADGE_SETTINGS_OK = 0,
    BADGE_SETTINGS_INVALID,
    BADGE_SETTINGS_STORAGE,
} badge_settings_result_t;

void badge_settings_init(void);
void badge_settings_get(badge_settings_t *out);
uint32_t badge_settings_generation(void);

/* Applies a config patch, validates it, persists it and increments the
 * generation on change. RAM is updated only after NVS commit succeeds. */
badge_settings_result_t badge_settings_apply(const badge_netcfg_t *cfg);
