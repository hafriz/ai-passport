#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "badge_workcard.h"

#define BADGE_NUS_SERVICE_UUID16_FIRST 0x0001
#define BADGE_NUS_RX_UUID16_FIRST 0x0002
#define BADGE_NUS_TX_UUID16_FIRST 0x0003

/* FoloToy AI Passport "TRAECARD" service, advertised so the official app
 * classifies this badge as a Passport and can edit profile/avatar. */
#define BADGE_TC_SERVICE_UUID_BYTES                                                        \
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x52, 0x41, 0x43, 0x45, 0x41, \
        0x52, 0x54
#define BADGE_TC_COMMAND_UUID_BYTES                                                        \
    0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x52, 0x41, 0x43, 0x45, 0x41, \
        0x52, 0x54
#define BADGE_TC_NOTIFY_UUID_BYTES                                                         \
    0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x52, 0x41, 0x43, 0x45, 0x41, \
        0x52, 0x54
#define BADGE_TC_IDENTITY_UUID_BYTES                                                       \
    0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x52, 0x41, 0x43, 0x45, 0x41, \
        0x52, 0x54

#define BADGE_NUS_SERVICE_UUID_BYTES                                                       \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, \
        0x40, 0x6e
#define BADGE_NUS_RX_UUID_BYTES                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, \
        0x40, 0x6e
#define BADGE_NUS_TX_UUID_BYTES                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, \
        0x40, 0x6e

#define BADGE_BLE_TX_CHUNK_MAX 244U
#define BADGE_BLE_DELETE_MAX_ATTEMPTS 5U

typedef enum {
    BADGE_BLE_EVENT_CONNECTED,
    BADGE_BLE_EVENT_DISCONNECTED,
    BADGE_BLE_EVENT_PASSKEY,
    BADGE_BLE_EVENT_ENCRYPTION,
    BADGE_BLE_EVENT_RX_LINE,
    BADGE_BLE_EVENT_BOND_DELETE_RESULT,
    BADGE_BLE_EVENT_TC_CONFIG,
    BADGE_BLE_EVENT_TC_IMAGE,
    BADGE_BLE_EVENT_TC_ALBUM,
    BADGE_BLE_EVENT_TC_STATUS,
} badge_ble_event_type_t;

typedef struct {
    badge_ble_event_type_t type;
    union {
        struct {
            uint16_t conn_handle;
            uint32_t connection_generation;
        } connected;
        struct {
            int reason;
            uint32_t connection_generation;
        } disconnected;
        struct {
            uint32_t value;
            uint32_t connection_generation;
        } passkey;
        struct {
            bool encrypted;
            bool authenticated;
            bool bonded;
            bool secure; /* Derived MITM + bonding + full-length SC key check. */
            int status;
            uint32_t connection_generation;
        } encryption;
        struct {
            const char *data;
            size_t length;
            uint32_t connection_generation;
        } rx_line;
        struct {
            int status;
            bool success;
        } bond_delete_result;
        struct {
            uint8_t type;
            uint8_t payload[BADGE_TC_MAX_PAYLOAD];
            size_t length;
            uint32_t connection_generation;
        } tc_config;
        struct {
            const uint8_t *data;
            size_t length;
            uint8_t type;
            uint32_t connection_generation;
        } tc_image;
        struct {
            uint8_t type;
            uint8_t status;
            uint32_t connection_generation;
        } tc_status;
        struct {
            uint8_t type;
            uint8_t status;
            uint32_t connection_generation;
        } tc_album;
    } data;
} badge_ble_event_t;

/* Callbacks run on the NimBLE host task. The event and RX line storage remain
 * valid only until the callback returns; consumers should copy or queue them. */
typedef void (*badge_ble_event_cb_t)(const badge_ble_event_t *event, void *context);

typedef struct {
    badge_ble_event_cb_t event_cb;
    void *event_context;
} badge_ble_config_t;

size_t badge_ble_tx_fragment_size(uint16_t mtu);
bool badge_ble_link_is_secure(bool encrypted, bool authenticated, bool bonded, uint8_t key_size);
bool badge_ble_tx_generation_matches(bool start_requested, bool secure, bool notify_subscribed,
                                     bool has_connection, uint32_t expected_generation,
                                     uint32_t current_generation,
                                     uint32_t subscription_generation);
bool badge_ble_transport_available(bool start_requested, bool stop_pending);
bool badge_ble_termination_failure_matches(uint16_t failed_conn_handle,
                                           uint16_t rejecting_conn_handle,
                                           uint16_t active_conn_handle,
                                           uint16_t stopping_conn_handle,
                                           bool delete_bonds_pending);
bool badge_ble_should_protect_cccd_read(uint16_t uuid16, bool write_encrypted);
bool badge_ble_should_advertise(bool start_requested, bool host_synced,
                                bool delete_bonds_pending, bool has_physical_link);
uint32_t badge_ble_retry_delay_ms(unsigned int attempt);
bool badge_ble_adv_epoch_allows_start(uint32_t snapshot_epoch, uint32_t current_epoch,
                                      bool start_requested, bool host_synced,
                                      bool delete_bonds_pending, bool has_physical_link);
bool badge_ble_delete_request_is_new(bool delete_bonds_pending, bool final_reported);
bool badge_ble_delete_request_resets_attempts(bool delete_bonds_pending, bool final_reported);

esp_err_t badge_ble_init(const badge_ble_config_t *config);
esp_err_t badge_ble_start(void);
esp_err_t badge_ble_stop(void);
esp_err_t badge_ble_send(const char *data, size_t length);
esp_err_t badge_ble_send_for_generation(const char *data, size_t length,
                                        uint32_t expected_generation);
/* Sends a two-byte TRAECARD reply ([type][status]) on the NOTIFY
 * characteristic of the link identified by expected_generation. */
esp_err_t badge_ble_workcard_reply(uint32_t expected_generation, uint8_t type, uint8_t status);
bool badge_ble_is_generation_secure(uint32_t expected_generation);
bool badge_ble_is_connected(void);
bool badge_ble_is_encrypted(void);
/* ESP_OK means the asynchronous deletion request was accepted. A
 * BADGE_BLE_EVENT_BOND_DELETE_RESULT reports verified success or retry
 * exhaustion. Advertising remains suppressed after failure and until a later
 * explicit request verifies that every stored bond has been deleted. */
esp_err_t badge_ble_delete_bonds(void);
