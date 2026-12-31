#include "badge_state.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

static uint64_t elapsed_since(uint64_t now_ms, uint64_t then_ms)
{
    return now_ms >= then_ms ? now_ms - then_ms : 0U;
}

static uint8_t brightness_percent_for(uint8_t level)
{
    static const uint8_t levels[BADGE_BRIGHTNESS_LEVEL_COUNT] = {25U, 50U, 75U, 100U};

    if (level >= BADGE_BRIGHTNESS_LEVEL_COUNT) {
        level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;
    }
    return levels[level];
}

uint8_t badge_brightness_percent(uint8_t level)
{
    return brightness_percent_for(level);
}

static void set_power(badge_state_t *state, badge_power_t power, badge_action_t *action)
{
    uint8_t level;

    if (state->power == power) {
        return;
    }
    state->power = power;
    if (power == BADGE_POWER_ON) {
        level = brightness_percent_for(state->brightness_level);
    } else if (power == BADGE_POWER_DIM) {
        level = BADGE_BACKLIGHT_DIM;
    } else {
        level = BADGE_BACKLIGHT_OFF;
    }
    if (action != NULL) {
        action->update_backlight = true;
        action->backlight = level;
    }
}

static badge_sound_t active_sound(const badge_state_t *state)
{
    if (state->sos_active) {
        return BADGE_SOUND_SOS;
    }
    if (state->music_playing) {
        return BADGE_SOUND_MUSIC;
    }
    if (state->radio_playing) {
        return BADGE_SOUND_RADIO;
    }
    return BADGE_SOUND_OFF;
}

static void emit_audio(badge_state_t *state, badge_action_t *action)
{
    if (action == NULL) {
        return;
    }
    action->update_audio = true;
    action->audio_mode = active_sound(state);
    if (action->audio_mode == BADGE_SOUND_MUSIC) {
        action->audio_track = state->music_track;
    } else if (action->audio_mode == BADGE_SOUND_RADIO) {
        action->audio_track = state->radio_station;
    } else {
        action->audio_track = 0U;
    }
}

static void stop_audio(badge_state_t *state, badge_action_t *action)
{
    if (state->sos_active || state->music_playing || state->radio_playing) {
        state->sos_active = false;
        state->music_playing = false;
        state->radio_playing = false;
        emit_audio(state, action);
    }
}

static void cycle_brightness(badge_state_t *state, int delta, badge_action_t *action)
{
    int level = (int)state->brightness_level + delta;

    if (level < 0) {
        level = 0;
    }
    if (level >= (int)BADGE_BRIGHTNESS_LEVEL_COUNT) {
        level = (int)BADGE_BRIGHTNESS_LEVEL_COUNT - 1;
    }
    if ((uint8_t)level == state->brightness_level) {
        return;
    }
    state->brightness_level = (uint8_t)level;
    if (state->power == BADGE_POWER_ON && action != NULL) {
        action->update_backlight = true;
        action->backlight = brightness_percent_for(state->brightness_level);
    }
}

static void wake_screen(badge_state_t *state, uint64_t now_ms, badge_action_t *action)
{
    state->last_activity_ms = now_ms;
    set_power(state, BADGE_POWER_ON, action);
}

void badge_state_init(badge_state_t *state, uint64_t now_ms)
{
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->screen = BADGE_SCREEN_LAUNCHER;
    state->power = BADGE_POWER_ON;
    state->launcher_index = 0U;
    state->brightness_level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;
    state->remote_index = 0U;
    state->ai_page = 0U;
    state->ai_page_count = 1U;
    state->last_activity_ms = now_ms;
    state->net_state = BADGE_NET_DISABLED;
    state->sleep_min = BADGE_SLEEP_MIN_DEFAULT;
    (void)snprintf(state->profile.name, sizeof(state->profile.name), "Your Name");
    (void)snprintf(state->profile.title, sizeof(state->profile.title), "Designation");
    (void)snprintf(state->profile.email, sizeof(state->profile.email), "you@example.com");
}

void badge_state_set_ble_ready(badge_state_t *state, bool ready)
{
    if (state != NULL) {
        state->ble_ready = ready;
    }
}

void badge_state_set_sleep_min(badge_state_t *state, uint32_t minutes)
{
    if (state != NULL) {
        state->sleep_min = minutes;
    }
}

