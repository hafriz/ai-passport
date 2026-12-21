#include "badge_ble.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef BADGE_BLE_HOST_TEST
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_att.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_mbuf.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/ble.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_npl_os.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "badge_album.h"
#include "badge_line.h"
#include "badge_png.h"
#include "badge_profile.h"
#include "badge_ble_store.h"
#include "badge_ble_lifecycle.h"
#endif

size_t badge_ble_tx_fragment_size(uint16_t mtu)
{
    size_t payload_size;

    if (mtu <= 3U) {
        return 0;
    }

    payload_size = (size_t)mtu - 3U;
    return payload_size < BADGE_BLE_TX_CHUNK_MAX ? payload_size : BADGE_BLE_TX_CHUNK_MAX;
}

bool badge_ble_link_is_secure(bool encrypted, bool authenticated, bool bonded, uint8_t key_size)
{
    return encrypted && authenticated && bonded && key_size == 16U;
}

bool badge_ble_tx_generation_matches(bool start_requested, bool secure, bool notify_subscribed,
                                     bool has_connection, uint32_t expected_generation,
                                     uint32_t current_generation,
                                     uint32_t subscription_generation)
{
    return start_requested && secure && notify_subscribed && has_connection &&
           expected_generation == current_generation &&
           subscription_generation == current_generation;
}

bool badge_ble_transport_available(bool start_requested, bool stop_pending)
{
    return start_requested && !stop_pending;
}

bool badge_ble_termination_failure_matches(uint16_t failed_conn_handle,
                                           uint16_t rejecting_conn_handle,
                                           uint16_t active_conn_handle,
                                           uint16_t stopping_conn_handle,
                                           bool delete_bonds_pending)
{
    return failed_conn_handle == rejecting_conn_handle ||
           failed_conn_handle == stopping_conn_handle ||
           (delete_bonds_pending && failed_conn_handle == active_conn_handle);
}

bool badge_ble_should_protect_cccd_read(uint16_t uuid16, bool write_encrypted)
{
    return uuid16 == 0x2902U && write_encrypted;
}

bool badge_ble_should_advertise(bool start_requested, bool host_synced,
                                bool delete_bonds_pending, bool has_physical_link)
{
    return start_requested && host_synced && !delete_bonds_pending && !has_physical_link;
}

uint32_t badge_ble_retry_delay_ms(unsigned int attempt)
{
    uint32_t delay_ms = 250U;

    while (attempt > 0U && delay_ms < 4000U) {
        delay_ms *= 2U;
        --attempt;
    }
    return delay_ms > 4000U ? 4000U : delay_ms;
}

bool badge_ble_adv_epoch_allows_start(uint32_t snapshot_epoch, uint32_t current_epoch,
                                      bool start_requested, bool host_synced,
                                      bool delete_bonds_pending, bool has_physical_link)
{
    return snapshot_epoch == current_epoch &&
           badge_ble_should_advertise(start_requested, host_synced,
                                      delete_bonds_pending, has_physical_link);
}

bool badge_ble_delete_request_is_new(bool delete_bonds_pending, bool final_reported)
{
    (void)final_reported;
    return !delete_bonds_pending;
}

bool badge_ble_delete_request_resets_attempts(bool delete_bonds_pending, bool final_reported)
{
    return !delete_bonds_pending || final_reported;
}

#ifndef BADGE_BLE_HOST_TEST

#define BADGE_BLE_DEVICE_NAME_SIZE 24U

typedef struct {
    SemaphoreHandle_t mutex;
    badge_ble_event_cb_t event_cb;
    void *event_context;
    badge_line_buffer_t rx;
    uint32_t connection_generation;
    uint32_t advertising_epoch;
    uint16_t conn_handle;
    uint16_t rejecting_conn_handle;
    uint16_t stopping_conn_handle;
    bool initialized;
    bool host_running;
    bool host_synced;
    bool start_requested;
    bool stop_pending;
    bool encrypted;
    bool secure;
    bool notify_subscribed;
    uint32_t subscription_generation;
    bool tc_notify_subscribed;
    bool tc_pending_reply;
    bool delete_bonds_pending;
    bool reset_scheduled;
    bool delete_final_reported;
    uint8_t delete_attempts;
    uint8_t adv_retry_attempts;
    int delete_bonds_result;
    int termination_failure_reason;
    ble_addr_t delete_peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS) * 2U];
    struct ble_store_value_sec delete_peer_secs[MYNEWT_VAL(BLE_STORE_MAX_BONDS) * 2U];
    bool delete_peer_sec_present[MYNEWT_VAL(BLE_STORE_MAX_BONDS) * 2U];
    size_t delete_peer_count;
    struct ble_store_value_local_irk delete_local_irk;
    bool delete_snapshot_ready;
    bool init_rollback_blocked;
} badge_ble_state_t;

static const char *const s_tag = "badge_ble";
static badge_ble_state_t s_ble = {
    .conn_handle = BLE_HS_CONN_HANDLE_NONE,
    .rejecting_conn_handle = BLE_HS_CONN_HANDLE_NONE,
    .stopping_conn_handle = BLE_HS_CONN_HANDLE_NONE,
};
static char s_device_name[BADGE_BLE_DEVICE_NAME_SIZE];
static uint8_t s_tx_scratch[BADGE_BLE_TX_CHUNK_MAX];
static uint16_t s_tx_value_handle;
static uint16_t s_tc_notify_value_handle;
static uint8_t s_own_addr_type;
static badge_tc_frame_parser_t s_tc_parser;
static badge_tc_image_stream_t s_tc_image_stream;
static badge_png_stream_t s_tc_png_stream;
typedef enum {
    BADGE_TC_IMAGE_UNKNOWN = 0,
    BADGE_TC_IMAGE_PNG_AVATAR,
    BADGE_TC_IMAGE_JPEG_ALBUM,
} badge_tc_image_kind_t;
static badge_tc_image_kind_t s_tc_image_kind;
static uint8_t s_tc_image_probe[4];
static size_t s_tc_image_probe_len;
static uint8_t s_tc_identity[BADGE_TC_IDENTITY_LENGTH];
static struct ble_npl_event s_delete_bonds_event;
static struct ble_npl_event s_termination_recovery_event;
static struct ble_npl_event s_adv_reconcile_event;
static struct ble_npl_callout s_bond_retry_callout;
static struct ble_npl_callout s_adv_retry_callout;

static const ble_uuid128_t s_nus_service_uuid = BLE_UUID128_INIT(BADGE_NUS_SERVICE_UUID_BYTES);
static const ble_uuid128_t s_nus_rx_uuid = BLE_UUID128_INIT(BADGE_NUS_RX_UUID_BYTES);
static const ble_uuid128_t s_nus_tx_uuid = BLE_UUID128_INIT(BADGE_NUS_TX_UUID_BYTES);
static const ble_uuid128_t s_tc_service_uuid = BLE_UUID128_INIT(BADGE_TC_SERVICE_UUID_BYTES);
static const ble_uuid128_t s_tc_command_uuid = BLE_UUID128_INIT(BADGE_TC_COMMAND_UUID_BYTES);
static const ble_uuid128_t s_tc_notify_uuid = BLE_UUID128_INIT(BADGE_TC_NOTIFY_UUID_BYTES);
static const ble_uuid128_t s_tc_identity_uuid = BLE_UUID128_INIT(BADGE_TC_IDENTITY_UUID_BYTES);

enum {
    BADGE_TC_CHAR_COMMAND = 1,
    BADGE_TC_CHAR_NOTIFY,
    BADGE_TC_CHAR_IDENTITY,
};

static int badge_gap_event(struct ble_gap_event *event, void *context);
static int badge_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                             struct ble_gatt_access_ctxt *context, void *arg);
static int badge_tc_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *context, void *arg);
static void badge_emit(const badge_ble_event_t *event);
static int badge_reconcile_advertising(void);

static void badge_schedule_bond_work(void)
{
    if (!ble_npl_event_is_queued(&s_delete_bonds_event)) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_delete_bonds_event);
    }
}

static void badge_schedule_adv_work(void)
{
    if (!ble_npl_event_is_queued(&s_adv_reconcile_event)) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_adv_reconcile_event);
    }
}

static void badge_emit_bond_delete_result(int status, bool success)
{
    const badge_ble_event_t result_event = {
        .type = BADGE_BLE_EVENT_BOND_DELETE_RESULT,
        .data.bond_delete_result = {
            .status = status,
            .success = success,
        },
    };

    badge_emit(&result_event);
}

