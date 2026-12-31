// OpenCode Badge application entry point.
//
// A small BLE companion that mirrors OpenCode host state: overall companion
// mood, recent sessions, and pending permission/question alerts. Buttons and
// BLE callbacks only enqueue events; one application task owns the state
// machine, backlight policy, BLE replies, and LVGL updates.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "lvgl.h"

#include "badge_ai.h"
#include "badge_album.h"
#include "badge_ble.h"
#include "badge_net.h"
#include "badge_png.h"
#include "badge_prefs.h"
#include "badge_profile.h"
#include "badge_protocol.h"
#include "badge_settings.h"
#include "badge_sound.h"
#include "badge_state.h"
#include "badge_ui.h"
#include "badge_workcard.h"

#define BADGE_CONTROL_QUEUE_DEPTH 6U
#define BADGE_APP_TASK_STACK 12288U
#define BADGE_APP_TASK_PRIORITY 5U
#define BADGE_LOOP_TICK_MS 100U
#define BADGE_UI_TICK_MS 250U
#define BADGE_BATTERY_SAMPLE_MS 10000ULL

static const char *const TAG = "opencode_badge";

typedef enum {
    CONTROL_KEY,
    CONTROL_BLE_READY,
    CONTROL_BLE_CONNECTED,
    CONTROL_BLE_DISCONNECTED,
    CONTROL_BLE_PASSKEY,
    CONTROL_BLE_SECURE,
    CONTROL_BLE_UNSECURE,
    CONTROL_SNAPSHOT,
    CONTROL_AI,
    CONTROL_TC_CONFIG,
    CONTROL_TC_IMAGE,
    CONTROL_TC_ALBUM,
    CONTROL_TC_STATUS,
    CONTROL_BLE_CONFIG,
    CONTROL_NET_EVENT,
} control_type_t;

typedef struct {
    control_type_t type;
    union {
        struct {
            bsp_btn_t btn;
            bsp_btn_ev_t event;
        } key;
        bool ble_ready;
        uint32_t passkey;
        badge_snapshot_t snapshot;
        struct {
            uint8_t type;
            uint8_t payload[BADGE_TC_MAX_PAYLOAD];
            size_t length;
            uint32_t generation;
        } tc_config;
        struct {
            const uint8_t *data;
            size_t length;
            uint8_t type;
            uint32_t generation;
        } tc_image;
        struct {
            uint8_t type;
            uint8_t status;
            uint32_t generation;
        } tc_status;
        struct {
            uint8_t type;
            uint8_t status;
            uint32_t generation;
        } tc_album;
        badge_netcfg_t netcfg;
        struct {
            uint8_t state;
            bool has_snapshot;
            badge_snapshot_t snapshot;
        } net;
    } data;
} control_event_t;

static QueueHandle_t s_control_queue;
static TaskHandle_t s_app_task;
static char s_device_name[BADGE_DEVICE_NAME_MAX];

static uint64_t badge_now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000ULL;
}

static void badge_default_name(void)
{
    uint8_t mac[6];

    if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK) {
        (void)snprintf(s_device_name, sizeof(s_device_name), "OpenCode-%02X%02X%02X",
                       mac[3], mac[4], mac[5]);
    } else {
        (void)snprintf(s_device_name, sizeof(s_device_name), "OpenCode-Badge");
    }
}

static void enqueue_control(const control_event_t *event)
{
    if (s_control_queue != NULL) {
        (void)xQueueSend(s_control_queue, event, 0);
    }
}

static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user)
{
    control_event_t control;

    (void)user;
    if (ev != BSP_BTN_CLICK && !(ev == BSP_BTN_LONG && btn == BSP_BTN_OK)) {
        return;
    }
    memset(&control, 0, sizeof(control));
    control.type = CONTROL_KEY;
    control.data.key.btn = btn;
    control.data.key.event = ev;
    enqueue_control(&control);
}