void badge_state_set_brightness_level(badge_state_t *state, uint8_t level)
{
    if (state == NULL) {
        return;
    }
    if (level >= BADGE_BRIGHTNESS_LEVEL_COUNT) {
        level = BADGE_BRIGHTNESS_LEVEL_COUNT - 1U;
    }
    state->brightness_level = level;
}

void badge_state_set_ai_pages(badge_state_t *state, uint8_t pages)
{
    if (state == NULL) {
        return;
    }
    if (pages == 0U) {
        pages = 1U;
    }
    if (pages > BADGE_AI_MAX_PAGES) {
        pages = BADGE_AI_MAX_PAGES;
    }
    state->ai_page_count = pages;
    if (state->ai_page >= pages) {
        state->ai_page = (uint8_t)(pages - 1U);
    }
}

void badge_state_set_clock(badge_state_t *state, uint32_t epoch_seconds, uint64_t now_ms)
{
    if (state == NULL || epoch_seconds == 0U) {
        return;
    }
    state->clock_epoch = epoch_seconds;
    state->clock_ms = now_ms;
    state->clock_valid = true;
}

void badge_state_apply(badge_state_t *state, const badge_event_t *event, uint64_t now_ms,
                       badge_action_t *action)
{
    if (state == NULL || event == NULL) {
        return;
    }
    if (action != NULL) {
        memset(action, 0, sizeof(*action));
    }

    switch (event->type) {
    case BADGE_EVENT_TICK:
        if (state->passkey_visible) {
            if (elapsed_since(now_ms, state->passkey_ms) > BADGE_PASSKEY_TIMEOUT_MS) {
                state->passkey_visible = false;
            } else {
                state->last_activity_ms = now_ms;
                set_power(state, BADGE_POWER_ON, action);
            }
        }
        if (!state->passkey_visible) {
            uint64_t idle_ms = elapsed_since(now_ms, state->last_activity_ms);
            uint64_t off_after_ms = (uint64_t)state->sleep_min * 60000ULL;

            if (state->power != BADGE_POWER_OFF && state->sleep_min > 0U &&
                idle_ms >= off_after_ms) {
                set_power(state, BADGE_POWER_OFF, action);
            } else if (state->power == BADGE_POWER_ON &&
                       idle_ms >= BADGE_DIM_AFTER_MS) {
                set_power(state, BADGE_POWER_DIM, action);
            }
        }
        break;

    case BADGE_EVENT_KEY_UP:
    case BADGE_EVENT_KEY_DOWN:
    case BADGE_EVENT_KEY_OK:
        if (state->power != BADGE_POWER_ON) {
            wake_screen(state, now_ms, action);
            break;
        }
        state->last_activity_ms = now_ms;
        if (state->screen == BADGE_SCREEN_LAUNCHER) {
            if (event->type == BADGE_EVENT_KEY_UP) {
                state->launcher_index = (uint8_t)((state->launcher_index + BADGE_TILE_COUNT - 1) %
                                                  BADGE_TILE_COUNT);
            } else if (event->type == BADGE_EVENT_KEY_DOWN) {
                state->launcher_index = (uint8_t)((state->launcher_index + 1) % BADGE_TILE_COUNT);
            } else {
                state->screen = (badge_screen_t)(state->launcher_index + 1U);
            }
        } else if (event->type == BADGE_EVENT_KEY_UP) {
            switch (state->screen) {
            case BADGE_SCREEN_DISPLAY:
                cycle_brightness(state, 1, action);
                break;
            case BADGE_SCREEN_MUSIC:
                state->music_track = (uint8_t)((state->music_track + BADGE_MUSIC_TRACK_COUNT - 1) %
                                               BADGE_MUSIC_TRACK_COUNT);
                if (state->music_playing) {
                    emit_audio(state, action);
                }
                break;
            case BADGE_SCREEN_RADIO:
                state->radio_station =
                    (uint8_t)((state->radio_station + BADGE_RADIO_STATION_COUNT - 1) %
                              BADGE_RADIO_STATION_COUNT);
                if (state->radio_playing) {
                    emit_audio(state, action);
                }
                break;
            case BADGE_SCREEN_REMOTE:
                state->remote_index =
                    (uint8_t)((state->remote_index + BADGE_REMOTE_ITEM_COUNT - 1) %
                              BADGE_REMOTE_ITEM_COUNT);
                break;
            case BADGE_SCREEN_AI:
                if (state->ai_page > 0U) {
                    --state->ai_page;
                }
                break;
            default:
                break;
            }
        } else if (event->type == BADGE_EVENT_KEY_DOWN) {
            switch (state->screen) {
            case BADGE_SCREEN_DISPLAY:
                cycle_brightness(state, -1, action);
                break;
            case BADGE_SCREEN_MUSIC:
                state->music_track = (uint8_t)((state->music_track + 1) %
                                               BADGE_MUSIC_TRACK_COUNT);
                if (state->music_playing) {
                    emit_audio(state, action);
                }
                break;
            case BADGE_SCREEN_RADIO:
                state->radio_station = (uint8_t)((state->radio_station + 1) %
                                                 BADGE_RADIO_STATION_COUNT);
                if (state->radio_playing) {
                    emit_audio(state, action);
                }
                break;
            case BADGE_SCREEN_REMOTE:
                state->remote_index = (uint8_t)((state->remote_index + 1) %
                                                BADGE_REMOTE_ITEM_COUNT);
                break;
            case BADGE_SCREEN_AI:
                if ((uint8_t)(state->ai_page + 1U) < state->ai_page_count) {
                    ++state->ai_page;
                }
                break;
            default:
                break;
            }
        } else {
            switch (state->screen) {
            case BADGE_SCREEN_DISPLAY:
                state->brightness_level = (uint8_t)((state->brightness_level + 1U) %
                                                    BADGE_BRIGHTNESS_LEVEL_COUNT);
                if (action != NULL && state->power == BADGE_POWER_ON) {
                    action->update_backlight = true;
                    action->backlight = brightness_percent_for(state->brightness_level);
                }
                break;
            case BADGE_SCREEN_SOS:
                state->sos_active = !state->sos_active;
                emit_audio(state, action);
                break;
            case BADGE_SCREEN_MUSIC:
                if (!state->music_playing) {
                    state->radio_playing = false;
                }
                state->music_playing = !state->music_playing;
                emit_audio(state, action);
                break;
            case BADGE_SCREEN_RADIO:
                if (!state->radio_playing) {
                    state->music_playing = false;
                }
                state->radio_playing = !state->radio_playing;
                emit_audio(state, action);
                break;
            case BADGE_SCREEN_REMOTE:
                if (state->remote_index == 0U) {
                    state->refresh_until_ms = now_ms + BADGE_REFRESH_TOAST_MS;
                    if (action != NULL) {
                        action->send_refresh = true;
                    }
                } else {
                    set_power(state, BADGE_POWER_OFF, action);
                }
                break;
            case BADGE_SCREEN_CAMERA:
                state->screen = BADGE_SCREEN_ALBUM;
                break;
            default:
                break;
            }
        }
        break;

    case BADGE_EVENT_KEY_OK_LONG:
        if (state->passkey_visible) {
            wake_screen(state, now_ms, action);
            break;
        }
        if (state->power != BADGE_POWER_ON) {
            wake_screen(state, now_ms, action);
        } else if (state->screen != BADGE_SCREEN_LAUNCHER) {
            state->last_activity_ms = now_ms;
            stop_audio(state, action);
            state->screen = BADGE_SCREEN_LAUNCHER;
        } else {
            state->last_activity_ms = now_ms;
            set_power(state, BADGE_POWER_OFF, action);
        }
        break;

    case BADGE_EVENT_SNAPSHOT:
    case BADGE_EVENT_SNAPSHOT_LOCAL:
        state->snapshot = event->data.snapshot;
        state->has_snapshot = true;
        state->snapshot_ms = now_ms;
        state->snapshot_seq = event->data.snapshot.seq;
        if (event->data.snapshot.host_time > 0U) {
            badge_state_set_clock(state, event->data.snapshot.host_time, now_ms);
        }
        if (event->type == BADGE_EVENT_SNAPSHOT && action != NULL) {
            action->send_ack = true;
            action->ack_seq = event->data.snapshot.seq;
        }
        break;

    case BADGE_EVENT_BLE_CONNECTED:
        state->ble_connected = true;
        state->ble_secure = false;
        state->passkey_visible = false;
        break;

    case BADGE_EVENT_BLE_DISCONNECTED:
        state->ble_connected = false;
        state->ble_secure = false;
        state->passkey_visible = false;
        break;

    case BADGE_EVENT_BLE_PASSKEY:
        state->ble_connected = true;
        state->ble_secure = false;
        state->passkey_visible = true;
        state->passkey = event->data.passkey % 1000000U;
        state->passkey_ms = now_ms;
        wake_screen(state, now_ms, action);
        break;

    case BADGE_EVENT_BLE_SECURE:
        state->ble_connected = true;
        state->ble_secure = true;
        state->passkey_visible = false;
        if (action != NULL) {
            action->send_hello = true;
        }
        break;

    case BADGE_EVENT_BLE_UNSECURE:
        state->ble_secure = false;
        state->passkey_visible = false;
        break;

    case BADGE_EVENT_PROFILE:
        state->profile = event->data.profile;
        state->profile.name[sizeof(state->profile.name) - 1U] = '\0';
        state->profile.title[sizeof(state->profile.title) - 1U] = '\0';
        state->profile.email[sizeof(state->profile.email) - 1U] = '\0';
        wake_screen(state, now_ms, action);
        break;

    case BADGE_EVENT_ALBUM:
        stop_audio(state, action);
        state->screen = BADGE_SCREEN_ALBUM;
        wake_screen(state, now_ms, action);
        break;

    case BADGE_EVENT_AI:
        stop_audio(state, action);
        state->ai_page = 0U;
        state->screen = BADGE_SCREEN_AI;
        wake_screen(state, now_ms, action);
        break;

    case BADGE_EVENT_NET_STATE:
        state->net_state = event->data.net_state <= (uint8_t)BADGE_NET_ERROR
                               ? event->data.net_state
                               : (uint8_t)BADGE_NET_DISABLED;
        break;

    default:
        break;
    }
}

