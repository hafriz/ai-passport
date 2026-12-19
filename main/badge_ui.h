// Redesigned LVGL interface for the OpenCode Badge.
//
// All calls must run under bsp_lvgl_lock(); the application task owns every
// update so no button or BLE callback touches LVGL directly.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "badge_state.h"

/* Builds the screen and loads it. Returns false when the display cannot
 * allocate the widgets or the companion canvas. */
bool badge_ui_init(void);

/* Updates every widget from a view-model snapshot. Safe to call repeatedly;
 * labels are only rewritten when their text actually changed. */
void badge_ui_refresh(const badge_view_t *view, uint32_t frame);
