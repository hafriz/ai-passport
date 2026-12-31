#include "badge_sound.h"

#include <math.h>
#include <stddef.h>

#include "bsp_audio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SOUND_SAMPLE_RATE 16000U
#define SOUND_CHUNK_SAMPLES 320U
#define SOUND_TASK_STACK 4096U
#define SOUND_TASK_PRIORITY 3U
#define SOUND_VOLUME 70U

static const char *const TAG = "badge_sound";

static volatile uint8_t s_requested_mode = BADGE_SOUND_OFF;
static volatile uint8_t s_requested_track;
static volatile bool s_ready;
static TaskHandle_t s_task;

static const char *const s_track_names[BADGE_MUSIC_TRACK_COUNT] = {
    "Morning Light",
    "Focus Pulse",
    "Sunset Chill",
};
static const char *const s_station_names[BADGE_RADIO_STATION_COUNT] = {
    "Focus Noise",
    "Ocean Waves",
    "Gentle Rain",
};

static const int8_t s_sine[256] = {
       0,    3,    6,    9,   12,   16,   19,   22,   25,   28,   31,   34,   37,   40,   43,   46,
      49,   51,   54,   57,   60,   63,   65,   68,   71,   73,   76,   78,   81,   83,   85,   88,
      90,   92,   94,   96,   98,  100,  102,  104,  106,  107,  109,  111,  112,  113,  115,  116,
     117,  118,  120,  121,  122,  122,  123,  124,  125,  125,  126,  126,  126,  127,  127,  127,
     127,  127,  127,  127,  126,  126,  126,  125,  125,  124,  123,  122,  122,  121,  120,  118,
     117,  116,  115,  113,  112,  111,  109,  107,  106,  104,  102,  100,   98,   96,   94,   92,
      90,   88,   85,   83,   81,   78,   76,   73,   71,   68,   65,   63,   60,   57,   54,   51,
      49,   46,   43,   40,   37,   34,   31,   28,   25,   22,   19,   16,   12,    9,    6,    3,
       0,   -3,   -6,   -9,  -12,  -16,  -19,  -22,  -25,  -28,  -31,  -34,  -37,  -40,  -43,  -46,
     -49,  -51,  -54,  -57,  -60,  -63,  -65,  -68,  -71,  -73,  -76,  -78,  -81,  -83,  -85,  -88,
     -90,  -92,  -94,  -96,  -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
    -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
    -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100,  -98,  -96,  -94,  -92,
     -90,  -88,  -85,  -83,  -81,  -78,  -76,  -73,  -71,  -68,  -65,  -63,  -60,  -57,  -54,  -51,
     -49,  -46,  -43,  -40,  -37,  -34,  -31,  -28,  -25,  -22,  -19,  -16,  -12,   -9,   -6,   -3,
};

typedef struct {
    const uint16_t *freq;
    const uint16_t *duration_ms;
    uint8_t count;
} melody_t;

static const uint16_t s_melody0[] = {523, 659, 784, 1047, 784, 659, 440, 523};
static const uint16_t s_melody0_ms[] = {220, 220, 220, 320, 220, 220, 220, 320};
static const uint16_t s_melody1[] = {262, 392, 523, 392, 330, 392, 294, 392};
static const uint16_t s_melody1_ms[] = {280, 280, 240, 280, 280, 280, 240, 280};
static const uint16_t s_melody2[] = {440, 523, 659, 587, 523, 440, 392, 440};
static const uint16_t s_melody2_ms[] = {340, 300, 340, 300, 340, 300, 300, 420};

static const melody_t s_melodies[BADGE_MUSIC_TRACK_COUNT] = {
    { s_melody0, s_melody0_ms, (uint8_t)(sizeof(s_melody0) / sizeof(s_melody0[0])) },
    { s_melody1, s_melody1_ms, (uint8_t)(sizeof(s_melody1) / sizeof(s_melody1[0])) },
    { s_melody2, s_melody2_ms, (uint8_t)(sizeof(s_melody2) / sizeof(s_melody2[0])) },
};

static uint32_t phase_increment(uint32_t hz)
{
    return (uint32_t)(((uint64_t)hz << 32) / SOUND_SAMPLE_RATE);
}

static int16_t sine_sample(uint32_t *phase, uint32_t increment)
{
    uint8_t index;

    *phase += increment;
    index = (uint8_t)(*phase >> 24);
    return s_sine[index];
}

static int32_t note_envelope(uint32_t position, uint32_t length)
{
    uint32_t attack = position < 160U ? position : 160U;
    uint32_t remaining = length > position ? length - position : 0U;
    uint32_t release = remaining < 200U ? remaining : 200U;

    return (int32_t)(attack * release / (160U * 200U) * 1000U);
}

static void fill_music(int16_t *pcm, size_t samples, uint8_t track, uint32_t *phase,
                       uint8_t *note_index, uint32_t *note_position)
{
    const melody_t *melody = &s_melodies[track % BADGE_MUSIC_TRACK_COUNT];
    size_t i;

    for (i = 0U; i < samples; ++i) {
        const uint8_t index = *note_index;
        const uint32_t duration =
            (uint32_t)melody->duration_ms[index] * SOUND_SAMPLE_RATE / 1000U;
        const uint16_t freq = melody->freq[index];
        int32_t value = 0;

        if (freq != 0U) {
            int32_t envelope = note_envelope(*note_position, duration);
            int32_t sample = sine_sample(phase, phase_increment(freq));
            value = sample * 5200 / 127 * envelope / 1000;
        }
        ++(*note_position);
        if (*note_position >= duration) {
            *note_position = 0U;
            *note_index = (uint8_t)((index + 1U) % melody->count);
        }
        pcm[i] = (int16_t)value;
    }
}

