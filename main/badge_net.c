#include "badge_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "badge_opencode.h"
#include "badge_settings.h"

#define NET_TASK_STACK 6144U
#define NET_TASK_PRIORITY 4U
#define HTTP_TIMEOUT_MS 4000
#define HTTP_MAX_BODY (32U * 1024U)
#define WIFI_CONNECT_TIMEOUT_MS 15000U
#define WIFI_RETRY_DELAY_MS 3000U
#define HTTP_FAILURE_LIMIT 3U

static const char *const TAG = "badge_net";

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
    size_t maximum;
    bool overflow;
    bool has_date;
    char date[48];
} http_buffer_t;

static TaskHandle_t s_task;
static badge_net_event_cb_t s_callback;
static void *s_callback_context;
static bool s_wifi_driver_ready;
static bool s_wifi_started;
static bool s_wifi_connected;
static bool s_wifi_disconnect_pending;
static uint8_t s_disconnect_reason;
static uint32_t s_sequence;
static uint8_t s_last_state = 0xffU;

static void net_notify_task(void)
{
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

static void emit_state(uint8_t state)
{
    if (state == s_last_state) {
        return;
    }
    s_last_state = state;
    if (s_callback != NULL) {
        s_callback(s_callback_context, state, NULL);
    }
}

static void emit_snapshot(const badge_snapshot_t *snapshot)
{
    s_last_state = BADGE_NET_CONNECTED;
    if (s_callback != NULL) {
        s_callback(s_callback_context, BADGE_NET_CONNECTED, snapshot);
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *data)
{
    (void)arg;
    (void)base;

    if (event_id == WIFI_EVENT_STA_START) {
        s_wifi_started = true;
        net_notify_task();
    } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = data;
        s_wifi_connected = false;
        s_wifi_disconnect_pending = true;
        s_disconnect_reason = event != NULL ? event->reason : 0U;
        net_notify_task();
    } else if (event_id == WIFI_EVENT_STA_STOP) {
        s_wifi_started = false;
        s_wifi_connected = false;
    }
}

static void ip_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    if (event_id == IP_EVENT_STA_GOT_IP) {
        s_wifi_connected = true;
        s_wifi_disconnect_pending = false;
        net_notify_task();
    } else if (event_id == IP_EVENT_STA_LOST_IP) {
        s_wifi_connected = false;
        net_notify_task();
    }
}

static esp_err_t http_event_handler(esp_http_client_event_t *event)
{
    http_buffer_t *buffer = event->user_data;

    if (buffer == NULL) {
        return ESP_OK;
    }
    if (event->event_id == HTTP_EVENT_ON_HEADER) {
        if (event->header_key != NULL && event->header_value != NULL &&
            strcasecmp(event->header_key, "Date") == 0 && !buffer->has_date) {
            snprintf(buffer->date, sizeof(buffer->date), "%s", event->header_value);
            buffer->has_date = true;
        }
        return ESP_OK;
    }
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data != NULL &&
        event->data_len > 0 && !buffer->overflow) {
        size_t add = (size_t)event->data_len;

        if (add > buffer->maximum - buffer->length) {
            buffer->overflow = true;
            return ESP_OK;
        }
        if (buffer->length + add + 1U > buffer->capacity) {
            size_t capacity = buffer->capacity == 0U ? 1024U : buffer->capacity;
            char *next;

            while (capacity < buffer->length + add + 1U) {
                capacity *= 2U;
            }
            if (capacity > buffer->maximum + 1U) {
                capacity = buffer->maximum + 1U;
            }
            next = realloc(buffer->data, capacity);
            if (next == NULL) {
                buffer->overflow = true;
                return ESP_OK;
            }
            buffer->data = next;
            buffer->capacity = capacity;
        }
        memcpy(buffer->data + buffer->length, event->data, add);
        buffer->length += add;
        buffer->data[buffer->length] = '\0';
    }
    return ESP_OK;
}