static void badge_schedule_bond_retry(int status)
{
    ble_npl_time_t ticks;
    bool final_failure = false;
    unsigned int attempt;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (!s_ble.delete_bonds_pending) {
        xSemaphoreGive(s_ble.mutex);
        return;
    }
    s_ble.delete_bonds_result = status;
    if (s_ble.delete_attempts < UINT8_MAX) {
        ++s_ble.delete_attempts;
    }
    attempt = s_ble.delete_attempts;
    if (attempt >= BADGE_BLE_DELETE_MAX_ATTEMPTS && !s_ble.delete_final_reported) {
        s_ble.delete_final_reported = true;
        final_failure = true;
    }
    xSemaphoreGive(s_ble.mutex);

    if (final_failure) {
        badge_emit_bond_delete_result(status, false);
        return;
    }
    if (attempt >= BADGE_BLE_DELETE_MAX_ATTEMPTS ||
        ble_npl_time_ms_to_ticks(badge_ble_retry_delay_ms(attempt - 1U), &ticks) != 0 ||
        ble_npl_callout_reset(&s_bond_retry_callout, ticks) != BLE_NPL_OK) {
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        if (!s_ble.delete_final_reported) {
            s_ble.delete_final_reported = true;
            final_failure = true;
        }
        xSemaphoreGive(s_ble.mutex);
        if (final_failure) {
            badge_emit_bond_delete_result(status, false);
        }
    }
}

static void badge_recover_termination(struct ble_npl_event *event)
{
    bool schedule_reset = false;
    int reason;

    (void)event;
    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (!s_ble.reset_scheduled &&
        (s_ble.rejecting_conn_handle != BLE_HS_CONN_HANDLE_NONE ||
         s_ble.stopping_conn_handle != BLE_HS_CONN_HANDLE_NONE ||
         (s_ble.delete_bonds_pending && s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE))) {
        s_ble.reset_scheduled = true;
        schedule_reset = true;
    }
    reason = s_ble.termination_failure_reason;
    xSemaphoreGive(s_ble.mutex);

    if (schedule_reset) {
        ble_hs_sched_reset(reason);
    }
}

static void badge_schedule_termination_recovery(int reason)
{
    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    s_ble.termination_failure_reason = reason;
    xSemaphoreGive(s_ble.mutex);

    if (!ble_npl_event_is_queued(&s_termination_recovery_event)) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_termination_recovery_event);
    }
}

static const struct ble_gatt_svc_def s_gatt_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_nus_service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_nus_rx_uuid.u,
                .access_cb = badge_gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP |
                         BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_nus_tx_uuid.u,
                .access_cb = badge_gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                         BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC,
                .val_handle = &s_tx_value_handle,
            },
            {0},
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_tc_service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            /* The official AI Passport app connects and edits without a pairing
             * flow, so the TRAECARD characteristics stay available on the single
             * active link. Host-bridge NUS traffic keeps its MITM protection. */
            {
                .uuid = &s_tc_command_uuid.u,
                .access_cb = badge_tc_gatt_access,
                .arg = (void *)(uintptr_t)BADGE_TC_CHAR_COMMAND,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_tc_notify_uuid.u,
                .access_cb = badge_tc_gatt_access,
                .arg = (void *)(uintptr_t)BADGE_TC_CHAR_NOTIFY,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_tc_notify_value_handle,
            },
            {
                .uuid = &s_tc_identity_uuid.u,
                .access_cb = badge_tc_gatt_access,
                .arg = (void *)(uintptr_t)BADGE_TC_CHAR_IDENTITY,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {0},
        },
    },
    {0},
};

/* ESP-IDF's NimBLE examples use this store initializer, but its public header
 * only exposes the read/write/delete hooks. */
void ble_store_config_init(void);

typedef int badge_att_svr_access_fn_t(uint16_t conn_handle, uint16_t attr_handle,
                                      uint8_t att_op, uint16_t offset,
                                      struct os_mbuf **om, void *arg);

int __real_ble_att_svr_register(const ble_uuid_t *uuid, uint8_t flags, uint8_t min_key_size,
                                uint16_t *handle_id, badge_att_svr_access_fn_t *cb,
                                void *cb_arg);

int __wrap_ble_att_svr_register(const ble_uuid_t *uuid, uint8_t flags, uint8_t min_key_size,
                                uint16_t *handle_id, badge_att_svr_access_fn_t *cb,
                                void *cb_arg)
{
    if (badge_ble_should_protect_cccd_read(ble_uuid_u16(uuid),
                                           (flags & BLE_ATT_F_WRITE_ENC) != 0U)) {
        flags |= BLE_ATT_F_READ_ENC;
    }
    return __real_ble_att_svr_register(uuid, flags, min_key_size, handle_id, cb, cb_arg);
}

static esp_err_t badge_ble_error(int rc)
{
    return rc == BLE_HS_ENOMEM ? ESP_ERR_NO_MEM : ESP_FAIL;
}

static void badge_emit(const badge_ble_event_t *event)
{
    if (s_ble.event_cb != NULL) {
        s_ble.event_cb(event, s_ble.event_context);
    }
}

typedef struct {
    uint16_t conn_handle;
    uint32_t generation;
} badge_rx_context_t;

static bool badge_rx_gate_open(const badge_rx_context_t *rx_context)
{
    bool open;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    open = badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending) &&
           !s_ble.delete_bonds_pending && s_ble.secure &&
           s_ble.conn_handle == rx_context->conn_handle &&
           s_ble.connection_generation == rx_context->generation;
    xSemaphoreGive(s_ble.mutex);
    return open;
}

static bool badge_rx_line(const char *line, size_t length, void *context)
{
    const badge_rx_context_t *rx_context = context;
    const badge_ble_event_t event = {
        .type = BADGE_BLE_EVENT_RX_LINE,
        .data.rx_line = {
            .data = line,
            .length = length,
            .connection_generation = rx_context->generation,
        },
    };

    if (!badge_rx_gate_open(rx_context)) {
        badge_line_init(&s_ble.rx);
        return false;
    }
    badge_emit(&event);
    if (!badge_rx_gate_open(rx_context)) {
        badge_line_init(&s_ble.rx);
        return false;
    }
    return true;
}

static int badge_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                             struct ble_gatt_access_ctxt *context, void *arg)
{
    struct os_mbuf *mbuf;
    badge_rx_context_t rx_context;
    bool accept_write;

    (void)attr_handle;
    (void)arg;

    if (context->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        return 0;
    }
    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    accept_write = badge_ble_transport_available(s_ble.start_requested,
                                                 s_ble.stop_pending) &&
                   s_ble.conn_handle == conn_handle && s_ble.secure;
    rx_context.conn_handle = conn_handle;
    rx_context.generation = s_ble.connection_generation;
    xSemaphoreGive(s_ble.mutex);
    if (!accept_write) {
        return BLE_ATT_ERR_INSUFFICIENT_ENC;
    }

    for (mbuf = context->om; mbuf != NULL; mbuf = SLIST_NEXT(mbuf, om_next)) {
        if (badge_line_push(&s_ble.rx, mbuf->om_data, mbuf->om_len, badge_rx_line,
                            &rx_context) == BADGE_LINE_ABORTED) {
            break;
        }
    }
    return 0;
}

typedef struct {
    uint32_t generation;
} badge_tc_feed_context_t;

static void badge_tc_emit_status(uint32_t generation, uint8_t type, uint8_t status)
{
    const badge_ble_event_t event = {
        .type = BADGE_BLE_EVENT_TC_STATUS,
        .data.tc_status = {
            .type = type,
            .status = status,
            .connection_generation = generation,
        },
    };

    badge_emit(&event);
}

static void badge_tc_image_reset(bool abort_album)
{
    badge_tc_image_stream_reset(&s_tc_image_stream);
    if (abort_album) {
        badge_album_abort_stream();
    }
    s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
    s_tc_image_probe_len = 0U;
}