uint8_t badge_battery_bucket_for(uint8_t percent)
{
    if (percent < 20U) {
        return BADGE_BATTERY_LOW;
    }
    if (percent < 50U) {
        return BADGE_BATTERY_WARN;
    }
    return BADGE_BATTERY_GOOD;
}

static uint32_t saturating_add_u32(uint32_t value, uint64_t delta)
{
    if (delta >= (uint64_t)(UINT32_MAX - value)) {
        return UINT32_MAX;
    }
    return value + (uint32_t)delta;
}

void badge_state_view(const badge_state_t *state, uint64_t now_ms,
                      const badge_battery_input_t *battery, badge_view_t *view)
{
    uint64_t snap_elapsed_ms;
    uint8_t i;

    if (state == NULL || view == NULL) {
        return;
    }
    memset(view, 0, sizeof(*view));
    view->screen = state->screen;
    view->power = state->power;
    view->passkey_visible = state->passkey_visible;
    view->passkey = state->passkey;
    view->refresh_active = now_ms < state->refresh_until_ms;
    view->has_snapshot = state->has_snapshot;
    view->ble_ready = state->ble_ready;
    view->ble_connected = state->ble_connected;
    view->ble_secure = state->ble_secure;
    view->net_state = state->net_state;
    view->launcher_index = state->launcher_index;
    view->brightness_level = state->brightness_level;
    view->brightness_percent = brightness_percent_for(state->brightness_level);
    view->sleep_min = state->sleep_min;
    view->music_track = state->music_track;
    view->music_playing = state->music_playing;
    view->radio_station = state->radio_station;
    view->radio_playing = state->radio_playing;
    view->sos_active = state->sos_active;
    view->remote_index = state->remote_index;
    view->ai_page = state->ai_page;
    view->ai_page_count = state->ai_page_count;
    view->clock_valid = state->clock_valid;
    if (state->clock_valid) {
        uint32_t elapsed_s = (uint32_t)(elapsed_since(now_ms, state->clock_ms) / 1000ULL);

        view->clock_local_epoch = saturating_add_u32(state->clock_epoch, elapsed_s);
        view->clock_local_epoch = saturating_add_u32(view->clock_local_epoch,
                                                     BADGE_CLOCK_TZ_OFFSET_SECONDS);
    }
    view->profile = state->profile;
    view->profile.name[sizeof(view->profile.name) - 1U] = '\0';
    view->profile.title[sizeof(view->profile.title) - 1U] = '\0';
    view->profile.email[sizeof(view->profile.email) - 1U] = '\0';

    if (!state->ble_ready) {
        view->link = BADGE_LINK_UNAVAILABLE;
    } else if (state->ble_connected && state->ble_secure) {
        view->link = BADGE_LINK_SECURE;
    } else if (state->ble_connected) {
        view->link = BADGE_LINK_PAIRING;
    } else {
        view->link = BADGE_LINK_ADVERTISING;
    }

    if (battery != NULL && battery->available && battery->percent <= 100U) {
        view->battery_available = true;
        view->battery_percent = battery->percent;
        view->battery_bucket = (badge_battery_bucket_t)badge_battery_bucket_for(battery->percent);
    } else {
        view->battery_available = false;
        view->battery_percent = 0U;
        view->battery_bucket = BADGE_BATTERY_UNAVAILABLE;
    }

    snap_elapsed_ms = elapsed_since(now_ms, state->snapshot_ms);
    view->snapshot_age_s = (uint32_t)(snap_elapsed_ms / 1000ULL);
    view->stale = !state->has_snapshot || snap_elapsed_ms > BADGE_STALE_MS;
    view->overall = view->stale ||
                            (view->link != BADGE_LINK_SECURE &&
                             view->net_state != BADGE_NET_CONNECTED)
                        ? (uint8_t)BADGE_OVERALL_OFFLINE
                        : badge_overall_from_u8(state->snapshot.overall);
    if (view->overall > (uint8_t)BADGE_OVERALL_WAITING) {
        view->overall = BADGE_OVERALL_OFFLINE;
    }

    if (state->has_snapshot) {
        const badge_snapshot_t *snap = &state->snapshot;
        uint32_t elapsed_s = (uint32_t)(snap_elapsed_ms / 1000ULL);

        memcpy(view->host, snap->host, sizeof(view->host));
        memcpy(view->oc_version, snap->oc_version, sizeof(view->oc_version));
        view->seq = state->snapshot_seq;
        view->busy_count = snap->busy_count;
        view->idle_count = snap->idle_count;
        view->total_sessions = snap->total_sessions;
        view->total_tokens = snap->total_tokens;
        view->session_count = snap->session_count > BADGE_SESSION_MAX
                                  ? BADGE_SESSION_MAX
                                  : snap->session_count;
        view->prompt_count = snap->prompt_count > BADGE_PROMPT_MAX ? BADGE_PROMPT_MAX
                                                                   : snap->prompt_count;
        for (i = 0; i < view->session_count; ++i) {
            view->sessions[i] = snap->sessions[i];
            view->sessions[i].age_s = saturating_add_u32(snap->sessions[i].age_s, elapsed_s);
        }
        for (i = 0; i < view->prompt_count; ++i) {
            view->prompts[i] = snap->prompts[i];
        }
    }
    view->host[sizeof(view->host) - 1U] = '\0';
    view->oc_version[sizeof(view->oc_version) - 1U] = '\0';
}