static esp_err_t http_get(const char *base_url, const char *path, const char *password,
                          char **body, size_t *body_length, uint32_t *server_time)
{
    char url[256];
    char authorization[256];
    http_buffer_t buffer;
    esp_http_client_config_t config;
    esp_http_client_handle_t client;
    esp_err_t err;
    int written;
    int status;

    if (body == NULL || body_length == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *body = NULL;
    *body_length = 0U;
    written = snprintf(url, sizeof(url), "%s%s", base_url, path);
    if (written < 0 || (size_t)written >= sizeof(url)) {
        return ESP_ERR_INVALID_SIZE;
    }
    memset(&buffer, 0, sizeof(buffer));
    buffer.maximum = HTTP_MAX_BODY;
    memset(&config, 0, sizeof(config));
    config.url = url;
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = HTTP_TIMEOUT_MS;
    config.disable_auto_redirect = true;
    config.event_handler = http_event_handler;
    config.user_data = &buffer;
    config.buffer_size = 1024;
    config.buffer_size_tx = 512;

    client = esp_http_client_init(&config);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "User-Agent", "opencode-badge/1.0");
    if (password != NULL && password[0] != '\0') {
        if (!badge_opencode_basic_auth(password, authorization, sizeof(authorization))) {
            esp_http_client_cleanup(client);
            return ESP_ERR_INVALID_SIZE;
        }
        esp_http_client_set_header(client, "Authorization", authorization);
    }
    err = esp_http_client_perform(client);
    status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || status < 200 || status >= 300 || buffer.overflow) {
        free(buffer.data);
        return err != ESP_OK ? err : ESP_FAIL;
    }
    if (server_time != NULL && buffer.has_date) {
        uint32_t parsed = 0U;
        if (badge_opencode_parse_http_date(buffer.date, &parsed)) {
            *server_time = parsed;
        }
    }
    if (buffer.data == NULL) {
        buffer.data = malloc(1U);
        if (buffer.data == NULL) {
            return ESP_ERR_NO_MEM;
        }
        buffer.data[0] = '\0';
    }
    *body = buffer.data;
    *body_length = buffer.length;
    return ESP_OK;
}

static void extract_host(const char *url, char *out, size_t capacity)
{
    const char *start = strstr(url, "://");
    const char *end;
    size_t length;

    if (out == NULL || capacity == 0U) {
        return;
    }
    out[0] = '\0';
    if (start == NULL) {
        return;
    }
    start += 3;
    end = start;
    while (*end != '\0' && *end != '/' && *end != ':' && *end != '?' && *end != '#') {
        ++end;
    }
    length = (size_t)(end - start);
    if (length >= capacity) {
        length = capacity - 1U;
    }
    memcpy(out, start, length);
    out[length] = '\0';
}

static void url_encode_path(const char *input, char *output, size_t capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t pos = 0U;
    size_t i;

    if (output == NULL || capacity == 0U) {
        return;
    }
    output[0] = '\0';
    for (i = 0; input[i] != '\0' && pos + 4U < capacity; ++i) {
        unsigned char c = (unsigned char)input[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            output[pos++] = (char)c;
        } else {
            output[pos++] = '%';
            output[pos++] = hex[(c >> 4) & 0x0fU];
            output[pos++] = hex[c & 0x0fU];
        }
    }
    output[pos] = '\0';
}

static bool collect_snapshot(const badge_settings_t *settings, badge_snapshot_t *out)
{
    char *sessions = NULL;
    size_t sessions_len = 0U;
    char *statuses = NULL;
    size_t statuses_len = 0U;
    char *permissions = NULL;
    size_t permissions_len = 0U;
    char *questions = NULL;
    size_t questions_len = 0U;
    char ids[BADGE_OC_DETAIL_MAX][BADGE_ID_MAX];
    size_t id_count = 0U;
    badge_oc_detail_t details[BADGE_OC_DETAIL_MAX];
    size_t detail_count = 0U;
    uint32_t server_time = 0U;
    uint32_t now_unix;
    char host[64];
    bool ok = false;
    size_t i;

    memset(details, 0, sizeof(details));
    if (http_get(settings->opencode_url, "/session", settings->opencode_password, &sessions,
                 &sessions_len, &server_time) != ESP_OK) {
        return false;
    }
    if (!badge_opencode_select_sessions(sessions, sessions_len, ids, &id_count)) {
        free(sessions);
        return false;
    }
    for (i = 0; i < id_count; ++i) {
        char encoded[128];
        char path[192];
        char *message = NULL;
        size_t message_len = 0U;
        badge_oc_detail_t detail;

        url_encode_path(ids[i], encoded, sizeof(encoded));
        if (snprintf(path, sizeof(path), "/session/%s/message", encoded) >=
            (int)sizeof(path)) {
            continue;
        }
        if (http_get(settings->opencode_url, path, settings->opencode_password, &message,
                     &message_len, &server_time) != ESP_OK) {
            continue;
        }
        if (badge_opencode_extract_detail(message, message_len, &detail)) {
            snprintf(detail.session_id, sizeof(detail.session_id), "%s", ids[i]);
            details[detail_count++] = detail;
        }
        free(message);
    }

    (void)http_get(settings->opencode_url, "/session/status", settings->opencode_password,
                   &statuses, &statuses_len, &server_time);
    (void)http_get(settings->opencode_url, "/permission", settings->opencode_password,
                   &permissions, &permissions_len, &server_time);
    (void)http_get(settings->opencode_url, "/question", settings->opencode_password,
                   &questions, &questions_len, &server_time);

    if (server_time == 0U) {
        server_time = (uint32_t)time(NULL);
    }
    now_unix = server_time;
    extract_host(settings->opencode_url, host, sizeof(host));
    ok = badge_opencode_build_snapshot(
        sessions, sessions_len,
        statuses != NULL ? statuses : "", statuses_len,
        permissions != NULL ? permissions : "", permissions_len,
        questions != NULL ? questions : "", questions_len,
        details, detail_count, ++s_sequence, now_unix, host, out);
    if (s_sequence == 0U) {
        s_sequence = 1U;
    }
    free(questions);
    free(permissions);
    free(statuses);
    free(sessions);
    return ok;
}