static bool badge_tc_image_data(void *context, const uint8_t *data, size_t length)
{
    (void)context;

    if (s_tc_image_kind == BADGE_TC_IMAGE_UNKNOWN) {
        size_t offset = 0U;

        while (s_tc_image_probe_len < sizeof(s_tc_image_probe) && offset < length) {
            s_tc_image_probe[s_tc_image_probe_len++] = data[offset++];
        }
        if (s_tc_image_probe_len >= 2U && s_tc_image_probe[0] == 0xFFU &&
            s_tc_image_probe[1] == 0xD8U) {
            if (!badge_album_stream_begin(s_tc_image_stream.expected) ||
                !badge_album_stream_write(s_tc_image_probe, s_tc_image_probe_len)) {
                return false;
            }
            s_tc_image_kind = BADGE_TC_IMAGE_JPEG_ALBUM;
        } else if (s_tc_image_probe_len >= 4U) {
            uint16_t *avatar = badge_profile_avatar_edit_buffer();

            if (s_tc_image_probe[0] != 0x89U || s_tc_image_probe[1] != 0x50U ||
                s_tc_image_probe[2] != 0x4EU || s_tc_image_probe[3] != 0x47U ||
                avatar == NULL) {
                return false;
            }
            s_tc_image_kind = BADGE_TC_IMAGE_PNG_AVATAR;
            badge_png_stream_init(&s_tc_png_stream, avatar);
            if (!badge_png_stream_feed(&s_tc_png_stream, s_tc_image_probe,
                                       s_tc_image_probe_len)) {
                badge_profile_avatar_reload();
                return false;
            }
        } else {
            return true;
        }
        s_tc_image_probe_len = 0U;
        if (offset < length) {
            if (s_tc_image_kind == BADGE_TC_IMAGE_JPEG_ALBUM) {
                return badge_album_stream_write(data + offset, length - offset);
            }
            if (!badge_png_stream_feed(&s_tc_png_stream, data + offset, length - offset)) {
                badge_profile_avatar_reload();
                return false;
            }
            return true;
        }
        return true;
    }
    if (s_tc_image_kind == BADGE_TC_IMAGE_JPEG_ALBUM) {
        return badge_album_stream_write(data, length);
    }
    if (s_tc_image_kind == BADGE_TC_IMAGE_PNG_AVATAR) {
        if (!badge_png_stream_feed(&s_tc_png_stream, data, length)) {
            badge_profile_avatar_reload();
            return false;
        }
        return true;
    }
    return false;
}

static void badge_tc_on_frame(void *context, uint8_t type, const uint8_t *payload,
                              size_t length)
{
    const badge_tc_feed_context_t *feed = context;

    switch (type) {
    case BADGE_TC_TYPE_CONFIG: {
        badge_ble_event_t event;

        if (length > BADGE_TC_MAX_PAYLOAD) {
            return;
        }
        memset(&event, 0, sizeof(event));
        event.type = BADGE_BLE_EVENT_TC_CONFIG;
        event.data.tc_config.type = type;
        event.data.tc_config.length = length;
        event.data.tc_config.connection_generation = feed->generation;
        if (length > 0U) {
            memcpy(event.data.tc_config.payload, payload, length);
        }
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        s_ble.tc_pending_reply = true;
        xSemaphoreGive(s_ble.mutex);
        badge_emit(&event);
        break;
    }
    case BADGE_TC_TYPE_IMAGE: {
        uint8_t status = BADGE_TC_STATUS_BAD_FRAME;
        badge_tc_stream_result_t result;

        if (payload != NULL && length > 0U && payload[0] == 0x00U) {
            s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
            s_tc_image_probe_len = 0U;
        }
        result = badge_tc_image_stream_feed(&s_tc_image_stream, payload, length, &status);
        if (result == BADGE_TC_STREAM_DONE) {
            if (s_tc_image_kind == BADGE_TC_IMAGE_JPEG_ALBUM) {
                uint8_t album_status = badge_album_stream_finish();

                s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
                s_tc_image_probe_len = 0U;
                if (album_status != BADGE_TC_STATUS_DONE) {
                    badge_tc_emit_status(feed->generation, type, album_status);
                    break;
                }
                {
                    const badge_ble_event_t event = {
                        .type = BADGE_BLE_EVENT_TC_ALBUM,
                        .data.tc_album = {
                            .type = type,
                            .status = album_status,
                            .connection_generation = feed->generation,
                        },
                    };
                    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
                    s_ble.tc_pending_reply = true;
                    xSemaphoreGive(s_ble.mutex);
                    badge_emit(&event);
                }
                break;
            }
            if (s_tc_image_kind != BADGE_TC_IMAGE_PNG_AVATAR ||
                !badge_png_stream_finish(&s_tc_png_stream)) {
                s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
                s_tc_image_probe_len = 0U;
                badge_profile_avatar_reload();
                badge_album_abort_stream();
                badge_tc_emit_status(feed->generation, type, BADGE_TC_STATUS_DECODE);
                break;
            }
            s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
            s_tc_image_probe_len = 0U;
            {
                const badge_ble_event_t event = {
                    .type = BADGE_BLE_EVENT_TC_IMAGE,
                    .data.tc_image = {
                        .data = (const uint8_t *)badge_profile_avatar_edit_buffer(),
                        .length = BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE * sizeof(uint16_t),
                        .type = type,
                        .connection_generation = feed->generation,
                    },
                };
                xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
                s_ble.tc_pending_reply = true;
                xSemaphoreGive(s_ble.mutex);
                badge_emit(&event);
            }
        } else if (result == BADGE_TC_STREAM_ERROR) {
            if (s_tc_image_kind == BADGE_TC_IMAGE_PNG_AVATAR) {
                badge_profile_avatar_reload();
            }
            s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
            s_tc_image_probe_len = 0U;
            badge_album_abort_stream();
            badge_tc_emit_status(feed->generation, type, status);
        }
        break;
    }
    case BADGE_TC_TYPE_SCORE:
    case BADGE_TC_TYPE_CONTROL:
    default:
        badge_tc_emit_status(feed->generation, type, BADGE_TC_STATUS_UNSUPPORTED);
        break;
    }
}

static void badge_tc_on_error(void *context, uint8_t type, uint8_t status)
{
    const badge_tc_feed_context_t *feed = context;

    badge_tc_image_reset(true);
    badge_tc_emit_status(feed->generation, type, status);
}

static int badge_tc_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *context, void *arg)
{
    const uintptr_t characteristic = (uintptr_t)arg;
    bool allowed;
    uint32_t generation;

    (void)attr_handle;

    if (context->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (characteristic != BADGE_TC_CHAR_IDENTITY) {
            return 0;
        }
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        allowed = badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending) &&
                  !s_ble.delete_bonds_pending && s_ble.conn_handle == conn_handle;
        xSemaphoreGive(s_ble.mutex);
        if (!allowed) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        if (context->offset >= sizeof(s_tc_identity)) {
            return BLE_ATT_ERR_INVALID_OFFSET;
        }
        if (os_mbuf_append(context->om, s_tc_identity + context->offset,
                           (uint16_t)(sizeof(s_tc_identity) - context->offset)) != 0) {
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return 0;
    }
    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR ||
        characteristic != BADGE_TC_CHAR_COMMAND) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    allowed = badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending) &&
              !s_ble.delete_bonds_pending && s_ble.conn_handle == conn_handle;
    if (allowed && s_ble.tc_pending_reply) {
        /* The app waits for DONE before the next exchange; ignore stray writes. */
        xSemaphoreGive(s_ble.mutex);
        return 0;
    }
    generation = s_ble.connection_generation;
    xSemaphoreGive(s_ble.mutex);
    if (!allowed) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    {
        badge_tc_feed_context_t feed = { .generation = generation };
        struct os_mbuf *mbuf;

        for (mbuf = context->om; mbuf != NULL; mbuf = SLIST_NEXT(mbuf, om_next)) {
            if (!badge_tc_frame_parser_feed(&s_tc_parser, mbuf->om_data, mbuf->om_len,
                                            badge_tc_on_frame, badge_tc_on_error,
                                            &feed)) {
                break;
            }
        }
    }
    return 0;
}

static void badge_adv_retry(struct ble_npl_event *event)
{
    (void)event;
    (void)badge_reconcile_advertising();
}

static void badge_adv_reconcile_work(struct ble_npl_event *event)
{
    (void)event;
    (void)badge_reconcile_advertising();
}

