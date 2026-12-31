#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "badge_jpeg.h"
#include "badge_json.h"
#include "badge_opencode.h"
#include "badge_png.h"
#include "badge_prayer.h"
#include "badge_protocol.h"
#include "badge_sprite.h"
#include "badge_state.h"
#include "badge_workcard.h"

static void test_protocol_parse_snapshot(void)
{
    static const char line[] =
        "{\"type\":\"snapshot\",\"v\":1,\"seq\":42,\"host\":\"desk-01\",\"oc\":\"1.2.3\","
        "\"time\":1700000000,\"overall\":3,\"busy\":1,\"idle\":2,\"total\":7,\"tokens\":12345,"
        "\"extra\":{\"nested\":[1,true,false,null,\"x\"]},"
        "\"sessions\":[{\"id\":\"ses_a\",\"title\":\"Fix \\\"badge\\\"\\nUI\",\"agent\":\"build\","
        "\"model\":\"gpt-5\",\"tool\":\"bash\",\"tokens\":900,\"updated\":1700000000,"
        "\"age\":12,\"state\":2},{\"id\":\"ses_b\",\"state\":1},{\"id\":\"ses_c\"},"
        "{\"id\":\"ses_d\"}],"
        "\"prompts\":[{\"id\":\"per_1\",\"session_id\":\"ses_a\",\"title\":\"run bash\",\"kind\":0},"
        "{\"id\":\"que_1\",\"session_id\":\"ses_b\",\"title\":\"Which \\u00e9?\",\"kind\":1}]}";
    badge_snapshot_t snapshot;

    assert(badge_protocol_parse_snapshot(line, strlen(line), &snapshot));
    assert(snapshot.seq == 42U);
    assert(strcmp(snapshot.host, "desk-01") == 0);
    assert(strcmp(snapshot.oc_version, "1.2.3") == 0);
    assert(snapshot.host_time == 1700000000U);
    assert(snapshot.overall == BADGE_OVERALL_WAITING);
    assert(snapshot.busy_count == 1U);
    assert(snapshot.idle_count == 2U);
    assert(snapshot.total_sessions == 7U);
    assert(snapshot.total_tokens == 12345U);
    assert(snapshot.session_count == BADGE_SESSION_MAX);
    assert(strcmp(snapshot.sessions[0].id, "ses_a") == 0);
    assert(strcmp(snapshot.sessions[0].title, "Fix \"badge\" UI") == 0);
    assert(strcmp(snapshot.sessions[0].agent, "build") == 0);
    assert(strcmp(snapshot.sessions[0].model, "gpt-5") == 0);
    assert(strcmp(snapshot.sessions[0].tool, "bash") == 0);
    assert(snapshot.sessions[0].tokens == 900U);
    assert(snapshot.sessions[0].updated_unix == 1700000000U);
    assert(snapshot.sessions[0].age_s == 12U);
    assert(snapshot.sessions[0].state == BADGE_SESSION_RETRY);
    assert(snapshot.sessions[1].state == BADGE_SESSION_BUSY);
    assert(snapshot.prompt_count == 2U);
    assert(strcmp(snapshot.prompts[0].id, "per_1") == 0);
    assert(strcmp(snapshot.prompts[0].session_id, "ses_a") == 0);
    assert(snapshot.prompts[0].kind == BADGE_PROMPT_PERMISSION);
    assert(snapshot.prompts[1].kind == BADGE_PROMPT_QUESTION);
    assert(strcmp(snapshot.prompts[1].title, "Which ??") == 0);
}

static void test_protocol_truncation_and_ascii(void)
{
    char line[1536];
    char title[64];
    badge_snapshot_t snapshot;

    memset(title, 'A', sizeof(title));
    title[sizeof(title) - 1U] = '\0';
    (void)snprintf(line, sizeof(line),
                   "{\"type\":\"snapshot\",\"v\":1,\"host\":\"h\\u00e9\\t!\\u0001\","
                   "\"sessions\":[{\"id\":\"s\",\"title\":\"%s\"}],"
                   "\"prompts\":[]}",
                   title);
    assert(badge_protocol_parse_snapshot(line, strlen(line), &snapshot));
    assert(strcmp(snapshot.host, "h? !?") == 0);
    assert(snapshot.session_count == 1U);
    assert(strlen(snapshot.sessions[0].title) == BADGE_SESSION_TITLE_MAX - 1U);
    assert(snapshot.sessions[0].title[BADGE_SESSION_TITLE_MAX - 1U] == '\0');
    assert(snapshot.overall == BADGE_OVERALL_OFFLINE);
}

static void test_protocol_rejects_invalid(void)
{
    badge_snapshot_t snapshot;
    static const char *const bad_lines[] = {
        "",
        "{}",
        "[]",
        "{\"type\":\"hello\",\"v\":1}",
        "{\"type\":\"snapshot\",\"v\":2}",
        "{\"type\":\"snapshot\",\"v\":1",
        "{\"type\":\"snapshot\",\"v\":1,\"overall\":1} trailing",
        "{\"type\":\"snapshot\",\"v\":1,\"overall\":\"idle\"}",
        "{\"type\":\"snapshot\",\"v\":1,\"sessions\":{}}",
        "{\"type\":\"snapshot\",\"v\":1,\"unknown\":tru}",
        "{\"type\":\"snapshot\",\"v\":1,\"bad\":\"\\uD800\"}",
    };
    size_t i;

    for (i = 0; i < sizeof(bad_lines) / sizeof(bad_lines[0]); ++i) {
        bool ok = badge_protocol_parse_snapshot(bad_lines[i], strlen(bad_lines[i]), &snapshot);
        if (ok) {
            fprintf(stderr, "unexpected accept for case %zu: %s\n", i, bad_lines[i]);
            assert(0);
        }
        assert(snapshot.session_count == 0U);
        assert(snapshot.prompt_count == 0U);
    }
    assert(!badge_protocol_parse_snapshot(NULL, 0U, &snapshot));
    assert(!badge_protocol_parse_snapshot("{}", 2U, NULL));
}

static void test_protocol_format(void)
{
    char buffer[128];
    size_t length;

    length = badge_protocol_format_hello(buffer, sizeof(buffer), "OpenCode-AB12", "1.0.0");
    assert(length == strlen(buffer));
    assert(strcmp(buffer, "{\"type\":\"hello\",\"v\":1,\"device\":\"OpenCode-AB12\",\"fw\":\"1.0.0\"}\n") ==
           0);
    assert(badge_protocol_format_hello(buffer, 8U, "x", "y") == 0U);

    length = badge_protocol_format_hello(buffer, sizeof(buffer), "A\"B\\C", "1");
    assert(length > 0U);
    assert(strstr(buffer, "\"device\":\"A\\\"B\\\\C\"") != NULL);

    length = badge_protocol_format_ack(buffer, sizeof(buffer), 42U);
    assert(length == strlen(buffer));
    assert(strcmp(buffer, "{\"type\":\"ack\",\"v\":1,\"seq\":42}\n") == 0);
    assert(badge_protocol_format_ack(buffer, 8U, 1U) == 0U);

    length = badge_protocol_format_refresh(buffer, sizeof(buffer));
    assert(length == strlen(buffer));
    assert(strcmp(buffer, "{\"type\":\"refresh\",\"v\":1}\n") == 0);
    assert(badge_protocol_format_refresh(buffer, 4U) == 0U);
}

static void test_state_link_and_passkey(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };

    badge_state_init(&state, 1000U);
    badge_state_view(&state, 1000U, &battery, &view);
    assert(view.link == BADGE_LINK_UNAVAILABLE);
    assert(view.overall == BADGE_OVERALL_OFFLINE);
    assert(view.stale);
    assert(!view.has_snapshot);
    assert(view.screen == BADGE_SCREEN_LAUNCHER);

    badge_state_set_ble_ready(&state, true);
    badge_state_view(&state, 1000U, &battery, &view);
    assert(view.link == BADGE_LINK_ADVERTISING);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_BLE_CONNECTED;
    badge_state_apply(&state, &event, 2000U, &action);
    badge_state_view(&state, 2000U, &battery, &view);
    assert(view.link == BADGE_LINK_PAIRING);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_BLE_PASSKEY;
    event.data.passkey = 1234567U;
    badge_state_apply(&state, &event, 3000U, &action);
    badge_state_view(&state, 3000U, &battery, &view);
    assert(view.passkey_visible);
    assert(view.passkey == 234567U);
    assert(view.link == BADGE_LINK_PAIRING);

    /* Passkey auto-hides after the timeout. */
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_TICK;
    badge_state_apply(&state, &event, 3000U + BADGE_PASSKEY_TIMEOUT_MS + 1U, &action);
    badge_state_view(&state, 3000U + BADGE_PASSKEY_TIMEOUT_MS + 1U, &battery, &view);
    assert(!view.passkey_visible);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_BLE_SECURE;
    badge_state_apply(&state, &event, 100000U, &action);
    assert(action.send_hello);
    badge_state_view(&state, 100000U, &battery, &view);
    assert(view.link == BADGE_LINK_SECURE);
    assert(view.ble_secure);
    assert(!view.passkey_visible);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_BLE_DISCONNECTED;
    badge_state_apply(&state, &event, 101000U, &action);
    badge_state_view(&state, 101000U, &battery, &view);
    assert(view.link == BADGE_LINK_ADVERTISING);
}

