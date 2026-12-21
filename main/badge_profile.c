#include "badge_profile.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"

#include "badge_png.h"

#define PROFILE_NVS_NAMESPACE "badge_prof"
#define PROFILE_KEY_NAME "name"
#define PROFILE_KEY_TITLE "title"
#define PROFILE_KEY_EMAIL "email"
#define PROFILE_KEY_AVATAR "avatar"
#define PROFILE_KEY_SLEEP_MIN "sleep_min"
#define PROFILE_KEY_TIME "time"

static const char *const TAG = "badge_profile";
static badge_profile_text_t s_text = {
    .name = "Your Name",
    .title = "Designation",
    .email = "you@example.com",
};
static uint32_t s_sleep_min = BADGE_SLEEP_MIN_DEFAULT;
static uint32_t s_time_epoch;
static uint16_t s_avatar[BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE];
static bool s_avatar_present;
static uint32_t s_avatar_revision;

static void copy_field(char *destination, size_t capacity, const char *source)
{
    if (capacity == 0U) {
        return;
    }
    if (source == NULL) {
        destination[0] = '\0';
        return;
    }
    (void)strncpy(destination, source, capacity - 1U);
    destination[capacity - 1U] = '\0';
}

static void load_string(nvs_handle_t handle, const char *key, char *destination, size_t capacity)
{
    size_t length = capacity;
    esp_err_t err = nvs_get_str(handle, key, destination, &length);

    if (err != ESP_OK || length == 0U || length > capacity) {
        return;
    }
    destination[capacity - 1U] = '\0';
}

static bool read_avatar_blob(nvs_handle_t handle, uint16_t *pixels)
{
    size_t length = sizeof(s_avatar);
    esp_err_t err = nvs_get_blob(handle, PROFILE_KEY_AVATAR, pixels, &length);

    return err == ESP_OK && length == sizeof(s_avatar);
}