static void badge_schedule_adv_retry(int status)
{
    ble_npl_time_t ticks;
    ble_npl_error_t reset_rc;
    unsigned int attempt;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (s_ble.adv_retry_attempts < BADGE_BLE_DELETE_MAX_ATTEMPTS) {
        ++s_ble.adv_retry_attempts;
    }
    attempt = s_ble.adv_retry_attempts;
    xSemaphoreGive(s_ble.mutex);

    if (attempt >= BADGE_BLE_DELETE_MAX_ATTEMPTS) {
        ESP_LOGE(s_tag, "BLE advertising state retry exhausted: %d", status);
        return;
    }
    if (ble_npl_time_ms_to_ticks(badge_ble_retry_delay_ms(attempt - 1U), &ticks) != 0) {
        badge_schedule_adv_work();
        return;
    }
    reset_rc = ble_npl_callout_reset(&s_adv_retry_callout, ticks);
    if (reset_rc != BLE_NPL_OK) {
        badge_schedule_adv_work();
    }
}

static int badge_reconcile_advertising(void)
{
    struct ble_hs_adv_fields fields;
    struct ble_hs_adv_fields response_fields;
    struct ble_gap_adv_params parameters;
    bool desired;
    bool physical_link;
    uint32_t epoch;
    int rc;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    physical_link = s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE ||
                    s_ble.rejecting_conn_handle != BLE_HS_CONN_HANDLE_NONE;
    desired = badge_ble_should_advertise(
        badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending),
        s_ble.host_synced,
                                         s_ble.delete_bonds_pending, physical_link);
    epoch = s_ble.advertising_epoch;
    xSemaphoreGive(s_ble.mutex);

    if (!desired) {
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        if (epoch != s_ble.advertising_epoch) {
            xSemaphoreGive(s_ble.mutex);
            badge_schedule_adv_work();
            return 0;
        }
        rc = ble_gap_adv_active() ? ble_gap_adv_stop() : 0;
        xSemaphoreGive(s_ble.mutex);
        if (rc != 0) {
            badge_schedule_adv_retry(rc);
        } else {
            ble_npl_callout_stop(&s_adv_retry_callout);
            xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
            s_ble.adv_retry_attempts = 0;
            xSemaphoreGive(s_ble.mutex);
        }
        return rc;
    }
    if (ble_gap_adv_active()) {
        ble_npl_callout_stop(&s_adv_retry_callout);
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        s_ble.adv_retry_attempts = 0;
        xSemaphoreGive(s_ble.mutex);
        return 0;
    }

    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    /* Advertise the AI Passport TRAECARD service so the official app lists the
     * badge as a Passport. The host bridge discovers the badge by the
     * OpenCode-* name in the scan response and then uses the NUS service. */
    fields.uuids128 = (ble_uuid128_t *)&s_tc_service_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        badge_schedule_adv_retry(rc);
        return rc;
    }

    memset(&response_fields, 0, sizeof(response_fields));
    response_fields.name = (uint8_t *)s_device_name;
    response_fields.name_len = strlen(s_device_name);
    response_fields.name_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&response_fields);
    if (rc != 0) {
        badge_schedule_adv_retry(rc);
        return rc;
    }

    memset(&parameters, 0, sizeof(parameters));
    parameters.conn_mode = BLE_GAP_CONN_MODE_UND;
    parameters.disc_mode = BLE_GAP_DISC_MODE_GEN;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    physical_link = s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE ||
                    s_ble.rejecting_conn_handle != BLE_HS_CONN_HANDLE_NONE;
    if (!badge_ble_adv_epoch_allows_start(
            epoch, s_ble.advertising_epoch,
            badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending),
            s_ble.host_synced,
                                          s_ble.delete_bonds_pending, physical_link)) {
        xSemaphoreGive(s_ble.mutex);
        badge_schedule_adv_work();
        return 0;
    }
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &parameters, badge_gap_event,
                           NULL);
    xSemaphoreGive(s_ble.mutex);
    if (rc != 0) {
        badge_schedule_adv_retry(rc);
    } else {
        ble_npl_callout_stop(&s_adv_retry_callout);
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        s_ble.adv_retry_attempts = 0;
        xSemaphoreGive(s_ble.mutex);
    }
    return rc;
}

static uint32_t badge_random_passkey(void)
{
    const uint32_t limit = UINT32_MAX - (UINT32_MAX % 1000000U);
    uint32_t value;

    do {
        value = esp_random();
    } while (value >= limit);
    return value % 1000000U;
}

#define BADGE_NIMBLE_NVS_NAMESPACE "nimble_bond"
#define BADGE_NIMBLE_LOCAL_IRK_PREFIX "local_irk_"

static int badge_collect_delete_peer(int obj_type, union ble_store_value *value, void *context)
{
    badge_ble_state_t *state = context;
    size_t index;

    (void)obj_type;
    for (index = 0; index < state->delete_peer_count; ++index) {
        if (ble_addr_cmp(&state->delete_peers[index], &value->sec.peer_addr) == 0) {
            if (obj_type == BLE_STORE_OBJ_TYPE_PEER_SEC) {
                state->delete_peer_secs[index] = value->sec;
                state->delete_peer_sec_present[index] = true;
            }
            return 0;
        }
    }
    if (state->delete_peer_count >=
        sizeof(state->delete_peers) / sizeof(state->delete_peers[0])) {
        return BLE_HS_ENOMEM;
    }
    state->delete_peers[state->delete_peer_count++] = value->sec.peer_addr;
    if (obj_type == BLE_STORE_OBJ_TYPE_PEER_SEC) {
        state->delete_peer_secs[state->delete_peer_count - 1U] = value->sec;
        state->delete_peer_sec_present[state->delete_peer_count - 1U] = true;
    }
    return 0;
}

static int badge_store_snapshot_delete(void)
{
    struct ble_store_key_local_irk key = {0};
    uint8_t active_irk[16];
    int rc;

    if (s_ble.delete_snapshot_ready) {
        return 0;
    }
    s_ble.delete_peer_count = 0;
    memset(s_ble.delete_peer_sec_present, 0, sizeof(s_ble.delete_peer_sec_present));
    rc = ble_store_read_local_irk(&key, &s_ble.delete_local_irk);
    if (rc != 0) {
        return rc;
    }
    rc = ble_gap_read_local_irk(active_irk);
    if (rc != 0) {
        return rc;
    }
    if (memcmp(active_irk, s_ble.delete_local_irk.irk, sizeof(active_irk)) != 0) {
        return BLE_HS_ESTORE_FAIL;
    }
    rc = ble_store_iterate(BLE_STORE_OBJ_TYPE_PEER_SEC, badge_collect_delete_peer, &s_ble);
    if (rc == 0) {
        rc = ble_store_iterate(BLE_STORE_OBJ_TYPE_OUR_SEC, badge_collect_delete_peer, &s_ble);
    }
    if (rc == 0) {
        s_ble.delete_snapshot_ready = true;
    }
    return rc;
}

static int badge_store_remove_controller_peers(void *context)
{
    uint8_t rpa[6];
    size_t index;
    int rc;

    (void)context;
    rc = badge_store_snapshot_delete();
    if (rc != 0) {
        return rc;
    }
    for (index = 0; index < s_ble.delete_peer_count; ++index) {
        const ble_addr_t *peer = &s_ble.delete_peers[index];
        const uint8_t controller_addr_type = peer->type > BLE_ADDR_RANDOM
                                                 ? peer->type % 2U
                                                 : peer->type;

        rc = ble_gap_unpair(peer);
        if (rc != 0 && rc != BLE_HS_ENOENT) {
            return rc;
        }
        rc = ble_gap_rd_local_resolv_addr(controller_addr_type, peer, rpa);
        if (rc == 0 && s_ble.delete_peer_sec_present[index]) {
            /* ble_gap_unpair() in IDF 5.5.3 can report success after a
             * controller remove failure while deleting the RAM record. Put
             * the captured peer IRK back so its supported unpair lifecycle
             * can retry the controller operation. The data gate remains
             * closed and the verified erase below removes this temporary
             * record. */
            rc = ble_store_write_peer_sec(&s_ble.delete_peer_secs[index]);
            if (rc != 0) {
                return rc;
            }
            rc = ble_gap_unpair(peer);
            if (rc != 0 && rc != BLE_HS_ENOENT) {
                return rc;
            }
            rc = ble_gap_rd_local_resolv_addr(controller_addr_type, peer, rpa);
        }
        if (rc == 0) {
            return BLE_HS_EBUSY;
        }
        if (rc != BLE_HS_HCI_ERR(BLE_ERR_UNK_CONN_ID)) {
            return rc;
        }
    }
    return 0;
}