static void on_ble_event(const badge_ble_event_t *event, void *context)
{
    control_event_t control;

    (void)context;
    if (event == NULL) {
        return;
    }
    memset(&control, 0, sizeof(control));
    switch (event->type) {
    case BADGE_BLE_EVENT_CONNECTED:
        control.type = CONTROL_BLE_CONNECTED;
        break;
    case BADGE_BLE_EVENT_DISCONNECTED:
        control.type = CONTROL_BLE_DISCONNECTED;
        break;
    case BADGE_BLE_EVENT_PASSKEY:
        control.type = CONTROL_BLE_PASSKEY;
        control.data.passkey = event->data.passkey.value;
        break;
    case BADGE_BLE_EVENT_ENCRYPTION:
        control.type = event->data.encryption.secure ? CONTROL_BLE_SECURE : CONTROL_BLE_UNSECURE;
        break;
    case BADGE_BLE_EVENT_RX_LINE:
        if (event->data.rx_line.data == NULL || event->data.rx_line.length == 0U) {
            return;
        }
        if (badge_protocol_parse_snapshot(event->data.rx_line.data,
                                          event->data.rx_line.length,
                                          &control.data.snapshot)) {
            control.type = CONTROL_SNAPSHOT;
        } else if (badge_protocol_parse_config(event->data.rx_line.data,
                                                event->data.rx_line.length,
                                                &control.data.netcfg)) {
            control.type = CONTROL_BLE_CONFIG;
        } else if (badge_ai_handle_line(event->data.rx_line.data,
                                        event->data.rx_line.length)) {
            control.type = CONTROL_AI;
        } else {
            return;
        }
        break;
    case BADGE_BLE_EVENT_TC_CONFIG:
        control.type = CONTROL_TC_CONFIG;
        control.data.tc_config.type = event->data.tc_config.type;
        control.data.tc_config.length = event->data.tc_config.length;
        control.data.tc_config.generation = event->data.tc_config.connection_generation;
        memcpy(control.data.tc_config.payload, event->data.tc_config.payload,
               event->data.tc_config.length);
        break;
    case BADGE_BLE_EVENT_TC_IMAGE:
        control.type = CONTROL_TC_IMAGE;
        control.data.tc_image.data = event->data.tc_image.data;
        control.data.tc_image.length = event->data.tc_image.length;
        control.data.tc_image.type = event->data.tc_image.type;
        control.data.tc_image.generation = event->data.tc_image.connection_generation;
        break;
    case BADGE_BLE_EVENT_TC_ALBUM:
        control.type = CONTROL_TC_ALBUM;
        control.data.tc_album.type = event->data.tc_album.type;
        control.data.tc_album.status = event->data.tc_album.status;
        control.data.tc_album.generation = event->data.tc_album.connection_generation;
        break;
    case BADGE_BLE_EVENT_TC_STATUS:
        control.type = CONTROL_TC_STATUS;
        control.data.tc_status.type = event->data.tc_status.type;
        control.data.tc_status.status = event->data.tc_status.status;
        control.data.tc_status.generation = event->data.tc_status.connection_generation;
        break;
    case BADGE_BLE_EVENT_BOND_DELETE_RESULT:
    default:
        return;
    }
    enqueue_control(&control);
}

static void on_net_event(void *context, uint8_t state, const badge_snapshot_t *snapshot)
{
    control_event_t control;

    (void)context;
    memset(&control, 0, sizeof(control));
    control.type = CONTROL_NET_EVENT;
    control.data.net.state = state;
    control.data.net.has_snapshot = snapshot != NULL;
    if (snapshot != NULL) {
        control.data.net.snapshot = *snapshot;
    }
    enqueue_control(&control);
}

static void apply_state_event(badge_state_t *state, const badge_event_t *event, uint64_t now_ms)
{
    badge_action_t action;
    char line[256];

    memset(&action, 0, sizeof(action));
    badge_state_apply(state, event, now_ms, &action);

    if (action.update_backlight) {
        bsp_display_backlight(action.backlight);
    }
    if (action.send_hello) {
        size_t length = badge_protocol_format_hello(line, sizeof(line), s_device_name,
                                                     BADGE_FW_VERSION);
        if (length > 0U) {
            esp_err_t err = badge_ble_send(line, length);
            if (err != ESP_OK) {
                ESP_LOGD(TAG, "hello not sent: %s", esp_err_to_name(err));
            }
        }
    }
    if (action.send_ack) {
        size_t length = badge_protocol_format_ack(line, sizeof(line), action.ack_seq);
        if (length > 0U) {
            esp_err_t err = badge_ble_send(line, length);
            if (err != ESP_OK) {
                ESP_LOGD(TAG, "ack not sent: %s", esp_err_to_name(err));
            }
        }
    }
    if (action.send_refresh) {
        size_t length = badge_protocol_format_refresh(line, sizeof(line));
        if (length > 0U) {
            esp_err_t err = badge_ble_send(line, length);
            if (err != ESP_OK) {
                ESP_LOGD(TAG, "refresh not sent: %s", esp_err_to_name(err));
            }
        }
    }
    if (action.update_audio) {
        badge_sound_set(action.audio_mode, action.audio_track);
    }
    badge_prefs_set_brightness_level(state->brightness_level);
}