void badge_format_age(uint32_t age_s, char *buffer, size_t capacity)
{
    if (buffer == NULL || capacity == 0U) {
        return;
    }
    if (age_s < 5U) {
        (void)snprintf(buffer, capacity, "now");
    } else if (age_s < 60U) {
        (void)snprintf(buffer, capacity, "%lus", (unsigned long)age_s);
    } else if (age_s < 3600U) {
        (void)snprintf(buffer, capacity, "%lum", (unsigned long)(age_s / 60U));
    } else if (age_s < 86400U) {
        (void)snprintf(buffer, capacity, "%luh", (unsigned long)(age_s / 3600U));
    } else {
        (void)snprintf(buffer, capacity, "%lud", (unsigned long)(age_s / 86400U));
    }
}

void badge_format_tokens(uint32_t tokens, char *buffer, size_t capacity)
{
    if (buffer == NULL || capacity == 0U) {
        return;
    }
    if (tokens < 1000U) {
        (void)snprintf(buffer, capacity, "%lu", (unsigned long)tokens);
    } else if (tokens < 1000000U) {
        (void)snprintf(buffer, capacity, "%lu.%luK", (unsigned long)(tokens / 1000U),
                       (unsigned long)((tokens % 1000U) / 100U));
    } else if (tokens < 1000000000U) {
        (void)snprintf(buffer, capacity, "%lu.%luM", (unsigned long)(tokens / 1000000U),
                       (unsigned long)((tokens % 1000000U) / 100000U));
    } else {
        (void)snprintf(buffer, capacity, "%lu.%luB", (unsigned long)(tokens / 1000000000U),
                       (unsigned long)((tokens % 1000000000U) / 100000000U));
    }
}