static int badge_store_erase_persistent(void *context)
{
    nvs_handle_t handle;
    esp_err_t err;

    (void)context;
    err = nvs_open(BADGE_NIMBLE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_all(handle);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

static int badge_store_persistent_is_empty(void *context, bool *empty)
{
    nvs_handle_t handle;
    size_t used_entries = 0;
    esp_err_t err;

    (void)context;
    err = nvs_open(BADGE_NIMBLE_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        *empty = true;
        return 0;
    }
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_get_used_entry_count(handle, &used_entries);
    nvs_close(handle);
    if (err == ESP_OK) {
        *empty = used_entries == 0U;
    }
    return err;
}

static int badge_store_reload_volatile(void *context)
{
    (void)context;
    ble_store_config_init();
    return 0;
}

static int badge_store_restore_local_identity(void *context)
{
    (void)context;
    return ble_store_write_local_irk(&s_ble.delete_local_irk);
}

static int badge_store_persistent_is_clean(void *context, bool *clean)
{
    nvs_handle_t handle;
    nvs_iterator_t iterator = NULL;
    struct ble_store_value_local_irk stored_irk;
    nvs_entry_info_t info;
    size_t blob_size = sizeof(stored_irk);
    size_t identity_entries = 0;
    esp_err_t err;

    (void)context;
    *clean = false;
    err = nvs_open(BADGE_NIMBLE_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_entry_find_in_handle(handle, NVS_TYPE_ANY, &iterator);
    while (err == ESP_OK) {
        nvs_entry_info(iterator, &info);
        if (strncmp(info.key, BADGE_NIMBLE_LOCAL_IRK_PREFIX,
                    strlen(BADGE_NIMBLE_LOCAL_IRK_PREFIX)) != 0) {
            nvs_release_iterator(iterator);
            nvs_close(handle);
            return 0;
        }
        ++identity_entries;
        if (identity_entries != 1U) {
            nvs_release_iterator(iterator);
            nvs_close(handle);
            return 0;
        }
        err = nvs_get_blob(handle, info.key, &stored_irk, &blob_size);
        if (err != ESP_OK || blob_size != sizeof(stored_irk) ||
            memcmp(&stored_irk, &s_ble.delete_local_irk, sizeof(stored_irk)) != 0) {
            nvs_release_iterator(iterator);
            nvs_close(handle);
            return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
        }
        err = nvs_entry_next(&iterator);
    }
    nvs_release_iterator(iterator);
    nvs_close(handle);
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        return err;
    }
    *clean = identity_entries == 1U;
    return 0;
}

static int badge_store_volatile_is_empty(void *context, bool *empty)
{
    static const int object_types[] = {
        BLE_STORE_OBJ_TYPE_OUR_SEC,
        BLE_STORE_OBJ_TYPE_PEER_SEC,
        BLE_STORE_OBJ_TYPE_CCCD,
        BLE_STORE_OBJ_TYPE_CSFC,
        BLE_STORE_OBJ_TYPE_PEER_ADDR,
#if MYNEWT_VAL(ENC_ADV_DATA)
        BLE_STORE_OBJ_TYPE_ENC_ADV_DATA,
#endif
    };
    size_t index;

    (void)context;
    for (index = 0; index < sizeof(object_types) / sizeof(object_types[0]); ++index) {
        int count;
        int rc = ble_store_util_count(object_types[index], &count);
        if (rc != 0) {
            return rc;
        }
        if (count != 0) {
            *empty = false;
            return 0;
        }
    }
    {
        struct ble_store_key_local_irk key = {0};
        struct ble_store_value_local_irk identity;
        int count;
        int rc = ble_store_util_count(BLE_STORE_OBJ_TYPE_LOCAL_IRK, &count);
        if (rc != 0) {
            return rc;
        }
        if (count != 1 || ble_store_read_local_irk(&key, &identity) != 0 ||
            memcmp(&identity, &s_ble.delete_local_irk, sizeof(identity)) != 0) {
            *empty = false;
            return 0;
        }
    }
    *empty = true;
    return 0;
}

static int badge_store_controller_is_clean(void *context, bool *clean)
{
    uint8_t active_irk[16];
    uint8_t rpa[6];
    size_t index;
    int rc;

    (void)context;
    *clean = false;
    rc = ble_gap_read_local_irk(active_irk);
    if (rc != 0) {
        return rc;
    }
    if (memcmp(active_irk, s_ble.delete_local_irk.irk, sizeof(active_irk)) != 0) {
        return 0;
    }
    for (index = 0; index < s_ble.delete_peer_count; ++index) {
        const ble_addr_t *peer = &s_ble.delete_peers[index];
        const uint8_t controller_addr_type = peer->type > BLE_ADDR_RANDOM
                                                 ? peer->type % 2U
                                                 : peer->type;
        rc = ble_gap_rd_local_resolv_addr(controller_addr_type, peer, rpa);
        if (rc == 0) {
            return 0;
        }
        if (rc != BLE_HS_HCI_ERR(BLE_ERR_UNK_CONN_ID)) {
            return rc;
        }
    }
    *clean = true;
    return 0;
}

static int badge_delete_all_peers(void)
{
    const badge_ble_store_ops_t ops = {
        .remove_controller_peers = badge_store_remove_controller_peers,
        .erase_persistent = badge_store_erase_persistent,
        .persistent_is_empty = badge_store_persistent_is_empty,
        .reload_volatile = badge_store_reload_volatile,
        .restore_local_identity = badge_store_restore_local_identity,
        .persistent_is_clean = badge_store_persistent_is_clean,
        .volatile_is_empty = badge_store_volatile_is_empty,
        .controller_is_clean = badge_store_controller_is_clean,
    };

    return badge_ble_store_clear_verified(&ops);
}

static void badge_finish_bond_deletion(struct ble_npl_event *event)
{
    uint16_t conn_handle;
    bool delete_pending;
    bool reset_scheduled;
    bool advertise;
    int rc;

    (void)event;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    delete_pending = s_ble.delete_bonds_pending && !s_ble.delete_final_reported;
    conn_handle = s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE
                      ? s_ble.conn_handle
                      : s_ble.rejecting_conn_handle;
    reset_scheduled = s_ble.reset_scheduled;
    xSemaphoreGive(s_ble.mutex);

    if (!delete_pending) {
        return;
    }

    if (conn_handle != BLE_HS_CONN_HANDLE_NONE || reset_scheduled) {
        if (!reset_scheduled) {
            rc = ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
            if (rc != 0 && rc != BLE_HS_EALREADY) {
                badge_schedule_termination_recovery(rc);
            }
        }
        return;
    }

    rc = badge_reconcile_advertising();
    if (rc != 0 || ble_gap_adv_active()) {
        if (rc == 0) {
            rc = BLE_HS_EBUSY;
        }
        badge_schedule_bond_retry(rc);
        return;
    }

    rc = badge_delete_all_peers();

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    s_ble.delete_bonds_result = rc;
    if (rc == 0) {
        s_ble.delete_bonds_pending = false;
        s_ble.delete_snapshot_ready = false;
        s_ble.delete_peer_count = 0;
        ++s_ble.advertising_epoch;
        s_ble.delete_attempts = 0;
        s_ble.delete_final_reported = false;
    }
    advertise = rc == 0 &&
                badge_ble_transport_available(s_ble.start_requested,
                                              s_ble.stop_pending) &&
                s_ble.host_synced &&
                s_ble.conn_handle == BLE_HS_CONN_HANDLE_NONE;
    xSemaphoreGive(s_ble.mutex);

    if (rc != 0) {
        ESP_LOGE(s_tag, "Failed to delete BLE bonds: %d", rc);
        badge_schedule_bond_retry(rc);
    } else {
        ble_npl_callout_stop(&s_bond_retry_callout);
        badge_emit_bond_delete_result(0, true);
    }
    if (advertise) {
        rc = badge_reconcile_advertising();
        if (rc != 0) {
            ESP_LOGE(s_tag, "Failed to restart BLE advertising: %d", rc);
        }
    }
}

static void badge_on_disconnect(uint16_t conn_handle, int reason)
{
    badge_ble_event_t event = {
        .type = BADGE_BLE_EVENT_DISCONNECTED,
        .data.disconnected.reason = reason,
    };
    bool delete_bonds;
    bool emit_disconnect = false;
    bool advertise;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (s_ble.conn_handle == conn_handle) {
        s_ble.conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ++s_ble.connection_generation;
        event.data.disconnected.connection_generation = s_ble.connection_generation;
        s_ble.encrypted = false;
        s_ble.secure = false;
        s_ble.notify_subscribed = false;
        s_ble.subscription_generation = 0;
        s_ble.tc_notify_subscribed = false;
        s_ble.tc_pending_reply = false;
        badge_line_init(&s_ble.rx);
        badge_tc_frame_parser_init(&s_tc_parser);
        badge_tc_image_reset(true);
        emit_disconnect = true;
        ++s_ble.advertising_epoch;
    }
    if (s_ble.rejecting_conn_handle == conn_handle) {
        s_ble.rejecting_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ++s_ble.advertising_epoch;
    }
    if (s_ble.stopping_conn_handle == conn_handle) {
        s_ble.stopping_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    }
    delete_bonds = s_ble.delete_bonds_pending;
    advertise = badge_ble_transport_available(s_ble.start_requested,
                                              s_ble.stop_pending) &&
                !delete_bonds &&
                s_ble.conn_handle == BLE_HS_CONN_HANDLE_NONE &&
                s_ble.rejecting_conn_handle == BLE_HS_CONN_HANDLE_NONE;
    xSemaphoreGive(s_ble.mutex);

    if (emit_disconnect) {
        badge_emit(&event);
    }
    if (delete_bonds) {
        badge_finish_bond_deletion(NULL);
    } else if (advertise) {
        int rc = badge_reconcile_advertising();
        if (rc != 0) {
            ESP_LOGE(s_tag, "Failed to restart BLE advertising: %d", rc);
        }
    }
}

static int badge_gap_event(struct ble_gap_event *event, void *context)
{
    (void)context;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            return badge_reconcile_advertising();
        }

        uint32_t connection_generation;

        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        if (!badge_ble_transport_available(s_ble.start_requested,
                                           s_ble.stop_pending) ||
            s_ble.delete_bonds_pending ||
            s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE) {
            int rc;

            s_ble.rejecting_conn_handle = event->connect.conn_handle;
            ++s_ble.advertising_epoch;
            xSemaphoreGive(s_ble.mutex);
            rc = ble_gap_terminate(event->connect.conn_handle, BLE_ERR_CONN_LIMIT);
            if (rc != 0) {
                badge_schedule_termination_recovery(rc);
            }
            return rc;
        }
        s_ble.conn_handle = event->connect.conn_handle;
        ++s_ble.advertising_epoch;
        ++s_ble.connection_generation;
        connection_generation = s_ble.connection_generation;
        s_ble.encrypted = false;
        s_ble.secure = false;
        s_ble.notify_subscribed = false;
        s_ble.subscription_generation = 0;
        s_ble.tc_notify_subscribed = false;
        s_ble.tc_pending_reply = false;
        badge_line_init(&s_ble.rx);
        badge_tc_frame_parser_init(&s_tc_parser);
        badge_tc_image_reset(true);
        xSemaphoreGive(s_ble.mutex);

        {
            const badge_ble_event_t connected_event = {
                .type = BADGE_BLE_EVENT_CONNECTED,
                .data.connected.conn_handle = event->connect.conn_handle,
                .data.connected.connection_generation = connection_generation,
            };
            badge_emit(&connected_event);
        }
        /* Do not force SMP pairing on connect: the AI Passport app expects to
         * subscribe/read TRAECARD immediately without a passkey prompt. The
         * OpenCode NUS link still requires pairing, initiated from the host
         * OS Bluetooth UI (or by a central that requests security itself). */
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        badge_on_disconnect(event->disconnect.conn.conn_handle, event->disconnect.reason);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        return badge_reconcile_advertising();

    case BLE_GAP_EVENT_ENC_CHANGE: {
        struct ble_gap_conn_desc description = {0};
        bool link_matches;
        bool publish_event;
        badge_ble_event_t encryption_event = {
            .type = BADGE_BLE_EVENT_ENCRYPTION,
            .data.encryption.status = event->enc_change.status,
        };

        if (event->enc_change.status == 0 &&
            ble_gap_conn_find(event->enc_change.conn_handle, &description) == 0) {
            encryption_event.data.encryption.encrypted = description.sec_state.encrypted;
            encryption_event.data.encryption.authenticated = description.sec_state.authenticated;
            encryption_event.data.encryption.bonded = description.sec_state.bonded;
        }

        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        link_matches = s_ble.conn_handle == event->enc_change.conn_handle;

        publish_event = badge_ble_transport_available(s_ble.start_requested,
                                                      s_ble.stop_pending) &&
                        !s_ble.delete_bonds_pending && link_matches;
        if (link_matches && (s_ble.start_requested || s_ble.stop_pending)) {
            encryption_event.data.encryption.connection_generation =
                s_ble.connection_generation;
            s_ble.encrypted = encryption_event.data.encryption.encrypted;
            s_ble.secure = badge_ble_link_is_secure(
                encryption_event.data.encryption.encrypted,
                encryption_event.data.encryption.authenticated,
                encryption_event.data.encryption.bonded,
                description.sec_state.key_size);
            if (!s_ble.secure) {
                s_ble.notify_subscribed = false;
                s_ble.subscription_generation = 0;
            }
        } else if (link_matches) {
            s_ble.encrypted = false;
            s_ble.secure = false;
            s_ble.notify_subscribed = false;
            s_ble.subscription_generation = 0;
        }
        xSemaphoreGive(s_ble.mutex);
        if (publish_event) {
            encryption_event.data.encryption.secure =
                badge_ble_is_generation_secure(
                    encryption_event.data.encryption.connection_generation);
            badge_emit(&encryption_event);
        }
        return 0;
    }

    case BLE_GAP_EVENT_SUBSCRIBE:
        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        if (s_ble.conn_handle == event->subscribe.conn_handle &&
            event->subscribe.attr_handle == s_tx_value_handle) {
            s_ble.notify_subscribed = event->subscribe.cur_notify != 0;
            s_ble.subscription_generation = s_ble.notify_subscribed
                                                ? s_ble.connection_generation
                                                : 0;
        }
        if (s_ble.conn_handle == event->subscribe.conn_handle &&
            event->subscribe.attr_handle == s_tc_notify_value_handle) {
            s_ble.tc_notify_subscribed = event->subscribe.cur_notify != 0;
        }
        xSemaphoreGive(s_ble.mutex);
        return 0;

    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        bool publish_event;
        uint32_t connection_generation = 0;

        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        publish_event = badge_ble_transport_available(s_ble.start_requested,
                                                      s_ble.stop_pending) &&
                        !s_ble.delete_bonds_pending &&
                        s_ble.conn_handle == event->passkey.conn_handle;
        if (publish_event) {
            connection_generation = s_ble.connection_generation;
        }
        xSemaphoreGive(s_ble.mutex);
        if (publish_event && event->passkey.params.action == BLE_SM_IOACT_DISP) {
            const uint32_t passkey = badge_random_passkey();
            const badge_ble_event_t passkey_event = {
                .type = BADGE_BLE_EVENT_PASSKEY,
                .data.passkey.value = passkey,
                .data.passkey.connection_generation = connection_generation,
            };
            struct ble_sm_io io = {
                .action = BLE_SM_IOACT_DISP,
                .passkey = passkey,
            };
            bool inject_passkey;

            badge_emit(&passkey_event);
            xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
            inject_passkey = badge_ble_transport_available(
                                 s_ble.start_requested, s_ble.stop_pending) &&
                             !s_ble.delete_bonds_pending &&
                             s_ble.conn_handle == event->passkey.conn_handle;
            xSemaphoreGive(s_ble.mutex);
            if (!inject_passkey) {
                return BLE_HS_ENOTSUP;
            }
            return ble_sm_inject_io(event->passkey.conn_handle, &io);
        }
        return BLE_HS_ENOTSUP;
    }

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc description;
        bool allow_pairing;
        int rc;

        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        allow_pairing = badge_ble_transport_available(s_ble.start_requested,
                                                      s_ble.stop_pending) &&
                        !s_ble.delete_bonds_pending &&
                        s_ble.conn_handle == event->repeat_pairing.conn_handle;
        xSemaphoreGive(s_ble.mutex);
        if (!allow_pairing) {
            return BLE_GAP_REPEAT_PAIRING_IGNORE;
        }

        rc = ble_gap_conn_find(event->repeat_pairing.conn_handle, &description);
        if (rc != 0) {
            return BLE_GAP_REPEAT_PAIRING_IGNORE;
        }
        rc = ble_store_util_delete_peer(&description.peer_id_addr);
        return rc == 0 ? BLE_GAP_REPEAT_PAIRING_RETRY : BLE_GAP_REPEAT_PAIRING_IGNORE;
    }

    case BLE_GAP_EVENT_TERM_FAILURE: {
        bool recover_termination;

        xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
        recover_termination = badge_ble_termination_failure_matches(
            event->term_failure.conn_handle, s_ble.rejecting_conn_handle,
            s_ble.conn_handle, s_ble.stopping_conn_handle,
            s_ble.delete_bonds_pending);
        xSemaphoreGive(s_ble.mutex);
        if (recover_termination) {
            badge_schedule_termination_recovery(event->term_failure.status);
        }
        return 0;
    }

    default:
        return 0;
    }
}