static void render_ui(const badge_state_t *state, const badge_battery_input_t *battery,
                      uint64_t now_ms)
{
    badge_view_t view;

    if (!bsp_lvgl_lock(1000)) {
        return;
    }
    badge_state_view(state, now_ms, battery, &view);
    view.avatar_pixels = badge_profile_avatar_pixels();
    view.avatar_present = badge_profile_avatar_present();
    view.avatar_revision = badge_profile_avatar_revision();
    view.album_present = badge_album_available();
    view.album_revision = badge_album_revision();
    badge_ui_refresh(&view, (uint32_t)(now_ms / BADGE_UI_TICK_MS));
    bsp_lvgl_unlock();
}

static void queue_profile_event(badge_state_t *state, uint64_t now_ms)
{
    badge_event_t event;

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_PROFILE;
    event.data.profile = *badge_profile_text();
    apply_state_event(state, &event, now_ms);
}

static void app_task(void *arg)
{
    badge_state_t state;
    badge_battery_input_t battery = { .available = false, .percent = 0U };
    uint64_t now_ms = badge_now_ms();
    uint64_t next_tick_ms = now_ms;
    uint64_t next_ui_ms = now_ms;
    uint64_t next_battery_ms = now_ms + BADGE_BATTERY_SAMPLE_MS;
    bool battery_supported = bsp_battery_soc() >= 0;

    (void)arg;
    badge_state_init(&state, now_ms);
    badge_state_set_brightness_level(&state, badge_prefs_brightness_level());
    badge_state_set_sleep_min(&state, badge_profile_sleep_min());
    badge_state_set_clock(&state, badge_profile_epoch(), now_ms);
    {
        badge_event_t profile;

        memset(&profile, 0, sizeof(profile));
        profile.type = BADGE_EVENT_PROFILE;
        profile.data.profile = *badge_profile_text();
        badge_state_apply(&state, &profile, now_ms, NULL);
    }

    if (bsp_lvgl_lock(1000)) {
        ESP_LOGI(TAG, "heap before UI init: %u bytes",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
        if (!badge_ui_init()) {
            ESP_LOGE(TAG, "UI init failed, heap left: %u bytes",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
        } else {
            ESP_LOGI(TAG, "UI ready, heap left: %u bytes",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
        }
        bsp_lvgl_unlock();
    }
    render_ui(&state, &battery, now_ms);

    for (;;) {
        control_event_t control;
        bool received = xQueueReceive(s_control_queue, &control,
                                      pdMS_TO_TICKS(BADGE_LOOP_TICK_MS)) == pdTRUE;
        bool dirty = false;

        now_ms = badge_now_ms();

        if (received) {
            badge_event_t event;
            memset(&event, 0, sizeof(event));

            switch (control.type) {
            case CONTROL_KEY:
                if (control.data.key.event == BSP_BTN_LONG && control.data.key.btn == BSP_BTN_OK) {
                    event.type = BADGE_EVENT_KEY_OK_LONG;
                } else if (control.data.key.btn == BSP_BTN_UP) {
                    event.type = BADGE_EVENT_KEY_UP;
                } else if (control.data.key.btn == BSP_BTN_DOWN) {
                    event.type = BADGE_EVENT_KEY_DOWN;
                } else {
                    event.type = BADGE_EVENT_KEY_OK;
                }
                break;
            case CONTROL_BLE_READY:
                badge_state_set_ble_ready(&state, control.data.ble_ready);
                dirty = true;
                break;
            case CONTROL_BLE_CONNECTED:
                event.type = BADGE_EVENT_BLE_CONNECTED;
                break;
            case CONTROL_BLE_DISCONNECTED:
                event.type = BADGE_EVENT_BLE_DISCONNECTED;
                break;
            case CONTROL_BLE_PASSKEY:
                event.type = BADGE_EVENT_BLE_PASSKEY;
                event.data.passkey = control.data.passkey;
                break;
            case CONTROL_BLE_SECURE:
                event.type = BADGE_EVENT_BLE_SECURE;
                break;
            case CONTROL_BLE_UNSECURE:
                event.type = BADGE_EVENT_BLE_UNSECURE;
                break;
            case CONTROL_SNAPSHOT:
                event.type = BADGE_EVENT_SNAPSHOT;
                event.data.snapshot = control.data.snapshot;
                break;
            case CONTROL_AI: {
                badge_event_t ai_event;

                badge_state_set_ai_pages(&state, badge_ai_page_count());
                memset(&ai_event, 0, sizeof(ai_event));
                ai_event.type = BADGE_EVENT_AI;
                apply_state_event(&state, &ai_event, now_ms);
                dirty = true;
                break;
            }
            case CONTROL_TC_CONFIG: {
                badge_tc_config_t config;
                uint8_t status = badge_tc_parse_config(control.data.tc_config.payload,
                                                       control.data.tc_config.length, &config);
                if (status == BADGE_TC_STATUS_DONE &&
                    badge_tc_config_has_changes(&config)) {
                    status = badge_profile_apply_config(&config);
                    if (status == BADGE_TC_STATUS_DONE) {
                        badge_state_set_sleep_min(&state, badge_profile_sleep_min());
                        if (config.has_time) {
                            badge_state_set_clock(&state, config.time_epoch, now_ms);
                        }
                        queue_profile_event(&state, now_ms);
                        dirty = true;
                    }
                }
                if (badge_ble_workcard_reply(control.data.tc_config.generation,
                                             control.data.tc_config.type,
                                             status) != ESP_OK) {
                    ESP_LOGD(TAG, "workcard config reply not sent");
                }
                break;
            }
            case CONTROL_TC_IMAGE: {
                uint8_t status;
                if (control.data.tc_image.length !=
                    BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE * sizeof(uint16_t)) {
                    status = BADGE_TC_STATUS_DECODE;
                } else {
                    status = badge_profile_apply_avatar(
                        (const uint16_t *)control.data.tc_image.data);
                }
                if (status == BADGE_TC_STATUS_DONE) {
                    queue_profile_event(&state, now_ms);
                    dirty = true;
                } else {
                    badge_profile_avatar_reload();
                }
                if (badge_ble_workcard_reply(control.data.tc_image.generation,
                                             control.data.tc_image.type,
                                             status) != ESP_OK) {
                    ESP_LOGD(TAG, "workcard image reply not sent");
                }
                break;
            }
            case CONTROL_TC_ALBUM: {
                uint8_t status = control.data.tc_album.status;

                if (status == BADGE_TC_STATUS_DONE) {
                    if (bsp_lvgl_lock(1000)) {
                        status = badge_album_commit();
                        bsp_lvgl_unlock();
                    } else {
                        status = BADGE_TC_STATUS_BUSY;
                    }
                    if (status == BADGE_TC_STATUS_DONE) {
                        badge_event_t album_event;

                        memset(&album_event, 0, sizeof(album_event));
                        album_event.type = BADGE_EVENT_ALBUM;
                        apply_state_event(&state, &album_event, now_ms);
                        dirty = true;
                    } else {
                        badge_album_abort_stream();
                    }
                } else {
                    badge_album_abort_stream();
                }
                if (badge_ble_workcard_reply(control.data.tc_album.generation,
                                             control.data.tc_album.type,
                                             status) != ESP_OK) {
                    ESP_LOGD(TAG, "workcard album reply not sent");
                }
                break;
            }
            case CONTROL_TC_STATUS:
                if (badge_ble_workcard_reply(control.data.tc_status.generation,
                                             control.data.tc_status.type,
                                             control.data.tc_status.status) != ESP_OK) {
                    ESP_LOGD(TAG, "workcard status reply not sent");
                }
                break;
            case CONTROL_BLE_CONFIG: {
                badge_settings_result_t result = badge_settings_apply(&control.data.netcfg);
                const char *error = NULL;
                char ack[128];
                size_t length;

                if (result == BADGE_SETTINGS_INVALID) {
                    error = "invalid config";
                } else if (result == BADGE_SETTINGS_STORAGE) {
                    error = "storage error";
                }
                length = badge_protocol_format_config_ack(ack, sizeof(ack),
                                                          result == BADGE_SETTINGS_OK, error);
                if (length > 0U && badge_ble_send(ack, length) != ESP_OK) {
                    ESP_LOGD(TAG, "config ack not sent");
                }
                if (result == BADGE_SETTINGS_OK) {
                    badge_net_apply_settings();
                }
                break;
            }
            case CONTROL_NET_EVENT: {
                badge_event_t net_event;
                badge_event_t snapshot_event;

                memset(&net_event, 0, sizeof(net_event));
                net_event.type = BADGE_EVENT_NET_STATE;
                net_event.data.net_state = control.data.net.state;
                apply_state_event(&state, &net_event, now_ms);
                if (control.data.net.has_snapshot) {
                    memset(&snapshot_event, 0, sizeof(snapshot_event));
                    snapshot_event.type = BADGE_EVENT_SNAPSHOT_LOCAL;
                    snapshot_event.data.snapshot = control.data.net.snapshot;
                    apply_state_event(&state, &snapshot_event, now_ms);
                }
                dirty = true;
                break;
            }
            default:
                break;
            }
            if (event.type != BADGE_EVENT_TICK) {
                /* Use the explicit event type even when it is zero (none here). */
                apply_state_event(&state, &event, now_ms);
                dirty = true;
            }
        }

        if (now_ms >= next_tick_ms) {
            badge_event_t tick;
            memset(&tick, 0, sizeof(tick));
            tick.type = BADGE_EVENT_TICK;
            apply_state_event(&state, &tick, now_ms);
            next_tick_ms = now_ms + BADGE_LOOP_TICK_MS;
            dirty = true;
        }

        if (battery_supported && now_ms >= next_battery_ms) {
            int soc = bsp_battery_soc();
            if (soc >= 0 && soc <= 100) {
                battery.available = true;
                battery.percent = (uint8_t)soc;
            } else {
                battery.available = false;
                battery.percent = 0U;
            }
            next_battery_ms = now_ms + BADGE_BATTERY_SAMPLE_MS;
            dirty = true;
        }

        if (dirty || now_ms >= next_ui_ms) {
            render_ui(&state, &battery, now_ms);
            next_ui_ms = now_ms + BADGE_UI_TICK_MS;
        }
    }
}

static esp_err_t init_nvs(void)
{
    esp_err_t err = nvs_flash_init();

    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

void app_main(void)
{
    esp_err_t err;

    ESP_LOGI(TAG, "OpenCode Badge %s starting", BADGE_FW_VERSION);
    badge_default_name();

    err = init_nvs();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(err));
        return;
    }
    badge_profile_init();
    badge_settings_init();
    badge_prefs_init();
    badge_album_init();
    badge_ai_init();

    (void)bsp_i2c_init();
    if (bsp_display_init() != ESP_OK || bsp_lvgl_init() == NULL) {
        ESP_LOGE(TAG, "display/LVGL init failed");
        return;
    }
    bsp_display_backlight(badge_brightness_percent(badge_prefs_brightness_level()));

    if (bsp_battery_init() != ESP_OK) {
        ESP_LOGW(TAG, "battery gauge not detected; hiding battery indicator");
    }

    s_control_queue = xQueueCreate(BADGE_CONTROL_QUEUE_DEPTH, sizeof(control_event_t));
    if (s_control_queue == NULL) {
        ESP_LOGE(TAG, "control queue allocation failed");
        return;
    }
    if (xTaskCreate(app_task, "badge_app", BADGE_APP_TASK_STACK, NULL,
                    BADGE_APP_TASK_PRIORITY, &s_app_task) != pdPASS) {
        ESP_LOGE(TAG, "app task creation failed");
        vQueueDelete(s_control_queue);
        s_control_queue = NULL;
        return;
    }

    err = bsp_button_init(on_key, NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "buttons unavailable: %s", esp_err_to_name(err));
    }

    {
        const badge_ble_config_t config = {
            .event_cb = on_ble_event,
            .event_context = NULL,
        };
        control_event_t ready;

        memset(&ready, 0, sizeof(ready));
        ready.type = CONTROL_BLE_READY;
        err = badge_ble_init(&config);
        if (err == ESP_OK) {
            err = badge_ble_start();
        }
        ready.data.ble_ready = err == ESP_OK;
        enqueue_control(&ready);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "BLE init/start failed: %s", esp_err_to_name(err));
        }
    }

    err = badge_net_start(on_net_event, NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi/OpenCode task unavailable: %s", esp_err_to_name(err));
    }

    ESP_LOGI(TAG, "ready: device=%s", s_device_name);
}
