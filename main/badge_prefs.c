#include "badge_prefs.h"

#include "esp_log.h"
#include "nvs.h"

#include "badge_state.h"

#define PREFS_NAMESPACE "badge_pref"
#define KEY_BRIGHTNESS "bright"

static const char *const TAG = "badge_prefs";
static uint8_t s_brightness_level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;

void badge_prefs_init(void)
{
    nvs_handle_t handle;
    uint8_t level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;

    if (nvs_open(PREFS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        s_brightness_level = level;
        return;
    }
    if (nvs_get_u8(handle, KEY_BRIGHTNESS, &level) == ESP_OK &&
        level < BADGE_BRIGHTNESS_LEVEL_COUNT) {
        s_brightness_level = level;
    } else {
        s_brightness_level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;
    }
    nvs_close(handle);
}

uint8_t badge_prefs_brightness_level(void)
{
    return s_brightness_level;
}

void badge_prefs_set_brightness_level(uint8_t level)
{
    nvs_handle_t handle;
    esp_err_t err;

    if (level >= BADGE_BRIGHTNESS_LEVEL_COUNT) {
        level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;
    }
    if (level == s_brightness_level) {
        return;
    }
    if (nvs_open(PREFS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
        s_brightness_level = level;
        return;
    }
    err = nvs_set_u8(handle, KEY_BRIGHTNESS, level);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "brightness save failed: %s", esp_err_to_name(err));
    }
    s_brightness_level = level;
}