static void badge_on_reset(int reason)
{
    bool was_connected;
    uint32_t connection_generation;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    was_connected = s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE;
    s_ble.conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ++s_ble.connection_generation;
    connection_generation = s_ble.connection_generation;
    s_ble.rejecting_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    s_ble.stopping_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    s_ble.encrypted = false;
    s_ble.secure = false;
    s_ble.notify_subscribed = false;
    s_ble.subscription_generation = 0;
    s_ble.tc_notify_subscribed = false;
    s_ble.tc_pending_reply = false;
    s_ble.host_synced = false;
    ++s_ble.advertising_epoch;
    s_ble.reset_scheduled = false;
    badge_line_init(&s_ble.rx);
    badge_tc_frame_parser_init(&s_tc_parser);
    badge_tc_image_reset(true);
    xSemaphoreGive(s_ble.mutex);

    if (was_connected) {
        const badge_ble_event_t event = {
            .type = BADGE_BLE_EVENT_DISCONNECTED,
            .data.disconnected.reason = reason,
            .data.disconnected.connection_generation = connection_generation,
        };
        badge_emit(&event);
    }
}

static void badge_on_sync(void)
{
    bool delete_bonds;
    int rc;

    rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGE(s_tag, "Failed to select BLE identity address: %d", rc);
        return;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    s_ble.host_synced = true;
    ++s_ble.advertising_epoch;
    delete_bonds = s_ble.delete_bonds_pending;
    xSemaphoreGive(s_ble.mutex);

    if (delete_bonds) {
        badge_schedule_bond_work();
        return;
    }

    rc = badge_reconcile_advertising();
    if (rc != 0) {
        ESP_LOGE(s_tag, "Failed to start BLE advertising: %d", rc);
    }
}