void badge_format_clock(uint32_t epoch_seconds, char *buffer, size_t capacity)
{
    uint32_t days;
    uint32_t secs;
    int64_t z;
    int64_t era;
    uint32_t doe;
    uint32_t yoe;
    unsigned year;
    uint32_t doy;
    uint32_t mp;
    uint32_t day;
    uint32_t month;
    unsigned hour;
    unsigned minute;

    if (buffer == NULL || capacity == 0U) {
        return;
    }
    days = epoch_seconds / 86400U;
    secs = epoch_seconds % 86400U;
    hour = secs / 3600U;
    minute = (secs % 3600U) / 60U;
    z = (int64_t)days + 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (uint32_t)(z - era * 146097);
    yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    year = yoe + (unsigned)era * 400U;
    doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    mp = (5U * doy + 2U) / 153U;
    day = doy - (153U * mp + 2U) / 5U + 1U;
    month = mp < 10U ? mp + 3U : mp - 9U;
    if (month <= 2U) {
        ++year;
    }
    (void)year;
    (void)snprintf(buffer, capacity, "%02u/%02u %02u:%02u", (unsigned)day,
                   (unsigned)month, hour, minute);
}

void badge_format_time(uint32_t epoch_seconds, char *buffer, size_t capacity)
{
    uint32_t secs = epoch_seconds % 86400U;

    if (buffer == NULL || capacity == 0U) {
        return;
    }
    (void)snprintf(buffer, capacity, "%02u:%02u", (unsigned)(secs / 3600U),
                   (unsigned)((secs % 3600U) / 60U));
}

