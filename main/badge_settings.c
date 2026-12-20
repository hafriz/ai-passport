#include "badge_settings.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#define SETTINGS_NAMESPACE "badge_net"
#define KEY_SSID "ssid"
#define KEY_WIFI_PASS "wifi_pass"
#define KEY_URL "url"
#define KEY_OC_PASS "oc_pass"
#define KEY_INTERVAL "interval"

static SemaphoreHandle_t s_mutex;
static badge_settings_t s_settings;
static uint32_t s_generation;

static void settings_copy_string(char *dst, size_t capacity, const char *src)
{
    if (capacity == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)strncpy(dst, src, capacity - 1U);
    dst[capacity - 1U] = '\0';
}

static bool valid_url(const char *url)
{
    size_t length;
    size_t i;

    if (url == NULL || url[0] == '\0') {
        return true;
    }
    length = strlen(url);
    if (length >= BADGE_OPENCODE_URL_MAX || strncmp(url, "http://", 7U) != 0) {
        return false;
    }
    if (url[7] == '\0' || url[7] == '/') {
        return false;
    }
    for (i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20U || c >= 0x7fU) {
            return false;
        }
    }
    return true;
}

static void trim_url(char *url)
{
    size_t length = strlen(url);

    while (length > 7U && url[length - 1U] == '/') {
        url[--length] = '\0';
    }
}

static esp_err_t set_string(nvs_handle_t handle, const char *key, const char *value)
{
    if (value[0] == '\0') {
        esp_err_t err = nvs_erase_key(handle, key);
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
    }
    return nvs_set_str(handle, key, value);
}

static void load_string(nvs_handle_t handle, const char *key, char *dst, size_t capacity)
{
    size_t length = capacity;

    if (nvs_get_str(handle, key, dst, &length) != ESP_OK || length > capacity) {
        dst[0] = '\0';
    } else {
        dst[capacity - 1U] = '\0';
    }
}

void badge_settings_init(void)
{
    nvs_handle_t handle;
    uint16_t interval = BADGE_NET_INTERVAL_DEFAULT;

    memset(&s_settings, 0, sizeof(s_settings));
    s_settings.interval_s = BADGE_NET_INTERVAL_DEFAULT;
    s_mutex = xSemaphoreCreateMutex();
    if (nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return;
    }
    load_string(handle, KEY_SSID, s_settings.wifi_ssid, sizeof(s_settings.wifi_ssid));
    load_string(handle, KEY_WIFI_PASS, s_settings.wifi_password, sizeof(s_settings.wifi_password));
    load_string(handle, KEY_URL, s_settings.opencode_url, sizeof(s_settings.opencode_url));
    load_string(handle, KEY_OC_PASS, s_settings.opencode_password,
                sizeof(s_settings.opencode_password));
    if (nvs_get_u16(handle, KEY_INTERVAL, &interval) == ESP_OK &&
        interval >= BADGE_NET_INTERVAL_MIN && interval <= BADGE_NET_INTERVAL_MAX) {
        s_settings.interval_s = interval;
    }
    nvs_close(handle);
    if (!valid_url(s_settings.opencode_url)) {
        s_settings.opencode_url[0] = '\0';
    } else {
        trim_url(s_settings.opencode_url);
    }
}

void badge_settings_get(badge_settings_t *out)
{
    if (out == NULL) {
        return;
    }
    if (s_mutex != NULL) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
    *out = s_settings;
    if (s_mutex != NULL) {
        xSemaphoreGive(s_mutex);
    }
}

uint32_t badge_settings_generation(void)
{
    uint32_t generation;

    if (s_mutex != NULL) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
    generation = s_generation;
    if (s_mutex != NULL) {
        xSemaphoreGive(s_mutex);
    }
    return generation;
}

badge_settings_result_t badge_settings_apply(const badge_netcfg_t *cfg)
{
    badge_settings_t next;
    nvs_handle_t handle;
    esp_err_t err;

    if (cfg == NULL) {
        return BADGE_SETTINGS_INVALID;
    }
    badge_settings_get(&next);

    if (cfg->clear_wifi) {
        next.wifi_ssid[0] = '\0';
        next.wifi_password[0] = '\0';
    }
    if (cfg->has_wifi_ssid) {
        settings_copy_string(next.wifi_ssid, sizeof(next.wifi_ssid), cfg->wifi_ssid);
    }
    if (cfg->has_wifi_password) {
        settings_copy_string(next.wifi_password, sizeof(next.wifi_password),
                             cfg->wifi_password);
    }
    if (cfg->clear_opencode) {
        next.opencode_url[0] = '\0';
        next.opencode_password[0] = '\0';
    }
    if (cfg->has_opencode_url) {
        settings_copy_string(next.opencode_url, sizeof(next.opencode_url),
                             cfg->opencode_url);
    }
    if (cfg->has_opencode_password) {
        settings_copy_string(next.opencode_password, sizeof(next.opencode_password),
                             cfg->opencode_password);
    }
    if (cfg->has_interval) {
        if (cfg->interval_s < BADGE_NET_INTERVAL_MIN ||
            cfg->interval_s > BADGE_NET_INTERVAL_MAX) {
            return BADGE_SETTINGS_INVALID;
        }
        next.interval_s = cfg->interval_s;
    }

    if (strlen(next.wifi_ssid) > BADGE_WIFI_SSID_MAX - 1U ||
        strlen(next.wifi_password) > BADGE_WIFI_PASSWORD_MAX - 1U ||
        strlen(next.opencode_password) > BADGE_OPENCODE_PASSWORD_MAX - 1U) {
        return BADGE_SETTINGS_INVALID;
    }
    if (!valid_url(next.opencode_url)) {
        return BADGE_SETTINGS_INVALID;
    }
    trim_url(next.opencode_url);
    if (next.interval_s < BADGE_NET_INTERVAL_MIN ||
        next.interval_s > BADGE_NET_INTERVAL_MAX) {
        next.interval_s = BADGE_NET_INTERVAL_DEFAULT;
    }

    if (memcmp(&next, &s_settings, sizeof(next)) == 0) {
        return BADGE_SETTINGS_OK;
    }

    err = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = set_string(handle, KEY_SSID, next.wifi_ssid);
        if (err == ESP_OK) {
            err = set_string(handle, KEY_WIFI_PASS, next.wifi_password);
        }
        if (err == ESP_OK) {
            err = set_string(handle, KEY_URL, next.opencode_url);
        }
        if (err == ESP_OK) {
            err = set_string(handle, KEY_OC_PASS, next.opencode_password);
        }
        if (err == ESP_OK) {
            err = nvs_set_u16(handle, KEY_INTERVAL, next.interval_s);
        }
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (err != ESP_OK) {
        return BADGE_SETTINGS_STORAGE;
    }

    if (s_mutex != NULL) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
    s_settings = next;
    ++s_generation;
    if (s_mutex != NULL) {
        xSemaphoreGive(s_mutex);
    }
    return BADGE_SETTINGS_OK;
}