static void badge_host_task(void *context)
{
    (void)context;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static int badge_runtime_host_init(void *context)
{
    (void)context;
    return nimble_port_init();
}

static int badge_runtime_events_init(void *context)
{
    (void)context;
    ble_npl_event_init(&s_delete_bonds_event, badge_finish_bond_deletion, NULL);
    ble_npl_event_init(&s_termination_recovery_event, badge_recover_termination, NULL);
    ble_npl_event_init(&s_adv_reconcile_event, badge_adv_reconcile_work, NULL);
    return 0;
}

static int badge_runtime_bond_callout_init(void *context)
{
    (void)context;
    return ble_npl_callout_init(&s_bond_retry_callout, nimble_port_get_dflt_eventq(),
                                badge_finish_bond_deletion, NULL);
}

static int badge_runtime_adv_callout_init(void *context)
{
    (void)context;
    return ble_npl_callout_init(&s_adv_retry_callout, nimble_port_get_dflt_eventq(),
                                badge_adv_retry, NULL);
}

static int badge_runtime_gatt_init(void *context)
{
    int rc;

    (void)context;
    ble_hs_cfg.reset_cb = badge_on_reset;
    ble_hs_cfg.sync_cb = badge_on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_sc_only = 1;
    ble_hs_cfg.sm_sec_lvl = 4;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    rc = ble_gatts_count_cfg(s_gatt_services);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_gatt_services);
    }
    if (rc == 0) {
        rc = ble_svc_gap_device_name_set(s_device_name);
    }
    return rc;
}

static void badge_runtime_adv_callout_deinit(void *context)
{
    (void)context;
    ble_npl_callout_stop(&s_adv_retry_callout);
    ble_npl_callout_deinit(&s_adv_retry_callout);
}

static void badge_runtime_bond_callout_deinit(void *context)
{
    (void)context;
    ble_npl_callout_stop(&s_bond_retry_callout);
    ble_npl_callout_deinit(&s_bond_retry_callout);
}

static void badge_runtime_events_deinit(void *context)
{
    (void)context;
    ble_npl_event_deinit(&s_adv_reconcile_event);
    ble_npl_event_deinit(&s_termination_recovery_event);
    ble_npl_event_deinit(&s_delete_bonds_event);
}

static int badge_runtime_host_deinit(void *context)
{
    (void)context;
    return nimble_port_deinit();
}

static void badge_runtime_clear(void *context)
{
    (void)context;
    memset(&s_bond_retry_callout, 0, sizeof(s_bond_retry_callout));
    memset(&s_adv_retry_callout, 0, sizeof(s_adv_retry_callout));
    memset(&s_delete_bonds_event, 0, sizeof(s_delete_bonds_event));
    memset(&s_termination_recovery_event, 0, sizeof(s_termination_recovery_event));
    memset(&s_adv_reconcile_event, 0, sizeof(s_adv_reconcile_event));
}

esp_err_t badge_ble_init(const badge_ble_config_t *config)
{
    const badge_ble_lifecycle_ops_t lifecycle_ops = {
        .host_init = badge_runtime_host_init,
        .events_init = badge_runtime_events_init,
        .bond_callout_init = badge_runtime_bond_callout_init,
        .adv_callout_init = badge_runtime_adv_callout_init,
        .gatt_init = badge_runtime_gatt_init,
        .adv_callout_deinit = badge_runtime_adv_callout_deinit,
        .bond_callout_deinit = badge_runtime_bond_callout_deinit,
        .events_deinit = badge_runtime_events_deinit,
        .host_deinit = badge_runtime_host_deinit,
        .clear = badge_runtime_clear,
    };
    uint8_t mac[6];
    bool retry_safe;
    esp_err_t err;
    int rc;

    if (config == NULL || config->event_cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!badge_ble_lifecycle_retry_allowed(s_ble.initialized,
                                           s_ble.init_rollback_blocked)) {
        return ESP_ERR_INVALID_STATE;
    }

    s_ble.mutex = xSemaphoreCreateMutex();
    if (s_ble.mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }
    s_ble.event_cb = config->event_cb;
    s_ble.event_context = config->event_context;
    badge_line_init(&s_ble.rx);
    err = esp_read_mac(mac, ESP_MAC_BT);
    if (err != ESP_OK) {
        vSemaphoreDelete(s_ble.mutex);
        s_ble.mutex = NULL;
        return err;
    }
    (void)snprintf(s_device_name, sizeof(s_device_name), "OpenCode-%02X%02X%02X", mac[3],
                   mac[4], mac[5]);
    {
        char serial[13];

        (void)snprintf(serial, sizeof(serial), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1],
                       mac[2], mac[3], mac[4], mac[5]);
        (void)badge_tc_build_identity(serial, "OpenCode", true, s_tc_identity,
                                      sizeof(s_tc_identity));
    }
    badge_tc_frame_parser_init(&s_tc_parser);
    badge_tc_image_stream_init(&s_tc_image_stream, badge_tc_image_data, NULL);
    badge_png_stream_init(&s_tc_png_stream, NULL);
    s_tc_image_kind = BADGE_TC_IMAGE_UNKNOWN;
    s_tc_image_probe_len = 0U;

    rc = badge_ble_lifecycle_init(&lifecycle_ops, &retry_safe);
    if (rc != 0) {
        if (!retry_safe) {
            s_ble.init_rollback_blocked = true;
            return badge_ble_error(rc);
        }
        vSemaphoreDelete(s_ble.mutex);
        s_ble.mutex = NULL;
        s_ble.event_cb = NULL;
        s_ble.event_context = NULL;
        return badge_ble_error(rc);
    }

    ble_store_config_init();
    s_ble.initialized = true;
    return ESP_OK;
}