static void test_state_snapshot_and_staleness(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = true, .percent = 82U };
    const uint64_t base = 1000000U;

    badge_state_init(&state, base);
    badge_state_set_ble_ready(&state, true);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_BLE_SECURE;
    badge_state_apply(&state, &event, base, &action);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_SNAPSHOT;
    event.data.snapshot.seq = 7U;
    event.data.snapshot.overall = BADGE_OVERALL_WORKING;
    event.data.snapshot.host[0] = 'H';
    event.data.snapshot.session_count = 1U;
    strcpy(event.data.snapshot.sessions[0].id, "ses_1");
    strcpy(event.data.snapshot.sessions[0].title, "Task");
    event.data.snapshot.sessions[0].state = BADGE_SESSION_BUSY;
    event.data.snapshot.sessions[0].age_s = 5U;
    event.data.snapshot.prompt_count = 1U;
    strcpy(event.data.snapshot.prompts[0].id, "per_1");
    event.data.snapshot.prompts[0].kind = BADGE_PROMPT_PERMISSION;
    badge_state_apply(&state, &event, base + 1000U, &action);
    assert(action.send_ack);
    assert(action.ack_seq == 7U);

    badge_state_view(&state, base + 3000U, &battery, &view);
    assert(view.has_snapshot);
    assert(!view.stale);
    assert(view.link == BADGE_LINK_SECURE);
    assert(view.overall == BADGE_OVERALL_WORKING);
    assert(view.seq == 7U);
    assert(view.snapshot_age_s == 2U);
    assert(view.session_count == 1U);
    assert(view.sessions[0].age_s == 7U);
    assert(view.prompt_count == 1U);
    assert(view.battery_available);
    assert(view.battery_percent == 82U);
    assert(view.battery_bucket == BADGE_BATTERY_GOOD);

    badge_state_view(&state, base + 1000U + BADGE_STALE_MS + 1U, &battery, &view);
    assert(view.stale);
    assert(view.overall == BADGE_OVERALL_OFFLINE);

    /* Secure state change alone makes the UI offline when snapshot is stale. */
    battery.available = false;
    badge_state_view(&state, base + 1000U + BADGE_STALE_MS + 1U, &battery, &view);
    assert(!view.battery_available);
    assert(view.battery_bucket == BADGE_BATTERY_UNAVAILABLE);
}

static void test_state_navigation_and_power(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    uint64_t now = 5000U;

    badge_state_init(&state, now);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
    assert(state.launcher_index == 0U);
    assert(state.brightness_level == BADGE_BRIGHTNESS_LEVEL_COUNT - 1U);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_UP;
    badge_state_apply(&state, &event, now, &action);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
    assert(state.launcher_index == BADGE_TILE_COUNT - 1U);
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now, &action);
    assert(state.launcher_index == 0U);

    /* Launcher selection moves within the tile grid; OK opens the tile. */
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now, &action);
    assert(state.launcher_index == 1U);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.screen == BADGE_SCREEN_SOS);

    /* SOS OK toggles the siren action; long OK returns home and stops it. */
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.sos_active);
    assert(action.update_audio);
    assert(action.audio_mode == BADGE_SOUND_SOS);
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now, &action);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
    assert(!state.sos_active);
    assert(action.update_audio);
    assert(action.audio_mode == BADGE_SOUND_OFF);

    /* Open Display and lower brightness with DOWN. */
    event.type = BADGE_EVENT_KEY_UP;
    badge_state_apply(&state, &event, now, &action);
    assert(state.launcher_index == 0U);
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.screen == BADGE_SCREEN_DISPLAY);
    action.update_backlight = false;
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now, &action);
    assert(state.brightness_level == 2U);
    assert(action.update_backlight);
    assert(action.backlight == 75U);

    /* Idle dims first; automatic screen-off follows the configured sleep_min. */
    event.type = BADGE_EVENT_TICK;
    badge_state_apply(&state, &event, now + BADGE_DIM_AFTER_MS, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_DIM);
    assert(state.power == BADGE_POWER_DIM);

    action.update_backlight = false;
    badge_state_apply(&state, &event, now + BADGE_DIM_AFTER_MS + 60000U, &action);
    assert(!action.update_backlight);
    assert(state.power == BADGE_POWER_DIM);

    {
        badge_screen_t before = state.screen;
        event.type = BADGE_EVENT_KEY_DOWN;
        badge_state_apply(&state, &event, now + BADGE_DIM_AFTER_MS + 60010U, &action);
        assert(action.update_backlight);
        assert(action.backlight == 75U);
        assert(state.screen == before);
        assert(state.power == BADGE_POWER_ON);
    }

    /* In an app, long OK returns home; on the launcher it toggles panel off. */
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 50000U, &action);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
    assert(state.power == BADGE_POWER_ON);
    badge_state_apply(&state, &event, now + 60000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_OFF);
    assert(state.power == BADGE_POWER_OFF);

    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 70000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == 75U);
    assert(state.power == BADGE_POWER_ON);

    /* A pairing passkey wakes the screen even while manually off. */
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 200000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_OFF);
    assert(state.power == BADGE_POWER_OFF);
    event.type = BADGE_EVENT_BLE_PASSKEY;
    event.data.passkey = 99U;
    badge_state_apply(&state, &event, now + 200100U, &action);
    assert(action.update_backlight);
    assert(action.backlight == 75U);
    assert(state.power == BADGE_POWER_ON);

    /* OK long does not turn the panel off under the pairing overlay. */
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 200200U, &action);
    assert(state.power == BADGE_POWER_ON);
    assert(state.passkey_visible);
}

static void test_open_tile(badge_state_t *state, badge_screen_t target, uint64_t now)
{
    badge_event_t event;
    badge_action_t action;
    int guard = 0;

    state->screen = BADGE_SCREEN_LAUNCHER;
    while (state->launcher_index != (uint8_t)(target - 1) && guard++ < BADGE_TILE_COUNT) {
        memset(&event, 0, sizeof(event));
        event.type = BADGE_EVENT_KEY_DOWN;
        badge_state_apply(state, &event, now, &action);
    }
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(state, &event, now, &action);
    assert(state->screen == target);
}

static void test_state_launcher_apps(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };
    const uint64_t now = 10000U;

    badge_state_init(&state, now);

    /* Display: UP/DOWN adjust, OK cycles brightness. */
    test_open_tile(&state, BADGE_SCREEN_DISPLAY, now);
    memset(&action, 0, sizeof(action));
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.brightness_level == 0U);
    assert(action.update_backlight && action.backlight == 25U);
    badge_state_view(&state, now, &battery, &view);
    assert(view.brightness_percent == 25U);

    /* Music: play, switch track, stop. */
    test_open_tile(&state, BADGE_SCREEN_MUSIC, now);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.music_playing);
    assert(action.update_audio && action.audio_mode == BADGE_SOUND_MUSIC);
    assert(action.audio_track == 0U);
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now, &action);
    assert(state.music_track == 1U);
    assert(action.update_audio && action.audio_track == 1U);
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(!state.music_playing);
    assert(action.update_audio && action.audio_mode == BADGE_SOUND_OFF);

    /* Radio: play, switch station, leaving stops it. */
    test_open_tile(&state, BADGE_SCREEN_RADIO, now);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.radio_playing);
    assert(action.update_audio && action.audio_mode == BADGE_SOUND_RADIO);
    event.type = BADGE_EVENT_KEY_UP;
    badge_state_apply(&state, &event, now, &action);
    assert(state.radio_station == 2U);
    assert(action.update_audio && action.audio_track == 2U);
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now, &action);
    assert(!state.radio_playing);
    assert(action.update_audio && action.audio_mode == BADGE_SOUND_OFF);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);

    /* Remote: select refresh, then screen off. */
    test_open_tile(&state, BADGE_SCREEN_REMOTE, now);
    memset(&action, 0, sizeof(action));
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(action.send_refresh);
    badge_state_view(&state, now, &battery, &view);
    assert(view.refresh_active);
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now, &action);
    assert(state.remote_index == 1U);
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now, &action);
    assert(state.power == BADGE_POWER_OFF);

    /* Camera has no sensor; OK opens the Album viewer. */
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 1000U, &action);
    assert(state.power == BADGE_POWER_ON);
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 2000U, &action);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
    test_open_tile(&state, BADGE_SCREEN_CAMERA, now + 3000U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now + 3000U, &action);
    assert(state.screen == BADGE_SCREEN_ALBUM);

    /* Album push stops any sound. */
    test_open_tile(&state, BADGE_SCREEN_MUSIC, now + 4000U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK;
    badge_state_apply(&state, &event, now + 4000U, &action);
    assert(state.music_playing);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_ALBUM;
    badge_state_apply(&state, &event, now + 5000U, &action);
    assert(state.screen == BADGE_SCREEN_ALBUM);
    assert(!state.music_playing);
    assert(action.update_audio && action.audio_mode == BADGE_SOUND_OFF);

    badge_state_set_brightness_level(&state, 99U);
    badge_state_view(&state, now + 5000U, &battery, &view);
    assert(view.brightness_level == BADGE_BRIGHTNESS_LEVEL_COUNT - 1U);
    assert(view.brightness_percent == 100U);
}