void badge_format_date(uint32_t epoch_seconds, char *buffer, size_t capacity)
{
    uint32_t days = epoch_seconds / 86400U;
    int64_t z = (int64_t)days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    uint32_t doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    uint32_t mp = (5U * doy + 2U) / 153U;
    uint32_t day = doy - (153U * mp + 2U) / 5U + 1U;
    uint32_t month = mp < 10U ? mp + 3U : mp - 9U;

    if (buffer == NULL || capacity == 0U) {
        return;
    }
    (void)snprintf(buffer, capacity, "%02u/%02u", (unsigned)day, (unsigned)month);
}

void badge_format_weekday_date(uint32_t epoch_seconds, char *buffer, size_t capacity)
{
    static const char *const weekdays[7] = {
        "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed",
    };
    uint32_t day = epoch_seconds / 86400U;
    char date[12];

    if (buffer == NULL || capacity == 0U) {
        return;
    }
    badge_format_date(epoch_seconds, date, sizeof(date));
    (void)snprintf(buffer, capacity, "%s %s", weekdays[day % 7U], date);
}

const char *badge_overall_label(uint8_t overall)
{
    switch (overall) {
    case BADGE_OVERALL_IDLE:
        return "READY";
    case BADGE_OVERALL_WORKING:
        return "WORKING";
    case BADGE_OVERALL_WAITING:
        return "NEEDS YOU";
    default:
        return "OFFLINE";
    }
}

const char *badge_session_state_label(uint8_t state)
{
    switch (state) {
    case BADGE_SESSION_BUSY:
        return "RUNNING";
    case BADGE_SESSION_RETRY:
        return "RETRY";
    default:
        return "IDLE";
    }
}

const char *badge_prompt_kind_label(uint8_t kind)
{
    switch (kind) {
    case (uint8_t)BADGE_PROMPT_QUESTION:
        return "QUESTION";
    case (uint8_t)BADGE_PROMPT_UPTIME:
        return "UPTIME";
    default:
        return "PERMISSION";
    }
}

const char *badge_link_label(badge_link_t link)
{
    switch (link) {
    case BADGE_LINK_SECURE:
        return "SECURE";
    case BADGE_LINK_PAIRING:
        return "PAIRING";
    case BADGE_LINK_ADVERTISING:
        return "ADVERTISING";
    default:
        return "BLUETOOTH OFF";
    }
}

const char *badge_net_state_label(uint8_t state)
{
    switch (state) {
    case BADGE_NET_CONNECTED:
        return "CONNECTED";
    case BADGE_NET_CONNECTING:
        return "CONNECTING";
    case BADGE_NET_ERROR:
        return "ERROR";
    default:
        return "NOT SET";
    }
}