void badge_profile_init(void)
{
    nvs_handle_t handle;
    size_t blob_length = sizeof(s_avatar);

    s_sleep_min = BADGE_SLEEP_MIN_DEFAULT;
    s_time_epoch = 0U;
    s_avatar_present = false;
    s_avatar_revision = 0U;
    memset(s_avatar, 0, sizeof(s_avatar));

    if (nvs_open(PROFILE_NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return;
    }
    load_string(handle, PROFILE_KEY_NAME, s_text.name, sizeof(s_text.name));
    load_string(handle, PROFILE_KEY_TITLE, s_text.title, sizeof(s_text.title));
    load_string(handle, PROFILE_KEY_EMAIL, s_text.email, sizeof(s_text.email));
    {
        uint32_t sleep_min = BADGE_SLEEP_MIN_DEFAULT;

        if (nvs_get_u32(handle, PROFILE_KEY_SLEEP_MIN, &sleep_min) == ESP_OK) {
            s_sleep_min = sleep_min;
        }
    }
    {
        uint32_t time_epoch = 0U;

        if (nvs_get_u32(handle, PROFILE_KEY_TIME, &time_epoch) == ESP_OK) {
            s_time_epoch = time_epoch;
        }
    }
    if (nvs_get_blob(handle, PROFILE_KEY_AVATAR, NULL, &blob_length) == ESP_OK &&
        blob_length == sizeof(s_avatar) && read_avatar_blob(handle, s_avatar)) {
        s_avatar_present = true;
        s_avatar_revision = 1U;
    }
    nvs_close(handle);
}

const badge_profile_text_t *badge_profile_text(void)
{
    return &s_text;
}

uint32_t badge_profile_sleep_min(void)
{
    return s_sleep_min;
}

uint32_t badge_profile_epoch(void)
{
    return s_time_epoch;
}

const uint16_t *badge_profile_avatar_pixels(void)
{
    return s_avatar;
}

uint16_t *badge_profile_avatar_edit_buffer(void)
{
    return s_avatar;
}

void badge_profile_avatar_reload(void)
{
    nvs_handle_t handle;
    size_t blob_length = sizeof(s_avatar);

    s_avatar_present = false;
    memset(s_avatar, 0, sizeof(s_avatar));
    if (nvs_open(PROFILE_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_blob(handle, PROFILE_KEY_AVATAR, NULL, &blob_length) == ESP_OK &&
            blob_length == sizeof(s_avatar) && read_avatar_blob(handle, s_avatar)) {
            s_avatar_present = true;
        }
        nvs_close(handle);
    }
    ++s_avatar_revision;
    if (s_avatar_revision == 0U) {
        s_avatar_revision = 1U;
    }
}

bool badge_profile_avatar_present(void)
{
    return s_avatar_present;
}

uint32_t badge_profile_avatar_revision(void)
{
    return s_avatar_revision;
}

uint8_t badge_profile_apply_config(const badge_tc_config_t *config)
{
    badge_profile_text_t next = s_text;
    uint32_t next_sleep_min = config != NULL && config->has_sleep_min
                                  ? config->sleep_min
                                  : s_sleep_min;
    uint32_t next_time = config != NULL && config->has_time
                             ? config->time_epoch
                             : s_time_epoch;
    nvs_handle_t handle;
    esp_err_t err;
    bool changed = false;

    if (config == NULL || !badge_tc_config_has_changes(config)) {
        return BADGE_TC_STATUS_DONE;
    }
    if (config->has_name) {
        copy_field(next.name, sizeof(next.name), config->name);
        changed = changed || strcmp(next.name, s_text.name) != 0;
    }
    if (config->has_title) {
        copy_field(next.title, sizeof(next.title), config->title);
        changed = changed || strcmp(next.title, s_text.title) != 0;
    }
    if (config->has_email) {
        copy_field(next.email, sizeof(next.email), config->email);
        changed = changed || strcmp(next.email, s_text.email) != 0;
    }
    if (config->has_sleep_min) {
        changed = changed || next_sleep_min != s_sleep_min;
    }
    if (config->has_time) {
        changed = changed || next_time != s_time_epoch;
    }
    if (!changed) {
        return BADGE_TC_STATUS_DONE;
    }

    err = nvs_open(PROFILE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "profile NVS open failed: %s", esp_err_to_name(err));
        return BADGE_TC_STATUS_STORAGE;
    }
    err = nvs_set_str(handle, PROFILE_KEY_NAME, next.name);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, PROFILE_KEY_TITLE, next.title);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(handle, PROFILE_KEY_EMAIL, next.email);
    }
    if (err == ESP_OK && config->has_sleep_min) {
        err = nvs_set_u32(handle, PROFILE_KEY_SLEEP_MIN, next_sleep_min);
    }
    if (err == ESP_OK && config->has_time) {
        err = nvs_set_u32(handle, PROFILE_KEY_TIME, next_time);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "profile save failed: %s", esp_err_to_name(err));
        return BADGE_TC_STATUS_STORAGE;
    }
    s_text = next;
    s_sleep_min = next_sleep_min;
    s_time_epoch = next_time;
    return BADGE_TC_STATUS_DONE;
}

uint8_t badge_profile_apply_avatar(const uint16_t *pixels)
{
    nvs_handle_t handle;
    esp_err_t err;

    if (pixels == NULL) {
        return BADGE_TC_STATUS_DECODE;
    }
    err = nvs_open(PROFILE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, PROFILE_KEY_AVATAR, pixels, sizeof(s_avatar));
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "avatar save failed: %s", esp_err_to_name(err));
        return BADGE_TC_STATUS_STORAGE;
    }
    if (pixels != s_avatar) {
        memcpy(s_avatar, pixels, sizeof(s_avatar));
    }
    s_avatar_present = true;
    ++s_avatar_revision;
    if (s_avatar_revision == 0U) {
        s_avatar_revision = 1U;
    }
    return BADGE_TC_STATUS_DONE;
}