static void test_prayer_times(void)
{
    badge_prayer_times_t times;
    badge_prayer_times_t today;
    uint32_t local_noon = 1798718400U; /* 2026-12-31 12:00 in UTC+8 */
    uint32_t day_start = local_noon - 12U * 3600U;
    uint8_t next = 0xffU;
    uint16_t remaining = 0U;

    assert(badge_prayer_calculate_day(local_noon, 5.3302, 103.1408, 8, &times));
    assert(times.fajr < times.sunrise);
    assert(times.sunrise < times.dhuhr);
    assert(times.dhuhr < times.asr);
    assert(times.asr < times.maghrib);
    assert(times.maghrib < times.isha);
    assert(times.fajr >= 5U * 60U && times.fajr <= 7U * 60U);
    assert(times.dhuhr >= 12U * 60U && times.dhuhr <= 14U * 60U);
    assert(times.asr >= 15U * 60U && times.asr <= 18U * 60U);
    assert(times.maghrib >= 18U * 60U && times.maghrib <= 20U * 60U);
    assert(times.isha >= 19U * 60U && times.isha <= 21U * 60U);
    assert(times.fajr == badge_prayer_minutes(&times, 0U));
    assert(times.isha == badge_prayer_minutes(&times, 4U));

    assert(!badge_prayer_calculate_day(local_noon, 95.0, 103.0, 8, &times));
    assert(!badge_prayer_calculate_day(local_noon, 5.0, 103.0, 99, &times));
    assert(!badge_prayer_calculate_day(local_noon, 5.0, 103.0, 8, NULL));

    badge_prayer_next(day_start + 14U * 3600U, 5.3302, 103.1408, 8, &next, &remaining, &today);
    assert(next == 2U);
    assert(remaining > 0U);
    badge_prayer_next(day_start + 23U * 3600U, 5.3302, 103.1408, 8, &next, &remaining, &today);
    assert(next == 0U);
    assert(remaining >= 5U * 60U && remaining <= 8U * 60U);
    assert(strcmp(badge_prayer_name(0U), "FAJR") == 0);
    assert(strcmp(badge_prayer_name(4U), "ISHA") == 0);
}

static void test_state_clock(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };
    char formatted[24];

    badge_state_init(&state, 1000U);
    badge_state_view(&state, 1000U, &battery, &view);
    assert(!view.clock_valid);

    badge_state_set_clock(&state, 1700000000U, 1000U);
    badge_state_view(&state, 1000U, &battery, &view);
    assert(view.clock_valid);
    assert(view.clock_local_epoch == 1700000000U + BADGE_CLOCK_TZ_OFFSET_SECONDS);
    badge_state_view(&state, 1000U + 61000U, &battery, &view);
    assert(view.clock_local_epoch == 1700000000U + 61U + BADGE_CLOCK_TZ_OFFSET_SECONDS);

    badge_format_clock(1700000000U, formatted, sizeof(formatted));
    assert(strcmp(formatted, "14/11 22:13") == 0);
    badge_format_clock(0U, formatted, sizeof(formatted));
    assert(strcmp(formatted, "01/01 00:00") == 0);
    badge_format_time(1798718400U, formatted, sizeof(formatted));
    assert(strcmp(formatted, "12:00") == 0);
    badge_format_date(1798718400U, formatted, sizeof(formatted));
    assert(strcmp(formatted, "31/12") == 0);
    badge_format_weekday_date(1798718400U, formatted, sizeof(formatted));
    assert(strcmp(formatted, "Thu 31/12") == 0);
    assert(badge_brightness_percent(0U) == 25U);
    assert(badge_brightness_percent(1U) == 50U);
    assert(badge_brightness_percent(2U) == 75U);
    assert(badge_brightness_percent(3U) == 100U);
    assert(badge_brightness_percent(99U) == 100U);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_SNAPSHOT;
    event.data.snapshot.host_time = 1800000000U;
    badge_state_apply(&state, &event, 200000U, &action);
    badge_state_view(&state, 200000U, &battery, &view);
    assert(view.clock_valid);
    assert(view.clock_local_epoch == 1800000000U + BADGE_CLOCK_TZ_OFFSET_SECONDS);
}

static void test_state_sleep_min_auto_off(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };
    const uint64_t base = 10000U;

    /* Default matches the AI Passport app: 15 minutes. */
    badge_state_init(&state, base);
    assert(state.sleep_min == BADGE_SLEEP_MIN_DEFAULT);
    badge_state_set_sleep_min(&state, 1U);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_TICK;
    badge_state_apply(&state, &event, base + BADGE_DIM_AFTER_MS, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_DIM);
    assert(state.power == BADGE_POWER_DIM);

    action.update_backlight = false;
    badge_state_apply(&state, &event, base + 59999U, &action);
    assert(!action.update_backlight);
    assert(state.power == BADGE_POWER_DIM);

    badge_state_apply(&state, &event, base + 60000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_OFF);
    assert(state.power == BADGE_POWER_OFF);

    /* Any key wakes an auto-off screen without changing page. */
    {
        badge_screen_t before = state.screen;

        memset(&event, 0, sizeof(event));
        event.type = BADGE_EVENT_KEY_DOWN;
        badge_state_apply(&state, &event, base + 60010U, &action);
        assert(action.update_backlight);
        assert(action.backlight == BADGE_BACKLIGHT_ON);
        assert(state.power == BADGE_POWER_ON);
        assert(state.screen == before);
    }

    /* sleep_min = 0 disables automatic screen-off; dimming still applies. */
    badge_state_init(&state, base);
    badge_state_set_sleep_min(&state, 0U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_TICK;
    badge_state_apply(&state, &event, base + 24U * 3600000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_DIM);
    assert(state.power == BADGE_POWER_DIM);
    badge_state_view(&state, base + 24U * 3600000U, &battery, &view);
    assert(view.power == BADGE_POWER_DIM);

    /* A longer configured timeout keeps the dimmed screen on until it elapses. */
    badge_state_init(&state, base);
    badge_state_set_sleep_min(&state, 30U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_TICK;
    badge_state_apply(&state, &event, base + 29U * 60000U, &action);
    assert(state.power == BADGE_POWER_DIM);
    badge_state_apply(&state, &event, base + 30U * 60000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_OFF);
    assert(state.power == BADGE_POWER_OFF);
}

static void test_state_album_event(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;

    badge_state_init(&state, 1000U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, 1000U, &action);
    assert(state.power == BADGE_POWER_OFF);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_ALBUM;
    badge_state_apply(&state, &event, 2000U, &action);
    assert(state.screen == BADGE_SCREEN_ALBUM);
    assert(action.update_backlight && action.backlight == BADGE_BACKLIGHT_ON);
    assert(state.power == BADGE_POWER_ON);
}

static void test_jpeg_album_header_check(void)
{
    static const uint8_t valid[] = {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00, 0x01, 0x01,
        0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
        0xFF, 0xC0, 0x00, 0x11, 0x08, 0x01, 0x40, 0x00, 0xF0, 0x03,
        0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
        0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00,
    };
    uint8_t bad[sizeof(valid)];

    assert(badge_jpeg_check_album(valid, sizeof(valid)));
    assert(!badge_jpeg_check_album(valid, 5U));
    assert(!badge_jpeg_check_album(NULL, 0U));

    memcpy(bad, valid, sizeof(bad));
    bad[24] = 0x02U; /* progressive SOF2 */
    assert(!badge_jpeg_check_album(bad, sizeof(bad)));

    memcpy(bad, valid, sizeof(bad));
    bad[26] = 0x00U; /* height 256 instead of 320 */
    assert(!badge_jpeg_check_album(bad, sizeof(bad)));

    memcpy(bad, valid, sizeof(bad));
    bad[28] = 0x00U; /* width 240 -> alter */
    bad[29] = 0x00U;
    assert(!badge_jpeg_check_album(bad, sizeof(bad)));

    memcpy(bad, valid, sizeof(bad));
    bad[4] = 0x7FU; /* wrong marker after SOI */
    assert(!badge_jpeg_check_album(bad, sizeof(bad)));
}

static void test_state_format_helpers(void)
{
    char buffer[32];

    assert(badge_battery_bucket_for(0U) == BADGE_BATTERY_LOW);
    assert(badge_battery_bucket_for(19U) == BADGE_BATTERY_LOW);
    assert(badge_battery_bucket_for(20U) == BADGE_BATTERY_WARN);
    assert(badge_battery_bucket_for(49U) == BADGE_BATTERY_WARN);
    assert(badge_battery_bucket_for(50U) == BADGE_BATTERY_GOOD);
    assert(badge_battery_bucket_for(255U) == BADGE_BATTERY_GOOD);

    badge_format_age(0U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "now") == 0);
    badge_format_age(42U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "42s") == 0);
    badge_format_age(125U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "2m") == 0);
    badge_format_age(7300U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "2h") == 0);
    badge_format_age(200000U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "2d") == 0);

    badge_format_tokens(999U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "999") == 0);
    badge_format_tokens(12345U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "12.3K") == 0);
    badge_format_tokens(2500000U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "2.5M") == 0);
    badge_format_tokens(1500000000U, buffer, sizeof(buffer));
    assert(strcmp(buffer, "1.5B") == 0);

    assert(strcmp(badge_overall_label(BADGE_OVERALL_IDLE), "READY") == 0);
    assert(strcmp(badge_overall_label(BADGE_OVERALL_WORKING), "WORKING") == 0);
    assert(strcmp(badge_overall_label(BADGE_OVERALL_WAITING), "NEEDS YOU") == 0);
    assert(strcmp(badge_overall_label(BADGE_OVERALL_OFFLINE), "OFFLINE") == 0);
    assert(strcmp(badge_session_state_label(BADGE_SESSION_BUSY), "RUNNING") == 0);
    assert(strcmp(badge_session_state_label(BADGE_SESSION_RETRY), "RETRY") == 0);
    assert(strcmp(badge_session_state_label(BADGE_SESSION_IDLE), "IDLE") == 0);
    assert(strcmp(badge_prompt_kind_label(BADGE_PROMPT_QUESTION), "QUESTION") == 0);
    assert(strcmp(badge_prompt_kind_label(BADGE_PROMPT_PERMISSION), "PERMISSION") == 0);
    assert(strcmp(badge_prompt_kind_label(BADGE_PROMPT_UPTIME), "UPTIME") == 0);
    assert(strcmp(badge_link_label(BADGE_LINK_SECURE), "SECURE") == 0);
    assert(strcmp(badge_link_label(BADGE_LINK_ADVERTISING), "ADVERTISING") == 0);
}

