// Persistent full-screen album photo stored on a dedicated SPIFFS partition.
// The AI Passport app sends a 240x320 baseline JPEG; LVGL's TJPGD decoder
// streams it from the file on demand, so the image is never held in RAM.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BADGE_ALBUM_PATH "/album/fullscreen.jpg"
#define BADGE_ALBUM_TMP_PATH "/album/fullscreen.tmp"
#define BADGE_ALBUM_LVGL_SRC "S:/album/fullscreen.jpg"

void badge_album_init(void);
bool badge_album_available(void);
uint32_t badge_album_revision(void);

/* Streams an incoming JPEG into the temporary file. */
bool badge_album_stream_begin(size_t expected_length);
bool badge_album_stream_write(const uint8_t *data, size_t length);
/* Closes and validates the temporary JPEG. Returns BADGE_TC_STATUS_* only;
 * commit renames the validated temporary file into place. */
uint8_t badge_album_stream_finish(void);
uint8_t badge_album_commit(void);
void badge_album_abort_stream(void);
