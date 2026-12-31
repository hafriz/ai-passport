// Persistent local UI preferences (currently screen brightness).
#pragma once

#include <stdint.h>

void badge_prefs_init(void);
uint8_t badge_prefs_brightness_level(void);
void badge_prefs_set_brightness_level(uint8_t level);