static void test_sprite_surface_and_moods(void)
{
    uint8_t pixels[BADGE_SPRITE_CANVAS_H * (BADGE_SPRITE_CANVAS_W / 2)];
    badge_surface_t surface;

    memset(pixels, 0, sizeof(pixels));
    badge_surface_init(&surface, pixels, BADGE_SPRITE_CANVAS_W, BADGE_SPRITE_CANVAS_H);
    assert(surface.stride == BADGE_SPRITE_CANVAS_W / 2);
    badge_surface_clear(&surface, 0U);
    badge_surface_fill_rect(&surface, 1, 1, 2, 1, 5U);
    /* Even x in high nibble, odd x in low nibble (LVGL I4 order). */
    assert(pixels[surface.stride] == 0x05U);
    assert(pixels[surface.stride + 1] == 0x50U);
    assert(badge_surface_get(&surface, 1, 1) == 5U);
    assert(badge_surface_get(&surface, 2, 1) == 5U);
    assert(badge_surface_get(&surface, 3, 1) == 0U);
    assert(badge_surface_get(&surface, -1, 0) == 0U);
    assert(badge_surface_get(&surface, BADGE_SPRITE_CANVAS_W, 0) == 0U);

    /* The grid is 24x24 scaled 3x at offset 12; palette 0x... mood lamp. */
    {
        static const uint8_t expected_antenna[] = {2U, 7U, 5U, 9U};
        static const uint32_t frames[] = {0U, 0U, 0U, 0U};
        size_t i;
        for (i = 0; i < sizeof(expected_antenna); ++i) {
            badge_surface_clear(&surface, 0U);
            badge_sprite_render(&surface, (badge_sprite_mood_t)i, frames[i]);
            assert(badge_surface_get(&surface, 42, 16) == expected_antenna[i]);
            /* Ground shadow keeps the canvas bounded. */
            assert(badge_surface_get(&surface, 0, 0) == 0U);
        }
        badge_surface_clear(&surface, 0U);
        badge_sprite_render(&surface, BADGE_SPRITE_ALERT, 1U);
        assert(badge_surface_get(&surface, 42, 16) == 8U);
        badge_surface_clear(&surface, 0U);
        badge_sprite_render(&surface, (badge_sprite_mood_t)99, 0U);
        assert(badge_surface_get(&surface, 42, 16) == 7U);
    }
}

static void test_state_profile_update(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };

    badge_state_init(&state, 1000U);
    badge_state_view(&state, 1000U, &battery, &view);
    assert(strcmp(view.profile.name, "Your Name") == 0);
    assert(strcmp(view.profile.title, "Designation") == 0);
    assert(strcmp(view.profile.email, "you@example.com") == 0);

    /* Manual off, then a profile sync from the app wakes the panel. */
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, 1000U, &action);
    assert(state.power == BADGE_POWER_OFF);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_PROFILE;
    strcpy(event.data.profile.name, "Aisha Rahman");
    strcpy(event.data.profile.title, "Product Designer");
    strcpy(event.data.profile.email, "aisha@example.com");
    badge_state_apply(&state, &event, 200000U, &action);
    assert(action.update_backlight);
    assert(action.backlight == BADGE_BACKLIGHT_ON);
    assert(state.power == BADGE_POWER_ON);

    badge_state_view(&state, 200000U, &battery, &view);
    assert(strcmp(view.profile.name, "Aisha Rahman") == 0);
    assert(strcmp(view.profile.title, "Product Designer") == 0);
    assert(strcmp(view.profile.email, "aisha@example.com") == 0);
}

/* ------------------------------------------------------------------ */
/* TRAECARD protocol and avatar PNG decoder                            */
/* ------------------------------------------------------------------ */

static uint32_t test_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xffffffffU;
    size_t i;
    unsigned bit;

    for (i = 0; i < length; ++i) {
        crc ^= data[i];
        for (bit = 0; bit < 8U; ++bit) {
            crc = (crc & 1U) != 0U ? (crc >> 1) ^ 0xedb88320U : crc >> 1;
        }
    }
    return crc ^ 0xffffffffU;
}

static void test_write_be32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

static size_t test_png_chunk(uint8_t *out, const char *type, const uint8_t *data, size_t length)
{
    test_write_be32(out, (uint32_t)length);
    memcpy(out + 4, type, 4);
    if (length > 0U) {
        memcpy(out + 8, data, length);
    }
    test_write_be32(out + 8 + length, test_crc32(out + 4, length + 4U));
    return length + 12U;
}

