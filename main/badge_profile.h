// Persistent badge profile (name, designation, email and avatar) stored in NVS.
// Updated by TRAECARD config/image frames arriving from the AI Passport app.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_types.h"
#include "badge_workcard.h"

/* Loads the stored profile and avatar into RAM. Missing values keep the
 * built-in placeholders. Call after nvs_flash_init(). */
void badge_profile_init(void);

const badge_profile_text_t *badge_profile_text(void);
/* Auto screen-off time in minutes from the AI Passport app (0 disables). */
uint32_t badge_profile_sleep_min(void);
/* Epoch seconds from the AI Passport app (0 when never synced). */
uint32_t badge_profile_epoch(void);
const uint16_t *badge_profile_avatar_pixels(void);
/* Scratch buffer for decoding a new avatar in place without another 25 KB heap allocation. */
uint16_t *badge_profile_avatar_edit_buffer(void);
/* Restores the stored avatar after a failed decode/apply. */
void badge_profile_avatar_reload(void);
bool badge_profile_avatar_present(void);
uint32_t badge_profile_avatar_revision(void);

/* Applies a parsed config patch and persists it. Returns BADGE_TC_STATUS_DONE
 * or BADGE_TC_STATUS_STORAGE; RAM is only updated after NVS commit succeeds. */
uint8_t badge_profile_apply_config(const badge_tc_config_t *config);

/* Stores an already decoded RGB565 avatar bitmap (BADGE_AVATAR_SIZE squared
 * pixels) and updates the RAM bitmap. Returns BADGE_TC_STATUS_DONE or
 * BADGE_TC_STATUS_STORAGE. */
uint8_t badge_profile_apply_avatar(const uint16_t *pixels);
