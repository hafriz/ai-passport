// Pure prayer-time calculation for the Solat tile.
// Uses the local-time epoch (UTC shifted by the timezone offset) and NOAA
// solar position equations. Default method: Fajr 20 deg, Isha 18 deg
// (commonly used in Malaysia). No ESP-IDF or LVGL dependencies.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t fajr;
    uint16_t sunrise;
    uint16_t dhuhr;
    uint16_t asr;
    uint16_t maghrib;
    uint16_t isha;
} badge_prayer_times_t;

#define BADGE_PRAYER_COUNT 5U

/* Calculates today's prayer times (minutes after local midnight) for the local
 * day containing local_epoch_seconds. Returns false for invalid coordinates. */
bool badge_prayer_calculate_day(uint32_t local_epoch_seconds, double latitude, double longitude,
                                int timezone_hours, badge_prayer_times_t *out);

/* Finds the next prayer among Fajr/Dhuhr/Asr/Maghrib/Isha. */
void badge_prayer_next(uint32_t local_epoch_seconds, double latitude, double longitude,
                       int timezone_hours, uint8_t *prayer_index, uint16_t *minutes_remaining,
                       badge_prayer_times_t *today);

uint16_t badge_prayer_minutes(const badge_prayer_times_t *times, uint8_t index);
const char *badge_prayer_name(uint8_t index);