static size_t test_build_avatar_png(uint8_t *png, size_t capacity, bool sub_filter)
{
    static uint8_t raw[156 * (1 + 96 * 3)];
    static uint8_t idat[2 + 5 + 156 * (1 + 96 * 3) + 4];
    uint8_t ihdr[13];
    size_t raw_length = sizeof(raw);
    size_t at = 0U;
    size_t pos = 0U;
    uint32_t adler_a = 1U;
    uint32_t adler_b = 0U;
    const uint8_t signature[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
    int y;

    for (y = 0; y < 156; ++y) {
        size_t row = (size_t)y * (1U + 96U * 3U);
        int x;

        raw[row] = sub_filter ? 1U : 0U;
        for (x = 0; x < 96; ++x) {
            uint8_t r = (uint8_t)x;
            uint8_t g = (uint8_t)y;
            uint8_t b = (uint8_t)(x ^ y);
            raw[row + 1U + (size_t)x * 3U] = r;
            raw[row + 2U + (size_t)x * 3U] = g;
            raw[row + 3U + (size_t)x * 3U] = b;
            if (sub_filter) {
                if (x >= 1) {
                    raw[row + 1U + (size_t)x * 3U] =
                        (uint8_t)(r - (uint8_t)(x - 1));
                    raw[row + 2U + (size_t)x * 3U] =
                        (uint8_t)(g - (uint8_t)y);
                    raw[row + 3U + (size_t)x * 3U] =
                        (uint8_t)(b - (uint8_t)((x - 1) ^ y));
                }
            }
        }
    }
    for (pos = 0U; pos < raw_length; ++pos) {
        adler_a = (adler_a + raw[pos]) % 65521U;
        adler_b = (adler_b + adler_a) % 65521U;
    }
    pos = 0U;
    idat[pos++] = 0x78U;
    idat[pos++] = 0x01U;
    idat[pos++] = 0x01U;
    idat[pos++] = (uint8_t)(raw_length & 0xffU);
    idat[pos++] = (uint8_t)((raw_length >> 8) & 0xffU);
    idat[pos++] = (uint8_t)(~raw_length & 0xffU);
    idat[pos++] = (uint8_t)((~raw_length >> 8) & 0xffU);
    memcpy(idat + pos, raw, raw_length);
    pos += raw_length;
    test_write_be32(idat + pos, ((adler_b << 16) | adler_a));
    pos += 4U;

    memcpy(png, signature, sizeof(signature));
    at += sizeof(signature);
    test_write_be32(ihdr, 96U);
    test_write_be32(ihdr + 4, 156U);
    ihdr[8] = 8U;
    ihdr[9] = 2U;
    ihdr[10] = 0U;
    ihdr[11] = 0U;
    ihdr[12] = 0U;
    at += test_png_chunk(png + at, "IHDR", ihdr, sizeof(ihdr));
    at += test_png_chunk(png + at, "IDAT", idat, pos);
    at += test_png_chunk(png + at, "IEND", NULL, 0U);
    assert(at <= capacity);
    return at;
}

static void test_png_avatar_decode(void)
{
    static uint8_t png[48000];
    static uint16_t avatar[BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE];
    static const int sample[] = {0, 1, 48, 95};
    size_t length;
    size_t i;

    assert(badge_png_rgb565(255U, 0U, 0U) == 0xf800U);
    assert(badge_png_rgb565(0U, 255U, 0U) == 0x07e0U);
    assert(badge_png_rgb565(0U, 0U, 255U) == 0x001fU);

    length = test_build_avatar_png(png, sizeof(png), false);
    assert(badge_png_decode_avatar(png, length, avatar));
    for (i = 0; i < sizeof(sample) / sizeof(sample[0]); ++i) {
        int dx = sample[i];
        int dy = sample[(i + 1U) % (sizeof(sample) / sizeof(sample[0]))];
        int sx = (dx * 96 + BADGE_AVATAR_SIZE / 2) / BADGE_AVATAR_SIZE;
        int sy = 30 + ((dy * 96 + BADGE_AVATAR_SIZE / 2) / BADGE_AVATAR_SIZE);
        uint16_t expected = badge_png_rgb565((uint8_t)sx, (uint8_t)sy, (uint8_t)(sx ^ sy));
        assert(avatar[dy * BADGE_AVATAR_SIZE + dx] == expected);
    }

    /* Sub-filtered rows reconstruct the same pixels. */
    memset(avatar, 0, sizeof(avatar));
    length = test_build_avatar_png(png, sizeof(png), true);
    assert(badge_png_decode_avatar(png, length, avatar));
    for (i = 0; i < sizeof(sample) / sizeof(sample[0]); ++i) {
        int dx = sample[i];
        int dy = sample[(i + 1U) % (sizeof(sample) / sizeof(sample[0]))];
        int sx = (dx * 96 + BADGE_AVATAR_SIZE / 2) / BADGE_AVATAR_SIZE;
        int sy = 30 + ((dy * 96 + BADGE_AVATAR_SIZE / 2) / BADGE_AVATAR_SIZE);
        uint16_t expected = badge_png_rgb565((uint8_t)sx, (uint8_t)sy, (uint8_t)(sx ^ sy));
        assert(avatar[dy * BADGE_AVATAR_SIZE + dx] == expected);
    }

    length = test_build_avatar_png(png, sizeof(png), false);
    png[0] ^= 0xffU;
    assert(!badge_png_decode_avatar(png, length, avatar));
    png[0] ^= 0xffU;
    assert(!badge_png_decode_avatar(png, length - 1U, avatar));
    png[length - 1U] ^= 0x01U;
    assert(!badge_png_decode_avatar(png, length, avatar));
    png[length - 1U] ^= 0x01U;
    /* Corrupt the IDAT CRC data (last Adler-32 word before the IDAT CRC). */
    png[length - 24U] ^= 0x01U;
    assert(!badge_png_decode_avatar(png, length, avatar));
    assert(!badge_png_decode_avatar(NULL, 0U, avatar));
    assert(!badge_png_decode_avatar(png, length, NULL));

    /* Streaming decode across arbitrary chunk boundaries matches one shot. */
    length = test_build_avatar_png(png, sizeof(png), false);
    {
        static const size_t chunk_sizes[] = {1, 7, 33, 220, 333, 1000};
        badge_png_stream_t stream;
        static uint16_t streamed[BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE];
        size_t pos = 0U;
        size_t chunk_index = 0U;

        memset(streamed, 0, sizeof(streamed));
        badge_png_stream_init(&stream, streamed);
        while (pos < length) {
            size_t chunk = chunk_sizes[chunk_index % (sizeof(chunk_sizes) / sizeof(chunk_sizes[0]))];
            if (chunk > length - pos) {
                chunk = length - pos;
            }
            assert(badge_png_stream_feed(&stream, png + pos, chunk));
            pos += chunk;
            ++chunk_index;
        }
        assert(badge_png_stream_finish(&stream));
        assert(memcmp(streamed, avatar, sizeof(streamed)) == 0);
        assert(!badge_png_stream_feed(&stream, png, 1U));
    }
    {
        badge_png_stream_t stream;
        static uint16_t truncated[BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE];

        badge_png_stream_init(&stream, truncated);
        assert(badge_png_stream_feed(&stream, png, length - 3U));
        assert(!badge_png_stream_finish(&stream));
        badge_png_stream_init(&stream, truncated);
        assert(badge_png_stream_feed(&stream, png, length / 2U));
        assert(!badge_png_stream_finish(&stream));
    }
}

typedef struct {
    unsigned frames;
    uint8_t last_type;
    uint8_t last_payload[BADGE_TC_MAX_PAYLOAD];
    size_t last_length;
    unsigned errors;
    uint8_t error_type;
    uint8_t error_status;
} tc_test_sink_t;

static void tc_test_on_frame(void *context, uint8_t type, const uint8_t *payload, size_t length)
{
    tc_test_sink_t *sink = context;

    ++sink->frames;
    sink->last_type = type;
    sink->last_length = length;
    if (length > 0U) {
        memcpy(sink->last_payload, payload, length);
    }
}

static void tc_test_on_error(void *context, uint8_t type, uint8_t status)
{
    tc_test_sink_t *sink = context;

    ++sink->errors;
    sink->error_type = type;
    sink->error_status = status;
}

static size_t tc_test_put_frame(uint8_t *out, uint8_t type, const uint8_t *payload, size_t length)
{
    out[0] = BADGE_TC_FRAME_VERSION;
    out[1] = type;
    out[2] = (uint8_t)(length & 0xffU);
    out[3] = (uint8_t)(length >> 8);
    if (length > 0U) {
        memcpy(out + 4, payload, length);
    }
    return length + 4U;
}

static void test_workcard_frame_parser(void)
{
    badge_tc_frame_parser_t parser;
    tc_test_sink_t sink;
    uint8_t bytes[600];
    uint8_t payload[BADGE_TC_MAX_PAYLOAD];
    size_t length = 0U;
    size_t i;

    memset(&sink, 0, sizeof(sink));
    memset(payload, 'x', sizeof(payload));
    payload[0] = 1U;
    payload[255] = 2U;
    badge_tc_frame_parser_init(&parser);
    length += tc_test_put_frame(bytes + length, BADGE_TC_TYPE_CONFIG, payload, 5U);
    length += tc_test_put_frame(bytes + length, BADGE_TC_TYPE_SCORE, payload,
                                BADGE_TC_MAX_PAYLOAD);
    assert(badge_tc_frame_parser_feed(&parser, bytes, length, tc_test_on_frame,
                                      tc_test_on_error, &sink));
    assert(sink.frames == 2U);
    assert(sink.errors == 0U);
    assert(sink.last_type == BADGE_TC_TYPE_SCORE);
    assert(sink.last_length == BADGE_TC_MAX_PAYLOAD);
    assert(sink.last_payload[0] == 1U && sink.last_payload[255] == 2U);

    /* Byte-by-byte delivery reassembles one frame. */
    memset(&sink, 0, sizeof(sink));
    length = tc_test_put_frame(bytes, BADGE_TC_TYPE_CONFIG, payload, 5U);
    for (i = 0; i < length; ++i) {
        assert(badge_tc_frame_parser_feed(&parser, bytes + i, 1U, tc_test_on_frame,
                                          tc_test_on_error, &sink));
    }
    assert(sink.frames == 1U && sink.last_length == 5U);

    /* Bad version and oversized payload report BAD_FRAME and reset. */
    bytes[0] = 0x02U;
    bytes[1] = BADGE_TC_TYPE_IMAGE;
    assert(!badge_tc_frame_parser_feed(&parser, bytes, 4U, tc_test_on_frame,
                                       tc_test_on_error, &sink));
    assert(sink.errors == 1U && sink.error_type == BADGE_TC_TYPE_IMAGE);
    assert(sink.error_status == BADGE_TC_STATUS_BAD_FRAME);
    bytes[0] = 0x01U;
    bytes[2] = 0x01U;
    bytes[3] = 0x01U; /* 257 bytes */
    assert(!badge_tc_frame_parser_feed(&parser, bytes, 4U, tc_test_on_frame,
                                       tc_test_on_error, &sink));
    assert(sink.errors == 2U);
}

static void test_workcard_config_parse(void)
{
    badge_tc_config_t config;
    static const char json_basic[] =
        "{\"nickname\":\"Aisha Rahman\",\"title\":\"Product Designer\","
        "\"intro\":\"aisha@work.io\"}";
    static const char json_email[] =
        "{\"nickname\":\"N\",\"title\":\"T\",\"intro\":\"bio\","
        "\"email\":\"long.address@example.com\"}";
    static const char json_unknown[] =
        "{\"img_mode\":\"avatar\",\"volume\":80,"
        "\"nested\":{\"a\":[1,true,null,\"x\"]}}";
    static const char json_time[] = "{\"time\":1700000000}";
    static const char json_time_string[] = "{\"time\":\"1700000000\"}";
    static const char json_sleep[] = "{\"sleep_min\":15}";
    static const char json_sleep_zero[] = "{\"sleep_min\":0}";
    static const char json_sleep_string[] = "{\"sleep_min\":\"15\"}";
    static const char json_sleep_negative[] = "{\"sleep_min\":-1}";
    static const char json_sleep_float[] = "{\"sleep_min\":1.5}";
    static const char json_sleep_huge[] = "{\"sleep_min\":4294967296}";
    static const char json_escape[] =
        "{\"name\":\"Trae\",\"nickname\":\"A\\nB\\u00e9\\uD83D\\uDE00\"}";
    static const char json_invalid[] = "{\"nickname\":\"x\",}";
    static const char json_bad_type[] = "{\"title\":7}";
    static const char json_trailing[] = "{\"title\":\"x\"} extra";
    char long_field[80];

    assert(badge_tc_parse_config((const uint8_t *)json_basic, strlen(json_basic), &config) ==
           BADGE_TC_STATUS_DONE);
    assert(config.has_name && config.has_title && config.has_email);
    assert(strcmp(config.name, "Aisha Rahman") == 0);
    assert(strcmp(config.title, "Product Designer") == 0);
    assert(strcmp(config.email, "aisha@work.io") == 0);
    assert(badge_tc_config_has_changes(&config));

    assert(badge_tc_parse_config((const uint8_t *)json_email, strlen(json_email), &config) ==
           BADGE_TC_STATUS_DONE);
    assert(strcmp(config.email, "long.address@example.com") == 0);

    assert(badge_tc_parse_config((const uint8_t *)json_unknown, strlen(json_unknown), &config) ==
           BADGE_TC_STATUS_DONE);
    assert(!badge_tc_config_has_changes(&config));

    assert(badge_tc_parse_config((const uint8_t *)json_time, strlen(json_time), &config) ==
           BADGE_TC_STATUS_DONE);
    assert(config.has_time && config.time_epoch == 1700000000U);
    assert(badge_tc_config_has_changes(&config));
    assert(badge_tc_parse_config((const uint8_t *)json_time_string,
                                 strlen(json_time_string), &config) ==
           BADGE_TC_STATUS_PARSE);

    assert(badge_tc_parse_config((const uint8_t *)json_sleep, strlen(json_sleep), &config) ==
           BADGE_TC_STATUS_DONE);
    assert(config.has_sleep_min && config.sleep_min == 15U);
    assert(!config.has_name && !config.has_title && !config.has_email);
    assert(badge_tc_config_has_changes(&config));

    assert(badge_tc_parse_config((const uint8_t *)json_sleep_zero, strlen(json_sleep_zero),
                                 &config) == BADGE_TC_STATUS_DONE);
    assert(config.has_sleep_min && config.sleep_min == 0U);
    assert(badge_tc_config_has_changes(&config));

    assert(badge_tc_parse_config((const uint8_t *)json_sleep_string,
                                 strlen(json_sleep_string), &config) ==
           BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config((const uint8_t *)json_sleep_negative,
                                 strlen(json_sleep_negative), &config) ==
           BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config((const uint8_t *)json_sleep_float,
                                 strlen(json_sleep_float), &config) ==
           BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config((const uint8_t *)json_sleep_huge,
                                 strlen(json_sleep_huge), &config) ==
           BADGE_TC_STATUS_TOO_LONG);

    assert(badge_tc_parse_config((const uint8_t *)json_escape, strlen(json_escape), &config) ==
           BADGE_TC_STATUS_DONE);
    assert(config.has_name && strcmp(config.name, "A B??") == 0);

    assert(badge_tc_parse_config((const uint8_t *)"{}", 2U, &config) == BADGE_TC_STATUS_DONE);
    assert(!badge_tc_config_has_changes(&config));
    assert(badge_tc_parse_config((const uint8_t *)json_invalid, strlen(json_invalid), &config) ==
           BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config((const uint8_t *)json_bad_type, strlen(json_bad_type),
                                 &config) == BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config((const uint8_t *)json_trailing, strlen(json_trailing),
                                 &config) == BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config((const uint8_t *)"[]", 2U, &config) ==
           BADGE_TC_STATUS_PARSE);
    assert(badge_tc_parse_config(NULL, 0U, &config) == BADGE_TC_STATUS_PARSE);

    memset(long_field, 'a', sizeof(long_field) - 1U);
    long_field[sizeof(long_field) - 1U] = '\0';
    {
        char json[160];

        (void)snprintf(json, sizeof(json), "{\"nickname\":\"%s\"}", long_field);
        assert(badge_tc_parse_config((const uint8_t *)json, strlen(json), &config) ==
               BADGE_TC_STATUS_TOO_LONG);
        (void)snprintf(json, sizeof(json), "{\"intro\":\"%s\"}", long_field);
        assert(badge_tc_parse_config((const uint8_t *)json, strlen(json), &config) ==
               BADGE_TC_STATUS_TOO_LONG);
        (void)snprintf(json, sizeof(json), "{\"email\":\"%s\"}", long_field);
        assert(badge_tc_parse_config((const uint8_t *)json, strlen(json), &config) ==
               BADGE_TC_STATUS_TOO_LONG);
    }
}

typedef struct {
    uint8_t buffer[256];
    size_t length;
    bool fail;
} tc_stream_sink_t;

static bool tc_test_stream_data(void *context, const uint8_t *data, size_t length)
{
    tc_stream_sink_t *sink = context;

    if (sink->fail) {
        return false;
    }
    if (length > sizeof(sink->buffer) - sink->length) {
        return false;
    }
    memcpy(sink->buffer + sink->length, data, length);
    sink->length += length;
    return true;
}

static void test_workcard_image_stream(void)
{
    badge_tc_image_stream_t stream;
    tc_stream_sink_t sink;
    uint8_t begin[5] = {0x00, 10, 0, 0, 0};
    uint8_t data_a[7] = {0x01, 'h', 'e', 'l', 'l', 'o', '!'};
    uint8_t data_b[5] = {0x01, '1', '2', '3', '4'};
    uint8_t end[1] = {0x02};
    uint8_t status = 0U;

    memset(&sink, 0, sizeof(sink));
    badge_tc_image_stream_init(&stream, tc_test_stream_data, &sink);
    assert(badge_tc_image_stream_feed(&stream, begin, sizeof(begin), &status) ==
           BADGE_TC_STREAM_MORE);
    assert(status == BADGE_TC_STATUS_ACK);
    assert(badge_tc_image_stream_feed(&stream, data_a, sizeof(data_a), &status) ==
           BADGE_TC_STREAM_MORE);
    assert(badge_tc_image_stream_feed(&stream, data_b, sizeof(data_b), &status) ==
           BADGE_TC_STREAM_MORE);
    assert(badge_tc_image_stream_feed(&stream, end, sizeof(end), &status) ==
           BADGE_TC_STREAM_DONE);
    assert(stream.length == 10U);
    assert(sink.length == 10U);
    assert(memcmp(sink.buffer, "hello!1234", 10U) == 0);

    /* Out-of-order and oversized operations fail and reset. */
    assert(badge_tc_image_stream_feed(&stream, data_a, sizeof(data_a), &status) ==
           BADGE_TC_STREAM_ERROR);
    assert(status == BADGE_TC_STATUS_SEQUENCE);
    begin[1] = 0x01U;
    begin[2] = 0xc0U;
    begin[3] = 0x00U; /* 49153 bytes > 48 KiB limit */
    assert(badge_tc_image_stream_feed(&stream, begin, sizeof(begin), &status) ==
           BADGE_TC_STREAM_ERROR);
    assert(status == BADGE_TC_STATUS_TOO_LONG);
    begin[1] = 10U;
    begin[2] = 0x00U;
    begin[3] = 0x00U;
    assert(badge_tc_image_stream_feed(&stream, begin, sizeof(begin), &status) ==
           BADGE_TC_STREAM_MORE);
    assert(badge_tc_image_stream_feed(&stream, end, sizeof(end), &status) ==
           BADGE_TC_STREAM_ERROR);
    assert(status == BADGE_TC_STATUS_IMAGE_INCOMPLETE);
    {
        uint8_t big[1 + BADGE_TC_STREAM_CHUNK + 1];

        memset(big, 0, sizeof(big));
        big[0] = 0x01U;
        begin[1] = 0x00U;
        begin[2] = 0x01U; /* 256 bytes */
        assert(badge_tc_image_stream_feed(&stream, begin, sizeof(begin), &status) ==
               BADGE_TC_STREAM_MORE);
        assert(badge_tc_image_stream_feed(&stream, big, sizeof(big), &status) ==
               BADGE_TC_STREAM_ERROR);
        assert(status == BADGE_TC_STATUS_TOO_LONG);
    }
    /* Decoder callback failures abort the stream with DECODE. */
    sink.fail = true;
    sink.length = 0U;
    begin[1] = 10U;
    begin[2] = 0x00U;
    assert(badge_tc_image_stream_feed(&stream, begin, sizeof(begin), &status) ==
           BADGE_TC_STREAM_MORE);
    assert(badge_tc_image_stream_feed(&stream, data_a, sizeof(data_a), &status) ==
           BADGE_TC_STREAM_ERROR);
    assert(status == BADGE_TC_STATUS_DECODE);
}

static void test_workcard_identity(void)
{
    uint8_t identity[BADGE_TC_IDENTITY_LENGTH];

    assert(badge_tc_build_identity("A1B2C3D4E5F6", "OpenCode", true, identity,
                                   sizeof(identity)) == BADGE_TC_IDENTITY_LENGTH);
    assert(identity[0] == 1U);
    assert(identity[1] == 1U);
    assert(memcmp(identity + 2, "A1B2C3D4E5F6", 12U) == 0);
    assert(identity[14] == 0U && identity[57] == 0U);
    assert(memcmp(identity + 58, "OpenCode", 8U) == 0);
    assert(badge_tc_build_identity("A1B2C3D4E5F6", "OpenCode", false, identity,
                                   sizeof(identity)) == BADGE_TC_IDENTITY_LENGTH);
    assert(identity[1] == 0U);
    assert(badge_tc_build_identity("short", "OpenCode", true, identity, sizeof(identity)) == 0U);
    assert(badge_tc_build_identity("A1B2C3D4E5FZ", "OpenCode", true, identity,
                                   sizeof(identity)) == 0U);
    assert(badge_tc_build_identity("A1B2C3D4E5F6", "OpenCode", true, identity, 71U) == 0U);
}

static void test_state_net_gating(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };

    badge_state_init(&state, 1000U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_SNAPSHOT_LOCAL;
    event.data.snapshot.seq = 3U;
    event.data.snapshot.overall = BADGE_OVERALL_WORKING;
    badge_state_apply(&state, &event, 1000U, &action);
    assert(!action.send_ack);
    badge_state_view(&state, 1000U, &battery, &view);
    assert(view.net_state == BADGE_NET_DISABLED);
    assert(view.stale == false);
    assert(view.overall == BADGE_OVERALL_OFFLINE);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_NET_STATE;
    event.data.net_state = BADGE_NET_CONNECTED;
    badge_state_apply(&state, &event, 1100U, &action);
    badge_state_view(&state, 1100U, &battery, &view);
    assert(view.net_state == BADGE_NET_CONNECTED);
    assert(view.overall == BADGE_OVERALL_WORKING);

    badge_state_view(&state, 1000U + BADGE_STALE_MS + 1U, &battery, &view);
    assert(view.stale);
    assert(view.overall == BADGE_OVERALL_OFFLINE);

    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_NET_STATE;
    event.data.net_state = BADGE_NET_ERROR;
    badge_state_apply(&state, &event, 1200U, &action);
    badge_state_view(&state, 1200U, &battery, &view);
    assert(view.overall == BADGE_OVERALL_OFFLINE);
    assert(strcmp(badge_net_state_label(BADGE_NET_CONNECTED), "CONNECTED") == 0);
    assert(strcmp(badge_net_state_label(99U), "NOT SET") == 0);
    assert(strcmp(badge_net_state_label(BADGE_NET_ERROR), "ERROR") == 0);
}

static void test_protocol_config_and_json(void)
{
    badge_netcfg_t cfg;
    char ack[160];
    static const char line[] =
        "{\"type\":\"config\",\"v\":1,\"wifi_ssid\":\"Home \\\"5G\\\"\","
        "\"wifi_password\":\"p@ss\\\\word\","
        "\"opencode_url\":\"http://192.168.1.20:4096\","
        "\"opencode_password\":\"secret\",\"interval\":5}";
    static const char unicode_line[] =
        "{\"type\":\"config\",\"v\":1,\"wifi_ssid\":\"Caf\\u00e9\","
        "\"clear_opencode\":true,\"extra\":{\"a\":[1,true,null]}}";
    badge_json_t *json;

    assert(badge_protocol_parse_config(line, strlen(line), &cfg));
    assert(cfg.has_wifi_ssid && strcmp(cfg.wifi_ssid, "Home \"5G\"") == 0);
    assert(cfg.has_wifi_password && strcmp(cfg.wifi_password, "p@ss\\word") == 0);
    assert(cfg.has_opencode_url &&
           strcmp(cfg.opencode_url, "http://192.168.1.20:4096") == 0);
    assert(cfg.has_opencode_password && strcmp(cfg.opencode_password, "secret") == 0);
    assert(cfg.has_interval && cfg.interval_s == 5U);
    assert(!cfg.clear_wifi && !cfg.clear_opencode);

    assert(badge_protocol_parse_config(unicode_line, strlen(unicode_line), &cfg));
    assert(strcmp(cfg.wifi_ssid, "Caf\xc3\xa9") == 0);
    assert(cfg.clear_opencode);

    assert(!badge_protocol_parse_config("{\"type\":\"config\",\"v\":2}",
                                        strlen("{\"type\":\"config\",\"v\":2}"), &cfg));
    assert(!badge_protocol_parse_config("{\"type\":\"snapshot\",\"v\":1}",
                                        strlen("{\"type\":\"snapshot\",\"v\":1}"), &cfg));
    assert(!badge_protocol_parse_config("{\"type\":\"config\",\"v\":1,\"interval\":0}",
                                        strlen("{\"type\":\"config\",\"v\":1,\"interval\":0}"),
                                        &cfg));
    assert(!badge_protocol_parse_config("{\"type\":\"config\",\"v\":1,\"wifi_ssid\":\"x\",}",
                                        strlen("{\"type\":\"config\",\"v\":1,\"wifi_ssid\":\"x\",}"),
                                        &cfg));
    {
        char long_line[128];
        char ssid[34];
        memset(ssid, 'a', 33U);
        ssid[33] = '\0';
        (void)snprintf(long_line, sizeof(long_line),
                       "{\"type\":\"config\",\"v\":1,\"wifi_ssid\":\"%s\"}", ssid);
        assert(!badge_protocol_parse_config(long_line, strlen(long_line), &cfg));
    }
    assert(badge_protocol_format_config_ack(ack, sizeof(ack), true, NULL) == strlen(ack));
    assert(strcmp(ack, "{\"type\":\"config_ack\",\"v\":1,\"ok\":true}\n") == 0);
    assert(badge_protocol_format_config_ack(ack, sizeof(ack), false, "invalid config") ==
           strlen(ack));
    assert(strstr(ack, "\"ok\":false") != NULL);
    assert(strstr(ack, "\"error\":\"invalid config\"") != NULL);

    json = badge_json_parse("{\"a\":[1,-2.5,true,false,null,\"x\\u00e9\"],\"b\":{\"c\":3}}",
                            strlen("{\"a\":[1,-2.5,true,false,null,\"x\\u00e9\"],\"b\":{\"c\":3}}"));
    assert(json != NULL);
    assert(badge_json_object_get(json, "b") != NULL);
    assert(strcmp(badge_json_string(badge_json_array_first(
                      badge_json_object_get(json, "a"))->next->next->next->next->next),
                  "x\xc3\xa9") == 0);
    badge_json_free(json);
    assert(badge_json_parse("{\"a\":}", strlen("{\"a\":}")) == NULL);
    assert(badge_json_parse("[1,2] trailing", strlen("[1,2] trailing")) == NULL);
}

static void test_opencode_snapshot(void)
{
    static const char sessions[] =
        "[{\"id\":\"ses_old\",\"title\":\"Old inactive task\",\"version\":\"1.0.0\","
        "\"time\":{\"created\":1000,\"updated\":1700000000000},"
        "\"agent\":\"build\",\"model\":{\"id\":\"fallback-model\"},"
        "\"tokens\":{\"input\":100,\"output\":20,\"reasoning\":0}},"
        "{\"id\":\"ses_new\",\"title\":\"Fix the \\u4e2d\\u6587 badge title\","
        "\"version\":\"1.2.3\","
        "\"time\":{\"created\":1000,\"updated\":1700000100000}},"
        "{\"id\":\"ses_busy\",\"title\":\"Build firmware\","
        "\"time\":{\"created\":1000,\"updated\":1700000050000}}]";
    static const char statuses[] =
        "{\"ses_busy\":{\"type\":\"busy\"},\"ses_old\":{\"type\":\"retry\"}}";
    static const char permissions[] =
        "[{\"id\":\"per_1\",\"sessionID\":\"ses_busy\",\"permission\":\"bash\","
        "\"patterns\":[\"rm -rf build\"]},"
        "{\"id\":\"per_2\",\"sessionID\":\"ses_old\",\"permission\":\"edit\",\"patterns\":[]}]";
    static const char questions[] =
        "[{\"id\":\"que_1\",\"sessionID\":\"ses_new\","
        "\"questions\":[{\"question\":\"Which target?\",\"header\":\"Target\"}]}]";
    static const char messages_new[] =
        "{\"data\":[{\"info\":{\"role\":\"user\",\"time\":{\"created\":1}},\"parts\":[]},"
        "{\"info\":{\"role\":\"assistant\",\"agent\":\"plan\","
        "\"model\":{\"id\":\"claude-sonnet-4\"},\"time\":{\"created\":10},"
        "\"tokens\":{\"input\":1000,\"output\":500,\"reasoning\":50}},"
        "\"parts\":[{\"type\":\"text\",\"text\":\"working\"},{\"type\":\"tool\",\"name\":\"bash\"}]},"
        "{\"info\":{\"role\":\"assistant\",\"agent\":\"build\","
        "\"model\":{\"id\":\"gpt-5.2\"},\"time\":{\"created\":20},"
        "\"tokens\":{\"input\":2000,\"output\":250,\"reasoning\":0}},"
        "\"parts\":[{\"type\":\"tool\",\"name\":\"read_file\"}]}]}";
    static const char messages_busy[] =
        "[{\"info\":{\"role\":\"assistant\",\"agent\":\"build\",\"modelID\":\"gpt-5.2-mini\","
        "\"time\":{\"created\":5},\"tokens\":{\"input\":10,\"output\":5}},"
        "\"parts\":[{\"type\":\"tool\",\"name\":\"edit\"}]}]";
    char ids[BADGE_OC_DETAIL_MAX][BADGE_ID_MAX];
    size_t id_count = 0U;
    badge_oc_detail_t details[BADGE_OC_DETAIL_MAX];
    size_t detail_count = 0U;
    badge_snapshot_t snapshot;
    char auth[128];
    uint32_t unix_time = 0U;
    char sanitized[32];

    assert(badge_opencode_basic_auth("s3cret", auth, sizeof(auth)));
    assert(strcmp(auth, "Basic b3BlbmNvZGU6czNjcmV0") == 0);
    assert(!badge_opencode_basic_auth("s3cret", auth, 8U));
    assert(badge_opencode_parse_http_date("Sun, 20 Dec 2026 02:05:36 GMT", &unix_time));
    assert(unix_time == 1797732336U);
    assert(!badge_opencode_parse_http_date("not a date", &unix_time));
    badge_opencode_sanitize("  a\nb\tc\x01" "d\xc3\xa9  ", sanitized, sizeof(sanitized));
    assert(strcmp(sanitized, "a b c?d?") == 0);

    assert(badge_opencode_select_sessions(sessions, strlen(sessions), ids, &id_count));
    assert(id_count == 3U);
    assert(strcmp(ids[0], "ses_new") == 0);
    assert(strcmp(ids[1], "ses_busy") == 0);
    assert(strcmp(ids[2], "ses_old") == 0);

    memset(details, 0, sizeof(details));
    assert(badge_opencode_extract_detail(messages_new, strlen(messages_new), &details[0]));
    strcpy(details[0].session_id, "ses_new");
    assert(strcmp(details[0].agent, "build") == 0);
    assert(strcmp(details[0].model, "gpt-5.2") == 0);
    assert(strcmp(details[0].tool, "read_file") == 0);
    assert(details[0].tokens == 2250U);
    assert(badge_opencode_extract_detail(messages_busy, strlen(messages_busy), &details[1]));
    strcpy(details[1].session_id, "ses_busy");
    assert(strcmp(details[1].agent, "build") == 0);
    assert(strcmp(details[1].model, "gpt-5.2-mini") == 0);
    assert(strcmp(details[1].tool, "edit") == 0);
    assert(details[1].tokens == 15U);
    detail_count = 2U;

    assert(badge_opencode_build_snapshot(
        sessions, strlen(sessions), statuses, strlen(statuses), permissions,
        strlen(permissions), questions, strlen(questions), details, detail_count, 42U,
        1700000200U, "desk-01", &snapshot));
    assert(snapshot.seq == 42U);
    assert(strcmp(snapshot.host, "desk-01") == 0);
    assert(strcmp(snapshot.oc_version, "1.2.3") == 0);
    assert(snapshot.host_time == 1700000200U);
    assert(snapshot.overall == BADGE_OVERALL_WAITING);
    assert(snapshot.busy_count == 2U);
    assert(snapshot.idle_count == 1U);
    assert(snapshot.total_sessions == 3U);
    assert(snapshot.total_tokens == 2385U);
    assert(snapshot.session_count == 3U);
    assert(strcmp(snapshot.sessions[0].id, "ses_new") == 0);
    assert(strcmp(snapshot.sessions[0].title, "Fix the ?? badge title") == 0);
    assert(snapshot.sessions[0].state == BADGE_SESSION_IDLE);
    assert(snapshot.sessions[0].age_s == 100U);
    assert(strcmp(snapshot.sessions[1].id, "ses_busy") == 0);
    assert(snapshot.sessions[1].state == BADGE_SESSION_BUSY);
    assert(strcmp(snapshot.sessions[1].tool, "edit") == 0);
    assert(strcmp(snapshot.sessions[2].id, "ses_old") == 0);
    assert(snapshot.sessions[2].state == BADGE_SESSION_RETRY);
    assert(strcmp(snapshot.sessions[2].agent, "build") == 0);
    assert(strcmp(snapshot.sessions[2].model, "fallback-model") == 0);
    assert(snapshot.sessions[2].tokens == 120U);
    assert(snapshot.prompt_count == 3U);
    assert(strcmp(snapshot.prompts[0].id, "per_1") == 0);
    assert(strcmp(snapshot.prompts[0].title, "bash rm -rf build") == 0);
    assert(snapshot.prompts[0].kind == BADGE_PROMPT_PERMISSION);
    assert(strcmp(snapshot.prompts[1].title, "edit") == 0);
    assert(strcmp(snapshot.prompts[2].id, "que_1") == 0);
    assert(strcmp(snapshot.prompts[2].title, "Which target?") == 0);
    assert(snapshot.prompts[2].kind == BADGE_PROMPT_QUESTION);

    assert(badge_opencode_build_snapshot(
        "[]", 2U, NULL, 0U, NULL, 0U, NULL, 0U, NULL, 0U, 1U, 100U, "h", &snapshot));
    assert(snapshot.overall == BADGE_OVERALL_IDLE);
    assert(snapshot.session_count == 0U);
    assert(!badge_opencode_build_snapshot("{}", 2U, NULL, 0U, NULL, 0U, NULL, 0U, NULL, 0U,
                                          1U, 100U, "h", &snapshot));
}

static void test_protocol_parse_ai(void)
{
    badge_ai_msg_t msg;
    static const char ask[] =
        "{\"type\":\"ai\",\"v\":1,\"phase\":\"ask\",\"text\":\"What is the weather?\"}";
    static const char answer[] =
        "{\"type\":\"ai\",\"v\":1,\"phase\":\"answer\","
        "\"text\":\"Line1\\nLine2 \\u00e9 ok\",\"extra\":{\"a\":[1,true]}}";
    static const char error[] =
        "{\"type\":\"ai\",\"v\":1,\"phase\":\"error\",\"text\":\"HTTP 401 bad key\"}";
    static const char *const bad[] = {
        "",
        "{}",
        "{\"type\":\"snapshot\",\"v\":1,\"phase\":\"ask\",\"text\":\"x\"}",
        "{\"type\":\"ai\",\"v\":2,\"phase\":\"ask\",\"text\":\"x\"}",
        "{\"type\":\"ai\",\"v\":1,\"phase\":\"other\",\"text\":\"x\"}",
        "{\"type\":\"ai\",\"v\":1,\"text\":\"x\"}",
        "{\"type\":\"ai\",\"v\":1,\"phase\":\"ask\"} trailing",
        "{\"type\":\"ai\",\"v\":1,\"phase\":\"ask\",\"text\":7}",
    };
    size_t i;

    assert(badge_protocol_parse_ai(ask, strlen(ask), &msg));
    assert(msg.kind == BADGE_AI_KIND_ASK);
    assert(strcmp(msg.text, "What is the weather?") == 0);

    assert(badge_protocol_parse_ai(answer, strlen(answer), &msg));
    assert(msg.kind == BADGE_AI_KIND_ANSWER);
    assert(strcmp(msg.text, "Line1 Line2 ? ok") == 0);

    assert(badge_protocol_parse_ai(error, strlen(error), &msg));
    assert(msg.kind == BADGE_AI_KIND_ERROR);
    assert(strcmp(msg.text, "HTTP 401 bad key") == 0);

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        bool ok = badge_protocol_parse_ai(bad[i], strlen(bad[i]), &msg);
        if (ok) {
            fprintf(stderr, "unexpected AI accept for case %zu: %s\n", i, bad[i]);
            assert(0);
        }
        assert(msg.text[0] == '\0');
    }
    assert(!badge_protocol_parse_ai(NULL, 0U, &msg));
    assert(!badge_protocol_parse_ai(ask, strlen(ask), NULL));
}

