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

static const char *const TAG = "badge_profile";
static badge_profile_text_t s_text = {
    .name = "Your Name",
    .title = "Designation",
    .email = "you@example.com",
};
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

static void restore_avatar_from_nvs(void)
{
    nvs_handle_t handle;

    if (nvs_open(PROFILE_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        if (s_avatar_present && read_avatar_blob(handle, s_avatar)) {
            nvs_close(handle);
            return;
        }
        nvs_close(handle);
    }
    memset(s_avatar, 0, sizeof(s_avatar));
    s_avatar_present = false;
}

void badge_profile_init(void)
{
    nvs_handle_t handle;
    size_t blob_length = sizeof(s_avatar);

    s_avatar_present = false;
    s_avatar_revision = 0U;
    memset(s_avatar, 0, sizeof(s_avatar));

    if (nvs_open(PROFILE_NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return;
    }
    load_string(handle, PROFILE_KEY_NAME, s_text.name, sizeof(s_text.name));
    load_string(handle, PROFILE_KEY_TITLE, s_text.title, sizeof(s_text.title));
    load_string(handle, PROFILE_KEY_EMAIL, s_text.email, sizeof(s_text.email));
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

const uint16_t *badge_profile_avatar_pixels(void)
{
    return s_avatar;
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
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "profile save failed: %s", esp_err_to_name(err));
        return BADGE_TC_STATUS_STORAGE;
    }
    s_text = next;
    return BADGE_TC_STATUS_DONE;
}

uint8_t badge_profile_apply_png(const uint8_t *png, size_t length)
{
    nvs_handle_t handle;
    esp_err_t err;

    if (png == NULL || length == 0U) {
        return BADGE_TC_STATUS_DECODE;
    }
    if (!badge_png_decode_avatar(png, length, s_avatar)) {
        restore_avatar_from_nvs();
        return BADGE_TC_STATUS_DECODE;
    }

    err = nvs_open(PROFILE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, PROFILE_KEY_AVATAR, s_avatar, sizeof(s_avatar));
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "avatar save failed: %s", esp_err_to_name(err));
        restore_avatar_from_nvs();
        return BADGE_TC_STATUS_STORAGE;
    }
    s_avatar_present = true;
    ++s_avatar_revision;
    if (s_avatar_revision == 0U) {
        s_avatar_revision = 1U;
    }
    return BADGE_TC_STATUS_DONE;
}
