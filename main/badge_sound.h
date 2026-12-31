// Small local sound engine for the Music, Radio and SOS apps.
// Generates 16 kHz mono PCM for the ES8311 codec on a dedicated task so the
// application/LVGL loop never blocks on I2S writes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "badge_state.h"

void badge_sound_init(void);
/* Switches the generated sound. Safe to call from the application task. */
void badge_sound_set(badge_sound_t mode, uint8_t track);
bool badge_sound_ready(void);

const char *badge_sound_track_name(uint8_t track);
const char *badge_sound_station_name(uint8_t station);