static void test_state_ai_event_and_paging(void)
{
    badge_state_t state;
    badge_event_t event;
    badge_action_t action;
    badge_view_t view;
    badge_battery_input_t battery = { .available = false, .percent = 0U };
    const uint64_t now = 10000U;

    badge_state_init(&state, now);
    badge_state_set_ai_pages(&state, 3U);
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_AI;
    badge_state_apply(&state, &event, now, &action);
    assert(state.screen == BADGE_SCREEN_AI);
    assert(state.ai_page == 0U);
    badge_state_view(&state, now, &battery, &view);
    assert(view.ai_page_count == 3U);
    assert(view.ai_page == 0U);

    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now + 1000U, &action);
    assert(state.ai_page == 1U);
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now + 2000U, &action);
    assert(state.ai_page == 2U);
    event.type = BADGE_EVENT_KEY_DOWN;
    badge_state_apply(&state, &event, now + 3000U, &action);
    assert(state.ai_page == 2U);
    event.type = BADGE_EVENT_KEY_UP;
    badge_state_apply(&state, &event, now + 4000U, &action);
    assert(state.ai_page == 1U);

    badge_state_set_ai_pages(&state, 2U);
    assert(state.ai_page == 1U);
    badge_state_set_ai_pages(&state, 0U);
    assert(state.ai_page_count == 1U);
    assert(state.ai_page == 0U);

    /* A new AI message while in another app wakes and opens AI Bot. */
    state.screen = BADGE_SCREEN_LAUNCHER;
    badge_state_set_ai_pages(&state, 4U);
    state.ai_page = 2U;
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_AI;
    badge_state_apply(&state, &event, now + 5000U, &action);
    assert(state.screen == BADGE_SCREEN_AI);
    assert(state.ai_page == 0U);

    /* Long OK returns home like other apps. */
    memset(&event, 0, sizeof(event));
    event.type = BADGE_EVENT_KEY_OK_LONG;
    badge_state_apply(&state, &event, now + 6000U, &action);
    assert(state.screen == BADGE_SCREEN_LAUNCHER);
}

int main(void)
{
    test_protocol_parse_snapshot();
    test_protocol_truncation_and_ascii();
    test_protocol_rejects_invalid();
    test_protocol_format();
    test_state_link_and_passkey();
    test_state_snapshot_and_staleness();
    test_state_navigation_and_power();
    test_state_launcher_apps();
    test_state_ai_event_and_paging();
    test_prayer_times();
    test_state_sleep_min_auto_off();
    test_state_clock();
    test_state_album_event();
    test_state_format_helpers();
    test_state_profile_update();
    test_state_net_gating();
    test_sprite_surface_and_moods();
    test_png_avatar_decode();
    test_jpeg_album_header_check();
    test_workcard_frame_parser();
    test_workcard_config_parse();
    test_workcard_image_stream();
    test_workcard_identity();
    test_protocol_parse_ai();
    test_protocol_config_and_json();
    test_opencode_snapshot();
    (void)puts("badge core host tests: PASS");
    return 0;
}