static bool is_auth_failure(uint8_t reason)
{
    /* ESP-IDF WIFI_REASON_* auth / handshake failures (literal values keep
     * this independent of extra enum headers). */
    return reason == 2U || reason == 15U || reason == 201U || reason == 202U ||
           reason == 204U;
}

static void wait_ms(uint32_t milliseconds)
{
    TickType_t ticks = pdMS_TO_TICKS(milliseconds);
    if (ticks == 0) {
        ticks = 1;
    }
    (void)ulTaskNotifyTake(pdTRUE, ticks);
}

static bool init_wifi_driver(void)
{
    esp_err_t err;
    wifi_init_config_t init_config;

    if (s_wifi_driver_ready) {
        return true;
    }
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "netif init failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop init failed: %s", esp_err_to_name(err));
        return false;
    }
    if (esp_netif_create_default_wifi_sta() == NULL) {
        ESP_LOGE(TAG, "Wi-Fi station netif creation failed");
        return false;
    }
    init_config = (wifi_init_config_t)WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi init failed: %s", esp_err_to_name(err));
        return false;
    }
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, ip_event_handler, NULL);
    esp_wifi_set_mode(WIFI_MODE_STA);
    s_wifi_driver_ready = true;
    return true;
}

static void configure_wifi(const badge_settings_t *settings)
{
    wifi_config_t wifi_config;
    esp_err_t err;

    if (settings->wifi_ssid[0] == '\0') {
        if (s_wifi_started) {
            esp_wifi_stop();
            s_wifi_started = false;
        }
        s_wifi_connected = false;
        s_wifi_disconnect_pending = false;
        emit_state(BADGE_NET_DISABLED);
        return;
    }

    memset(&wifi_config, 0, sizeof(wifi_config));
    {
        size_t ssid_len = strlen(settings->wifi_ssid);
        size_t pass_len = strlen(settings->wifi_password);
        if (ssid_len > sizeof(wifi_config.sta.ssid)) {
            ssid_len = sizeof(wifi_config.sta.ssid);
        }
        if (pass_len > sizeof(wifi_config.sta.password)) {
            pass_len = sizeof(wifi_config.sta.password);
        }
        memcpy(wifi_config.sta.ssid, settings->wifi_ssid, ssid_len);
        memcpy(wifi_config.sta.password, settings->wifi_password, pass_len);
        wifi_config.sta.threshold.authmode =
            pass_len == 0U ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
        wifi_config.sta.pmf_cfg.capable = true;
        wifi_config.sta.pmf_cfg.required = false;
    }

    if (s_wifi_started) {
        esp_wifi_stop();
        s_wifi_started = false;
    }
    s_wifi_connected = false;
    s_wifi_disconnect_pending = false;
    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi config rejected: %s", esp_err_to_name(err));
        emit_state(BADGE_NET_ERROR);
        return;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi start failed: %s", esp_err_to_name(err));
        emit_state(BADGE_NET_ERROR);
        return;
    }
    emit_state(BADGE_NET_CONNECTING);
}