esp_err_t badge_ble_start(void)
{
    bool launch_host;
    bool advertise;

    if (!s_ble.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (s_ble.stop_pending) {
        xSemaphoreGive(s_ble.mutex);
        return ESP_ERR_INVALID_STATE;
    }
    s_ble.start_requested = true;
    ++s_ble.advertising_epoch;
    launch_host = !s_ble.host_running;
    if (launch_host) {
        s_ble.host_running = true;
    }
    advertise = s_ble.host_synced;
    xSemaphoreGive(s_ble.mutex);

    if (launch_host) {
        nimble_port_freertos_init(badge_host_task);
        return ESP_OK;
    }
    if (advertise) {
        badge_schedule_adv_work();
    }
    return ESP_OK;
}

esp_err_t badge_ble_stop(void)
{
    uint16_t conn_handle;
    int rc = 0;

    if (!s_ble.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (s_ble.stop_pending) {
        xSemaphoreGive(s_ble.mutex);
        return ESP_ERR_INVALID_STATE;
    }
    s_ble.stop_pending = true;
    ++s_ble.advertising_epoch;
    conn_handle = s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE
                      ? s_ble.conn_handle
                      : s_ble.rejecting_conn_handle;
    s_ble.stopping_conn_handle = conn_handle;
    xSemaphoreGive(s_ble.mutex);

    if (conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        rc = ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (rc == 0) {
        s_ble.start_requested = false;
        ++s_ble.connection_generation;
        s_ble.encrypted = false;
        s_ble.secure = false;
        s_ble.notify_subscribed = false;
        s_ble.subscription_generation = 0;
        s_ble.tc_notify_subscribed = false;
        s_ble.tc_pending_reply = false;
    } else if (s_ble.stopping_conn_handle == conn_handle) {
        s_ble.stopping_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    }
    s_ble.stop_pending = false;
    ++s_ble.advertising_epoch;
    xSemaphoreGive(s_ble.mutex);
    badge_schedule_adv_work();
    return rc == 0 ? ESP_OK : badge_ble_error(rc);
}

static esp_err_t badge_ble_send_internal(const char *data, size_t length,
                                         bool require_generation,
                                         uint32_t expected_generation)
{
    uint16_t conn_handle;
    size_t fragment_size;
    size_t offset = 0;
    esp_err_t result = ESP_OK;

    if (data == NULL && length != 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_ble.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    conn_handle = s_ble.conn_handle;
    if (require_generation
            ? !badge_ble_tx_generation_matches(
                  badge_ble_transport_available(s_ble.start_requested,
                                                s_ble.stop_pending),
                  s_ble.secure,
                  s_ble.notify_subscribed,
                  conn_handle != BLE_HS_CONN_HANDLE_NONE,
                  expected_generation, s_ble.connection_generation,
                  s_ble.subscription_generation)
            : (!badge_ble_transport_available(s_ble.start_requested,
                                              s_ble.stop_pending) ||
               conn_handle == BLE_HS_CONN_HANDLE_NONE || !s_ble.secure ||
               !s_ble.notify_subscribed ||
               s_ble.subscription_generation != s_ble.connection_generation)) {
        xSemaphoreGive(s_ble.mutex);
        return ESP_ERR_INVALID_STATE;
    }

    fragment_size = badge_ble_tx_fragment_size(ble_att_mtu(conn_handle));
    if (fragment_size == 0U) {
        xSemaphoreGive(s_ble.mutex);
        return ESP_ERR_INVALID_STATE;
    }

    while (offset < length) {
        struct os_mbuf *mbuf;
        size_t chunk = length - offset;
        int rc;

        if (chunk > fragment_size) {
            chunk = fragment_size;
        }
        memcpy(s_tx_scratch, data + offset, chunk);
        mbuf = ble_hs_mbuf_from_flat(s_tx_scratch, (uint16_t)chunk);
        if (mbuf == NULL) {
            result = ESP_ERR_NO_MEM;
            break;
        }
        rc = ble_gatts_notify_custom(conn_handle, s_tx_value_handle, mbuf);
        if (rc != 0) {
            result = badge_ble_error(rc);
            break;
        }
        offset += chunk;
    }

    xSemaphoreGive(s_ble.mutex);
    return result;
}

esp_err_t badge_ble_send(const char *data, size_t length)
{
    return badge_ble_send_internal(data, length, false, 0);
}

esp_err_t badge_ble_send_for_generation(const char *data, size_t length,
                                        uint32_t expected_generation)
{
    return badge_ble_send_internal(data, length, true, expected_generation);
}

esp_err_t badge_ble_workcard_reply(uint32_t expected_generation, uint8_t type, uint8_t status)
{
    uint16_t conn_handle;
    uint8_t reply[2];
    struct os_mbuf *mbuf;
    int rc;

    if (!s_ble.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    reply[0] = type;
    reply[1] = status;

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    if (!badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending) ||
        !s_ble.tc_notify_subscribed ||
        s_ble.conn_handle == BLE_HS_CONN_HANDLE_NONE ||
        expected_generation != s_ble.connection_generation) {
        xSemaphoreGive(s_ble.mutex);
        return ESP_ERR_INVALID_STATE;
    }
    conn_handle = s_ble.conn_handle;
    mbuf = ble_hs_mbuf_from_flat(reply, sizeof(reply));
    if (mbuf == NULL) {
        xSemaphoreGive(s_ble.mutex);
        return ESP_ERR_NO_MEM;
    }
    rc = ble_gatts_notify_custom(conn_handle, s_tc_notify_value_handle, mbuf);
    s_ble.tc_pending_reply = false;
    xSemaphoreGive(s_ble.mutex);
    return rc == 0 ? ESP_OK : badge_ble_error(rc);
}

bool badge_ble_is_generation_secure(uint32_t expected_generation)
{
    bool matches;

    if (!s_ble.initialized) {
        return false;
    }
    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    matches = badge_ble_transport_available(s_ble.start_requested, s_ble.stop_pending) &&
              s_ble.secure && s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE &&
              expected_generation == s_ble.connection_generation;
    xSemaphoreGive(s_ble.mutex);
    return matches;
}

bool badge_ble_is_connected(void)
{
    bool connected;

    if (!s_ble.initialized) {
        return false;
    }
    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    connected = badge_ble_transport_available(s_ble.start_requested,
                                              s_ble.stop_pending) &&
                s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE;
    xSemaphoreGive(s_ble.mutex);
    return connected;
}

bool badge_ble_is_encrypted(void)
{
    bool encrypted;

    if (!s_ble.initialized) {
        return false;
    }
    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    encrypted = badge_ble_transport_available(s_ble.start_requested,
                                              s_ble.stop_pending) &&
                s_ble.encrypted;
    xSemaphoreGive(s_ble.mutex);
    return encrypted;
}

esp_err_t badge_ble_delete_bonds(void)
{
    uint16_t conn_handle;
    bool launch_host;
    bool new_request;
    bool reset_attempts;

    if (!s_ble.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_ble.mutex, portMAX_DELAY);
    new_request = badge_ble_delete_request_is_new(s_ble.delete_bonds_pending,
                                                   s_ble.delete_final_reported);
    reset_attempts = badge_ble_delete_request_resets_attempts(s_ble.delete_bonds_pending,
                                                               s_ble.delete_final_reported);
    s_ble.delete_bonds_pending = true;
    ++s_ble.advertising_epoch;
    ++s_ble.connection_generation;
    s_ble.encrypted = false;
    s_ble.secure = false;
    s_ble.notify_subscribed = false;
    s_ble.subscription_generation = 0;
    s_ble.tc_notify_subscribed = false;
    s_ble.tc_pending_reply = false;
    if (reset_attempts) {
        s_ble.delete_bonds_result = 0;
        s_ble.delete_attempts = 0;
        s_ble.delete_final_reported = false;
    }
    if (new_request) {
        s_ble.delete_snapshot_ready = false;
        s_ble.delete_peer_count = 0;
    }
    conn_handle = s_ble.conn_handle != BLE_HS_CONN_HANDLE_NONE
                      ? s_ble.conn_handle
                      : s_ble.rejecting_conn_handle;
    launch_host = !s_ble.host_running;
    if (launch_host) {
        s_ble.host_running = true;
    }
    xSemaphoreGive(s_ble.mutex);
    ble_npl_callout_stop(&s_bond_retry_callout);

    if (launch_host) {
        nimble_port_freertos_init(badge_host_task);
    }

    if (conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        int terminate_rc = ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        if (terminate_rc != 0) {
            badge_schedule_bond_work();
        }
        return ESP_OK;
    }

    badge_schedule_bond_work();
    return ESP_OK;
}

#endif
