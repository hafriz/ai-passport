#include "badge_album.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_spiffs.h"

#include "badge_jpeg.h"
#include "badge_workcard.h"

#define ALBUM_HEADER_PROBE_BYTES 2048U

static const char *const TAG = "badge_album";
static uint8_t s_header_probe[ALBUM_HEADER_PROBE_BYTES];
static FILE *s_stream;
static size_t s_expected;
static size_t s_written;
static bool s_available;
static uint32_t s_revision;

void badge_album_init(void)
{
    const esp_vfs_spiffs_conf_t conf = {
        .base_path = "/album",
        .partition_label = "album",
        .max_files = 2,
        .format_if_mount_failed = true,
    };
    esp_err_t err;
    FILE *file;

    s_stream = NULL;
    s_expected = 0U;
    s_written = 0U;
    s_available = false;
    s_revision = 0U;

    err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "album FS mount failed: %s", esp_err_to_name(err));
        return;
    }
    (void)remove(BADGE_ALBUM_TMP_PATH);
    file = fopen(BADGE_ALBUM_PATH, "rb");
    if (file != NULL) {
        long size;

        (void)fseek(file, 0, SEEK_END);
        size = ftell(file);
        fclose(file);
        s_available = true;
        s_revision = 1U;
        ESP_LOGI(TAG, "album file ready (%ld bytes)", size);
    } else {
        ESP_LOGI(TAG, "album FS mounted, no album file yet");
    }
}

bool badge_album_available(void)
{
    return s_available;
}

uint32_t badge_album_revision(void)
{
    return s_revision;
}

void badge_album_abort_stream(void)
{
    if (s_stream != NULL) {
        fclose(s_stream);
        s_stream = NULL;
    }
    (void)remove(BADGE_ALBUM_TMP_PATH);
    s_expected = 0U;
    s_written = 0U;
}

bool badge_album_stream_begin(size_t expected_length)
{
    badge_album_abort_stream();
    if (expected_length == 0U || expected_length > BADGE_TC_IMAGE_MAX) {
        return false;
    }
    s_stream = fopen(BADGE_ALBUM_TMP_PATH, "wb");
    if (s_stream == NULL) {
        ESP_LOGW(TAG, "album temp file open failed");
        return false;
    }
    s_expected = expected_length;
    s_written = 0U;
    return true;
}

bool badge_album_stream_write(const uint8_t *data, size_t length)
{
    if (s_stream == NULL || data == NULL) {
        return false;
    }
    if (length > s_expected - s_written) {
        return false;
    }
    if (length > 0U && fwrite(data, 1U, length, s_stream) != length) {
        ESP_LOGW(TAG, "album temp write failed");
        return false;
    }
    s_written += length;
    return true;
}

uint8_t badge_album_stream_finish(void)
{
    FILE *file = s_stream;
    size_t header_length;

    if (file == NULL) {
        return BADGE_TC_STATUS_DECODE;
    }
    s_stream = NULL;
    if (fclose(file) != 0) {
        (void)remove(BADGE_ALBUM_TMP_PATH);
        return BADGE_TC_STATUS_STORAGE;
    }
    if (s_written != s_expected) {
        (void)remove(BADGE_ALBUM_TMP_PATH);
        return BADGE_TC_STATUS_IMAGE_INCOMPLETE;
    }
    file = fopen(BADGE_ALBUM_TMP_PATH, "rb");
    if (file == NULL) {
        return BADGE_TC_STATUS_STORAGE;
    }
    header_length = fread(s_header_probe, 1U, sizeof(s_header_probe), file);
    fclose(file);
    if (!badge_jpeg_check_album(s_header_probe, header_length)) {
        ESP_LOGW(TAG, "album JPEG is not 240x320 baseline (%u header bytes)",
                 (unsigned)header_length);
        (void)remove(BADGE_ALBUM_TMP_PATH);
        return BADGE_TC_STATUS_DECODE;
    }
    ESP_LOGI(TAG, "album JPEG stored (%u bytes)", (unsigned)s_expected);
    return BADGE_TC_STATUS_DONE;
}

uint8_t badge_album_commit(void)
{
    if (rename(BADGE_ALBUM_TMP_PATH, BADGE_ALBUM_PATH) != 0) {
        (void)remove(BADGE_ALBUM_PATH);
        if (rename(BADGE_ALBUM_TMP_PATH, BADGE_ALBUM_PATH) != 0) {
            ESP_LOGW(TAG, "album rename failed");
            (void)remove(BADGE_ALBUM_TMP_PATH);
            return BADGE_TC_STATUS_STORAGE;
        }
    }
    ESP_LOGI(TAG, "album committed as %s", BADGE_ALBUM_PATH);
    s_available = true;
    ++s_revision;
    if (s_revision == 0U) {
        s_revision = 1U;
    }
    return BADGE_TC_STATUS_DONE;
}