static void net_task(void *arg)
{
    badge_settings_t applied;
    uint32_t applied_generation = 0xffffffffU;
    bool wifi_config_applied = false;
    bool ip_reported = false;
    bool connect_sent = false;
    unsigned failures = 0U;
    TickType_t attempt_started = 0;
    TickType_t retry_after = 0;
    bool waiting_retry = false;

    (void)arg;
    memset(&applied, 0, sizeof(applied));
    applied.interval_s = BADGE_NET_INTERVAL_DEFAULT;

    for (;;) {
        uint32_t generation = badge_settings_generation();
        badge_settings_t current;

        if (generation != applied_generation) {
            bool wifi_changed;

            badge_settings_get(&current);
            wifi_changed = !wifi_config_applied ||
                           strcmp(current.wifi_ssid, applied.wifi_ssid) != 0 ||
                           strcmp(current.wifi_password, applied.wifi_password) != 0;
            applied = current;
            applied_generation = generation;
            failures = 0U;
            waiting_retry = false;
            ip_reported = false;
            connect_sent = false;
            if (wifi_changed) {
                if (s_wifi_driver_ready) {
                    configure_wifi(&applied);
                    wifi_config_applied = applied.wifi_ssid[0] != '\0';
                } else {
                    wifi_config_applied = false;
                }
                attempt_started = xTaskGetTickCount();
                connect_sent = false;
            }
        }

        if (applied.wifi_ssid[0] == '\0') {
            if (wifi_config_applied) {
                configure_wifi(&applied);
                wifi_config_applied = false;
            }
            emit_state(BADGE_NET_DISABLED);
            wait_ms(500);
            continue;
        }
        if (!wifi_config_applied) {
            /* Initialize the Wi-Fi driver only when credentials exist so an
             * unconfigured badge keeps its RAM for BLE/LVGL. */
            if (!init_wifi_driver()) {
                emit_state(BADGE_NET_ERROR);
                wait_ms(2000);
                continue;
            }
            configure_wifi(&applied);
            wifi_config_applied = true;
            attempt_started = xTaskGetTickCount();
            connect_sent = false;
        }

        if (!s_wifi_connected) {
            ip_reported = false;
            if (!s_wifi_started) {
                wait_ms(100);
                continue;
            }
            if (s_wifi_disconnect_pending) {
                bool auth_failure = is_auth_failure(s_disconnect_reason);

                s_wifi_disconnect_pending = false;
                connect_sent = false;
                waiting_retry = true;
                retry_after = xTaskGetTickCount() + pdMS_TO_TICKS(WIFI_RETRY_DELAY_MS);
                emit_state(auth_failure ? BADGE_NET_ERROR : BADGE_NET_CONNECTING);
                ESP_LOGW(TAG, "Wi-Fi disconnected (reason %u)",
                         (unsigned)s_disconnect_reason);
            }
            if (waiting_retry) {
                if ((int32_t)(retry_after - xTaskGetTickCount()) > 0) {
                    wait_ms(100);
                    continue;
                }
                if (badge_settings_generation() != applied_generation) {
                    continue;
                }
                waiting_retry = false;
                s_wifi_disconnect_pending = false;
                emit_state(BADGE_NET_CONNECTING);
                ESP_LOGI(TAG, "Wi-Fi reconnecting");
                esp_wifi_connect();
                connect_sent = true;
                attempt_started = xTaskGetTickCount();
                wait_ms(100);
                continue;
            }
            if (!connect_sent) {
                emit_state(BADGE_NET_CONNECTING);
                esp_wifi_connect();
                connect_sent = true;
                attempt_started = xTaskGetTickCount();
            } else if ((int32_t)(xTaskGetTickCount() - attempt_started) >
                       (int32_t)pdMS_TO_TICKS(WIFI_CONNECT_TIMEOUT_MS)) {
                esp_wifi_disconnect();
                waiting_retry = true;
                connect_sent = false;
                retry_after = xTaskGetTickCount() + pdMS_TO_TICKS(WIFI_RETRY_DELAY_MS);
                emit_state(BADGE_NET_CONNECTING);
            }
            wait_ms(100);
            continue;
        }

        /* Wi-Fi has an IP address. */
        if (!ip_reported) {
            ip_reported = true;
            failures = 0U;
            emit_state(BADGE_NET_CONNECTED);
        }
        if (applied.opencode_url[0] == '\0') {
            wait_ms(500U);
            continue;
        }

        {
            badge_snapshot_t snapshot;
            if (collect_snapshot(&applied, &snapshot)) {
                failures = 0U;
                emit_snapshot(&snapshot);
            } else {
                ++failures;
                ESP_LOGW(TAG, "OpenCode poll failed (%u/%u)", failures,
                         HTTP_FAILURE_LIMIT);
                if (failures >= HTTP_FAILURE_LIMIT) {
                    emit_state(BADGE_NET_ERROR);
                }
            }
        }
        {
            uint32_t interval_ms =
                (uint32_t)applied.interval_s * 1000U;
            uint32_t waited = 0U;
            while (waited < interval_ms) {
                uint32_t step = interval_ms - waited > 100U ? 100U : interval_ms - waited;
                wait_ms(step);
                waited += step;
                if (badge_settings_generation() != applied_generation ||
                    s_wifi_disconnect_pending || !s_wifi_connected) {
                    break;
                }
            }
        }
    }
}

esp_err_t badge_net_start(badge_net_event_cb_t callback, void *context)
{
    if (s_task != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    s_callback = callback;
    s_callback_context = context;
    if (xTaskCreate(net_task, "badge_net", NET_TASK_STACK, NULL, NET_TASK_PRIORITY,
                    &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void badge_net_apply_settings(void)
{
    net_notify_task();
}
