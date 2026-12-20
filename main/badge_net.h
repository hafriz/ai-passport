// Wi-Fi station + OpenCode HTTP polling task.
// The task owns the network state machine and calls the event callback from
// its own task context; callbacks must only enqueue work (no LVGL access).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "badge_types.h"

typedef void (*badge_net_event_cb_t)(void *context, uint8_t state,
                                     const badge_snapshot_t *snapshot);

esp_err_t badge_net_start(badge_net_event_cb_t callback, void *context);

/* Wakes the network task to pick up changed badge_settings. */
void badge_net_apply_settings(void);