static uint32_t next_random(uint32_t *state)
{
    uint32_t x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void fill_radio(int16_t *pcm, size_t samples, uint8_t station, uint32_t *rng,
                       int32_t *filter, uint32_t *lfo_phase)
{
    size_t i;

    for (i = 0U; i < samples; ++i) {
        int32_t noise = (int32_t)(int16_t)(next_random(rng) >> 16);
        int32_t value;

        if (station == 0U) {
            /* Brown-ish low rumble for focus. */
            *filter += (noise - *filter) >> 4;
            value = *filter * 3 / 2;
        } else if (station == 1U) {
            /* Soft filtered surf with a slow swell. */
            int32_t lfo;
            *lfo_phase += (uint32_t)(((uint64_t)1U << 32) / (SOUND_SAMPLE_RATE * 4U));
            lfo = 64 + (int32_t)s_sine[(uint8_t)(*lfo_phase >> 24)] * 48 / 127;
            *filter += (noise - *filter) >> 3;
            value = *filter * lfo / 80;
        } else {
            /* Light rain hiss. */
            *filter += (noise - *filter) >> 2;
            value = (noise - *filter) / 3;
        }
        if (value > 9000) {
            value = 9000;
        } else if (value < -9000) {
            value = -9000;
        }
        pcm[i] = (int16_t)value;
    }
}

static void fill_sos(int16_t *pcm, size_t samples, uint32_t *phase, uint32_t *lfo_phase)
{
    size_t i;

    for (i = 0U; i < samples; ++i) {
        int32_t modulation;
        int32_t frequency;
        int32_t value;

        *lfo_phase += (uint32_t)(((uint64_t)1U << 32) / (SOUND_SAMPLE_RATE * 1U));
        modulation = s_sine[(uint8_t)(*lfo_phase >> 24)];
        frequency = 950 + modulation * 360 / 127;
        value = sine_sample(phase, phase_increment((uint32_t)frequency));
        value = value * 9000 / 127;
        pcm[i] = (int16_t)value;
    }
}

static void sound_task(void *arg)
{
    int16_t pcm[SOUND_CHUNK_SAMPLES];
    uint8_t mode = BADGE_SOUND_OFF;
    uint8_t track = 0U;
    bool audio_ready = false;
    uint32_t phase = 0U;
    uint32_t lfo_phase = 0U;
    uint32_t rng = 0x1234567U;
    int32_t filter = 0;
    uint8_t note_index = 0U;
    uint32_t note_position = 0U;

    (void)arg;
    for (;;) {
        uint8_t requested = s_requested_mode;
        uint8_t requested_track = s_requested_track;

        if (requested == BADGE_SOUND_OFF) {
            if (mode != BADGE_SOUND_OFF && audio_ready) {
                static const int16_t silence[SOUND_CHUNK_SAMPLES] = { 0 };

                (void)bsp_audio_write(silence, sizeof(silence));
            }
            mode = BADGE_SOUND_OFF;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (!audio_ready) {
            esp_err_t err = bsp_audio_init();
            if (err == ESP_OK) {
                err = bsp_audio_set_format(SOUND_SAMPLE_RATE, 16U, 1U);
            }
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "audio init failed: %s", esp_err_to_name(err));
                s_ready = false;
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            bsp_audio_set_volume(SOUND_VOLUME);
            audio_ready = true;
            s_ready = true;
            ESP_LOGI(TAG, "audio ready");
        }
        if (mode != requested || track != requested_track) {
            mode = requested;
            track = requested_track;
            phase = 0U;
            lfo_phase = 0U;
            note_index = 0U;
            note_position = 0U;
            filter = 0;
        }
        if (mode == BADGE_SOUND_MUSIC) {
            fill_music(pcm, SOUND_CHUNK_SAMPLES, track, &phase, &note_index, &note_position);
        } else if (mode == BADGE_SOUND_RADIO) {
            fill_radio(pcm, SOUND_CHUNK_SAMPLES, track % BADGE_RADIO_STATION_COUNT, &rng,
                       &filter, &lfo_phase);
        } else {
            fill_sos(pcm, SOUND_CHUNK_SAMPLES, &phase, &lfo_phase);
        }
        if (bsp_audio_write(pcm, sizeof(pcm)) != ESP_OK) {
            s_ready = false;
            audio_ready = false;
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

void badge_sound_init(void)
{
    if (s_task != NULL) {
        return;
    }
    if (xTaskCreate(sound_task, "badge_sound", SOUND_TASK_STACK, NULL, SOUND_TASK_PRIORITY,
                    &s_task) != pdPASS) {
        ESP_LOGW(TAG, "sound task creation failed");
    }
}

void badge_sound_set(badge_sound_t mode, uint8_t track)
{
    if (mode != BADGE_SOUND_OFF && s_task == NULL) {
        badge_sound_init();
    }
    s_requested_track = track;
    s_requested_mode = (uint8_t)mode;
}

bool badge_sound_ready(void)
{
    return s_ready;
}

const char *badge_sound_track_name(uint8_t track)
{
    return s_track_names[track % BADGE_MUSIC_TRACK_COUNT];
}

const char *badge_sound_station_name(uint8_t station)
{
    return s_station_names[station % BADGE_RADIO_STATION_COUNT];
}
