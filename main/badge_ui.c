#include "badge_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "badge_ai.h"
#include "badge_album.h"
#include "badge_png.h"
#include "badge_prayer.h"
#include "badge_sound.h"
#include "badge_sprite.h"
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"

#define UI_W 240
#define UI_H 320
#define UI_MARGIN 16
#define UI_CONTENT_W (UI_W - 2 * UI_MARGIN)
#define UI_LINE_H_12 15
#define UI_LINE_H_14 16
#define UI_LINE_H_20 22

#define COL_BG 0x0B0F14
#define COL_CARD 0x151C24
#define COL_CARD_ALT 0x1B2430
#define COL_LINE 0x2A3744
#define COL_TEXT 0xF2EDE4
#define COL_DIM 0x8B9AA8
#define COL_ACCENT 0xFF8A4C
#define COL_GREEN 0x5FD68A
#define COL_YELLOW 0xF2C14E
#define COL_RED 0xF05D5E
#define COL_BLUE 0x6BB8FF
#define COL_CYAN 0x6BB8FF
#define COL_PURPLE 0xB48EAD
#define COL_PINK 0xE58AA8
#define COL_ALERT_BG 0x5A1014
#define COL_UMT_MAROON 0x8C1D2C
#define COL_UMT_GOLD 0xD9A441
#define COL_UMT_CREAM 0xF4EFE4
#define COL_UMT_NAVY 0x18263A
#define COL_UMT_TEXT 0x4A5560
#define COL_AI 0x9B8CFF

#define SPRITE_PALETTE_BYTES (16U * sizeof(lv_color32_t))

/* Malaysia / UMT Kuala Terengganu. */
#define SOLAT_LATITUDE 5.3302
#define SOLAT_LONGITUDE 103.1408
#define SOLAT_TZ_HOURS 8

/* Palette indices shared with badge_sprite.c. */
static const uint32_t s_sprite_palette[16] = {
    0x080A0C, 0x14161A, 0x5A5F66, 0x39332F, 0x1C2026, 0xE17B52, 0xF08A5D, 0x64C987,
    0xF1C75B, 0xEF4B38, 0x72A7D8, 0xB48EAD, 0xF7E9D7, 0xFFFFFF, 0xD2C3AF, 0x0F1115,
};

typedef struct {
    badge_screen_t screen;
    const char *label;
    const char *symbol;
    uint32_t accent;
} ui_tile_t;

static const ui_tile_t s_tiles[BADGE_TILE_COUNT] = {
    { BADGE_SCREEN_DISPLAY, "Display", LV_SYMBOL_EYE_OPEN, COL_BLUE },
    { BADGE_SCREEN_SOS, "SOS", LV_SYMBOL_WARNING, COL_RED },
    { BADGE_SCREEN_PROFILE, "My Pass", LV_SYMBOL_FILE, COL_ACCENT },
    { BADGE_SCREEN_LINK, "Settings", LV_SYMBOL_SETTINGS, COL_GREEN },
    { BADGE_SCREEN_ALERTS, "Alerts", LV_SYMBOL_BELL, COL_YELLOW },
    { BADGE_SCREEN_MUSIC, "Music", LV_SYMBOL_AUDIO, COL_PURPLE },
    { BADGE_SCREEN_CAMERA, "Camera", LV_SYMBOL_VIDEO, COL_PINK },
    { BADGE_SCREEN_REMOTE, "Remote", LV_SYMBOL_KEYBOARD, COL_BLUE },
    { BADGE_SCREEN_RADIO, "Radio", LV_SYMBOL_WIFI, COL_GREEN },
    { BADGE_SCREEN_SOLAT, "Solat", LV_SYMBOL_TINT, COL_CYAN },
    { BADGE_SCREEN_AI, "AI Bot", LV_SYMBOL_EDIT, COL_AI },
    { BADGE_SCREEN_ALBUM, "Album", LV_SYMBOL_IMAGE, COL_ACCENT },
    { BADGE_SCREEN_COMPANION, "Companion", LV_SYMBOL_SHUFFLE, COL_PINK },
    { BADGE_SCREEN_SESSIONS, "Sessions", LV_SYMBOL_LIST, COL_GREEN },
};

static const int s_tile_pages = (BADGE_TILE_COUNT + BADGE_TILES_PER_PAGE - 1) /
                                BADGE_TILES_PER_PAGE;

static lv_obj_t *s_screen;
static lv_obj_t *s_pages[BADGE_SCREEN_COUNT];
static lv_obj_t *s_link_dot;
static lv_obj_t *s_batt_root;
static lv_obj_t *s_batt_label;
static lv_obj_t *s_batt_fill;
static lv_obj_t *s_footer_hint;

static lv_obj_t *s_launcher_clock;
static lv_obj_t *s_launcher_date;
static lv_obj_t *s_launcher_dots[8];
static lv_obj_t *s_tile_cards[BADGE_TILE_COUNT];
static lv_obj_t *s_tile_icons[BADGE_TILE_COUNT];
static lv_obj_t *s_tile_labels[BADGE_TILE_COUNT];
static int s_launcher_selected = -1;
static int s_launcher_page = -1;

static lv_obj_t *s_app_title;

static lv_obj_t *s_avatar_image;
static lv_obj_t *s_avatar_placeholder;
static lv_obj_t *s_profile_name;
static lv_obj_t *s_profile_title;
static lv_obj_t *s_profile_email;
static lv_image_dsc_t s_avatar_dsc;
static uint32_t s_avatar_revision;
static bool s_profile_name_small;

static lv_obj_t *s_sprite_canvas;
static lv_obj_t *s_mood_label;
static lv_obj_t *s_companion_host;
static lv_obj_t *s_companion_stat_a;
static lv_obj_t *s_companion_stat_b;
static lv_obj_t *s_companion_stat_c;

static lv_obj_t *s_sessions_summary;
static lv_obj_t *s_session_cards[BADGE_SESSION_MAX];
static lv_obj_t *s_session_titles[BADGE_SESSION_MAX];
static lv_obj_t *s_session_subs[BADGE_SESSION_MAX];
static lv_obj_t *s_sessions_empty;

static lv_obj_t *s_alerts_summary;
static lv_obj_t *s_alert_cards[BADGE_PROMPT_MAX];
static lv_obj_t *s_alert_kinds[BADGE_PROMPT_MAX];
static lv_obj_t *s_alert_titles[BADGE_PROMPT_MAX];
static lv_obj_t *s_alert_subs[BADGE_PROMPT_MAX];
static lv_obj_t *s_alerts_empty;

static lv_obj_t *s_link_values[9];

static lv_obj_t *s_display_value;
static lv_obj_t *s_display_bars[BADGE_BRIGHTNESS_LEVEL_COUNT];
static lv_obj_t *s_display_sleep;

static lv_obj_t *s_sos_card;
static lv_obj_t *s_sos_status;
static lv_obj_t *s_sos_detail;
static lv_obj_t *s_sos_name;
static lv_obj_t *s_sos_email;

static lv_obj_t *s_music_name;
static lv_obj_t *s_music_state;
static lv_obj_t *s_music_index;
static lv_obj_t *s_music_bars[6];

static lv_obj_t *s_radio_name;
static lv_obj_t *s_radio_state;
static lv_obj_t *s_radio_index;
static lv_obj_t *s_radio_bars[6];

static lv_obj_t *s_remote_rows[BADGE_REMOTE_ITEM_COUNT];
static lv_obj_t *s_remote_status;

static lv_obj_t *s_solat_location;
static lv_obj_t *s_solat_next;
static lv_obj_t *s_solat_next_sub;
static lv_obj_t *s_solat_row_cards[BADGE_PRAYER_COUNT];
static lv_obj_t *s_solat_names[BADGE_PRAYER_COUNT];
static lv_obj_t *s_solat_times[BADGE_PRAYER_COUNT];
static uint32_t s_solat_day = 0xffffffffU;
static bool s_solat_valid;
static badge_prayer_times_t s_solat_today;
static uint16_t s_solat_tomorrow_fajr;
static int s_solat_last_next = -1;
static uint32_t s_solat_style_day = 0xffffffffU;

static lv_obj_t *s_ai_question_label;
static lv_obj_t *s_ai_answer_label;
static lv_obj_t *s_ai_page_label;
static char s_ai_question_copy[BADGE_AI_QUESTION_MAX];
static char s_ai_answer_copy[BADGE_AI_TEXT_MAX];
static char s_ai_page_buf[BADGE_AI_PAGE_CHARS + 1U];
static uint32_t s_ai_ui_revision = 0xffffffffU;
static uint8_t s_ai_ui_phase = 0xffU;
static int s_ai_ui_page = -1;
static int s_ai_ui_pages = -1;
static uint8_t s_ai_ui_dots = 0xffU;

static int s_display_last_level = -1;
static bool s_sos_last_active;
static bool s_sos_last_blink;
static bool s_sos_initialized;
static bool s_music_equalizer_init;
static bool s_music_last_playing;
static bool s_radio_equalizer_init;
static bool s_radio_last_playing;
static int s_remote_last_index = -1;
static int s_remote_last_refresh = -1;

static lv_obj_t *s_album_overlay;
static lv_obj_t *s_album_image;
static lv_obj_t *s_album_placeholder;
static uint32_t s_album_revision;
static lv_obj_t *s_pair_overlay;
static lv_obj_t *s_pair_code;

static const char *const UI_TAG = "badge_ui";

static LV_ATTRIBUTE_MEM_ALIGN uint8_t s_sprite_buffer[
    LV_DRAW_BUF_SIZE(BADGE_SPRITE_CANVAS_W, BADGE_SPRITE_CANVAS_H, LV_COLOR_FORMAT_I4)];
static badge_surface_t s_sprite_surface;
static bool s_sprite_surface_ready;

static int32_t font_line_height(const lv_font_t *font)
{
    if (font == &lv_font_montserrat_20) {
        return UI_LINE_H_20;
    }
    if (font == &lv_font_montserrat_12) {
        return UI_LINE_H_12;
    }
    return UI_LINE_H_14;
}

static uint32_t text_hash(const char *text)
{
    uint32_t hash = 2166136261U;

    for (; text != NULL && *text != '\0'; ++text) {
        hash ^= (uint8_t)*text;
        hash *= 16777619U;
    }
    return hash == 0U ? 1U : hash;
}

static lv_obj_t *add_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg,
                         int radius, uint32_t border, int border_width)
{
    lv_obj_t *obj = lv_obj_create(parent);

    if (obj == NULL) {
        return NULL;
    }
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(obj, border_width, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    return obj;
}

/* Single-line label with an explicit one-line height so DOTS truncation works
 * instead of wrapping into neighboring elements. */
static lv_obj_t *add_label(lv_obj_t *parent, int x, int y, int w, const char *text,
                           const lv_font_t *font, uint32_t color,
                           lv_text_align_t align)
{
    lv_obj_t *label = lv_label_create(parent);

    if (label == NULL) {
        return NULL;
    }
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, w);
    lv_obj_set_height(label, font_line_height(font));
    lv_obj_set_style_pad_all(label, 0, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, align, 0);
    lv_label_set_text(label, text != NULL ? text : "");
    lv_obj_set_user_data(label, (void *)(uintptr_t)text_hash(text));
    return label;
}

static lv_obj_t *add_wrap_label_align(lv_obj_t *parent, int x, int y, int w, int h,
                                      const char *text, const lv_font_t *font, uint32_t color,
                                      lv_text_align_t align)
{
    lv_obj_t *label = lv_label_create(parent);

    if (label == NULL) {
        return NULL;
    }
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, h);
    lv_obj_set_style_pad_all(label, 0, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, align, 0);
    lv_label_set_text(label, text != NULL ? text : "");
    lv_obj_set_user_data(label, (void *)(uintptr_t)text_hash(text));
    return label;
}

static lv_obj_t *add_wrap_label(lv_obj_t *parent, int x, int y, int w, int h,
                                const char *text, const lv_font_t *font, uint32_t color)
{
    return add_wrap_label_align(parent, x, y, w, h, text, font, color, LV_TEXT_ALIGN_CENTER);
}

static void set_text(lv_obj_t *label, const char *text)
{
    uint32_t hash;

    if (label == NULL) {
        return;
    }
    hash = text_hash(text);
    if ((uintptr_t)lv_obj_get_user_data(label) != (uintptr_t)hash) {
        lv_label_set_text(label, text != NULL ? text : "");
        lv_obj_set_user_data(label, (void *)(uintptr_t)hash);
    }
}

static void set_color(lv_obj_t *obj, uint32_t color)
{
    if (obj != NULL) {
        lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    }
}

static void set_bg(lv_obj_t *obj, uint32_t color)
{
    if (obj != NULL) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    }
}

static void set_border_color(lv_obj_t *obj, uint32_t color)
{
    if (obj != NULL) {
        lv_obj_set_style_border_color(obj, lv_color_hex(color), 0);
    }
}

static uint32_t link_color(badge_link_t link)
{
    switch (link) {
    case BADGE_LINK_SECURE:
        return COL_GREEN;
    case BADGE_LINK_PAIRING:
        return COL_YELLOW;
    case BADGE_LINK_ADVERTISING:
        return COL_BLUE;
    default:
        return COL_RED;
    }
}

static uint32_t net_color(uint8_t state)
{
    switch (state) {
    case BADGE_NET_CONNECTED:
        return COL_GREEN;
    case BADGE_NET_CONNECTING:
        return COL_YELLOW;
    case BADGE_NET_ERROR:
        return COL_RED;
    default:
        return COL_DIM;
    }
}

static uint32_t header_dot_color(const badge_view_t *view)
{
    if (view->net_state == BADGE_NET_CONNECTED || view->link == BADGE_LINK_SECURE) {
        return COL_GREEN;
    }
    if (view->net_state == BADGE_NET_CONNECTING || view->link == BADGE_LINK_PAIRING) {
        return COL_YELLOW;
    }
    if (view->net_state == BADGE_NET_ERROR) {
        return COL_RED;
    }
    return link_color(view->link);
}

static const char *screen_label(badge_screen_t screen)
{
    int i;

    for (i = 0; i < BADGE_TILE_COUNT; ++i) {
        if (s_tiles[i].screen == screen) {
            return s_tiles[i].label;
        }
    }
    return "";
}

static void build_status_header(void)
{
    s_link_dot = add_box(s_screen, UI_MARGIN, 18, 6, 6, COL_DIM, 3, COL_DIM, 0);

    s_batt_root = add_box(s_screen, 166, 14, 60, 18, COL_BG, 0, COL_BG, 0);
    if (s_batt_root != NULL) {
        lv_obj_set_style_bg_opa(s_batt_root, LV_OPA_TRANSP, 0);
        s_batt_label = add_label(s_batt_root, 0, 1, 36, "", &lv_font_montserrat_14, COL_DIM,
                                 LV_TEXT_ALIGN_RIGHT);
        (void)add_box(s_batt_root, 38, 4, 18, 10, COL_BG, 2, COL_DIM, 1);
        s_batt_fill = add_box(s_batt_root, 40, 6, 14, 6, COL_GREEN, 1, COL_GREEN, 0);
        (void)add_box(s_batt_root, 57, 7, 2, 5, COL_DIM, 1, COL_DIM, 0);
    }

    s_launcher_clock = add_label(s_screen, 40, 8, 160, "--:--", &lv_font_montserrat_20,
                                 COL_TEXT, LV_TEXT_ALIGN_CENTER);
    s_launcher_date = add_label(s_screen, 40, 32, 160, "--/--", &lv_font_montserrat_12, COL_DIM,
                                LV_TEXT_ALIGN_CENTER);
    s_app_title = add_label(s_screen, 28, 13, 130, "", &lv_font_montserrat_14, COL_TEXT,
                            LV_TEXT_ALIGN_LEFT);
}

static void build_footer(void)
{
    s_footer_hint = add_label(s_screen, 12, 293, 216, "", &lv_font_montserrat_12, COL_DIM,
                              LV_TEXT_ALIGN_CENTER);
}

static void build_launcher_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_LAUNCHER];
    int i;
    const int dot_size = 6;
    const int gap = 8;
    const int total = s_tile_pages * dot_size + (s_tile_pages - 1) * gap;
    int start_x = (UI_W - total) / 2;

    for (i = 0; i < BADGE_TILE_COUNT; ++i) {
        const int col = i % BADGE_TILE_COLUMNS;
        const int row = (i % BADGE_TILES_PER_PAGE) / BADGE_TILE_COLUMNS;
        const int x = 14 + col * 112;
        const int y = 64 + row * 66;
        lv_obj_t *card = add_box(page, x, y, 100, 58, COL_CARD, 16, COL_LINE, 1);

        s_tile_cards[i] = card;
        if (card == NULL) {
            continue;
        }
        s_tile_icons[i] = add_label(card, 0, 6, 100, s_tiles[i].symbol,
                                    &lv_font_montserrat_20, s_tiles[i].accent,
                                    LV_TEXT_ALIGN_CENTER);
        s_tile_labels[i] = add_label(card, 2, 33, 96, s_tiles[i].label,
                                     &lv_font_montserrat_12, COL_TEXT, LV_TEXT_ALIGN_CENTER);
        lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
    }
    for (i = 0; i < s_tile_pages && i < 8; ++i) {
        s_launcher_dots[i] = add_box(page, start_x + i * (dot_size + gap), 270, dot_size,
                                     dot_size, COL_LINE, dot_size / 2, COL_LINE, 0);
    }
}

static void build_profile_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_PROFILE];
    lv_obj_t *card;
    lv_obj_t *banner_label;
    lv_obj_t *name_label;
    const int avatar_x = (UI_W - BADGE_AVATAR_SIZE) / 2;
    const int card_x = 12;
    const int card_y = 44;
    const int card_w = 216;
    const int card_h = 236;

    card = add_box(page, card_x, card_y, card_w, card_h, COL_UMT_CREAM, 12,
                   COL_UMT_GOLD, 1);
    if (card == NULL) {
        return;
    }

    /* The banner and name plate use styled labels instead of extra boxes and
     * avoid rounded clip_corner layers; this keeps the card light enough for
     * the no-PSRAM ESP32-C3. */
    banner_label = add_label(card, 4, 4, card_w - 10, "UNIVERSITI MALAYSIA TERENGGANU",
                             &lv_font_montserrat_12, 0xF7E3A1, LV_TEXT_ALIGN_CENTER);
    if (banner_label != NULL) {
        lv_obj_set_height(banner_label, 24);
        lv_obj_set_style_pad_top(banner_label, 4, 0);
        lv_obj_set_style_bg_color(banner_label, lv_color_hex(COL_UMT_MAROON), 0);
        lv_obj_set_style_bg_opa(banner_label, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(banner_label, 8, 0);
    }

    (void)add_label(card, 4, 30, card_w - 12, "UMT", &lv_font_montserrat_20,
                    COL_UMT_MAROON, LV_TEXT_ALIGN_CENTER);
    (void)add_label(card, 4, 51, card_w - 12, "STAFF", &lv_font_montserrat_12,
                    COL_UMT_GOLD, LV_TEXT_ALIGN_CENTER);

    /* Photo frame and avatar. */
    (void)add_box(card, avatar_x - card_x - 3, 68, BADGE_AVATAR_SIZE + 6,
                  BADGE_AVATAR_SIZE + 6, 0xFFFFFF, 6, COL_UMT_GOLD, 2);
    s_avatar_placeholder = add_label(page, avatar_x, 155, BADGE_AVATAR_SIZE, "PHOTO",
                                     &lv_font_montserrat_14, COL_UMT_TEXT, LV_TEXT_ALIGN_CENTER);
    s_avatar_image = lv_image_create(page);
    if (s_avatar_image != NULL) {
        lv_obj_set_pos(s_avatar_image, avatar_x, 115);
        lv_obj_set_size(s_avatar_image, BADGE_AVATAR_SIZE, BADGE_AVATAR_SIZE);
        memset(&s_avatar_dsc, 0, sizeof(s_avatar_dsc));
        s_avatar_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_avatar_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        s_avatar_dsc.header.w = BADGE_AVATAR_SIZE;
        s_avatar_dsc.header.h = BADGE_AVATAR_SIZE;
        s_avatar_dsc.header.stride = BADGE_AVATAR_SIZE * 2;
        s_avatar_dsc.data_size = BADGE_AVATAR_SIZE * BADGE_AVATAR_SIZE * 2;
        lv_obj_add_flag(s_avatar_image, LV_OBJ_FLAG_HIDDEN);
    }

    name_label = add_label(card, 4, 172, card_w - 10, "Your Name",
                           &lv_font_montserrat_20, 0xFFFFFF, LV_TEXT_ALIGN_CENTER);
    s_profile_name = name_label;
    if (name_label != NULL) {
        lv_obj_set_height(name_label, 28);
        lv_obj_set_style_pad_top(name_label, 3, 0);
        lv_obj_set_style_bg_color(name_label, lv_color_hex(COL_UMT_NAVY), 0);
        lv_obj_set_style_bg_opa(name_label, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(name_label, 6, 0);
    }
    s_profile_title = add_label(card, 6, 201, card_w - 18, "Designation",
                                &lv_font_montserrat_12, COL_UMT_MAROON, LV_TEXT_ALIGN_CENTER);
    s_profile_email = add_label(card, 6, 216, card_w - 18, "you@example.com",
                                &lv_font_montserrat_12, COL_UMT_TEXT, LV_TEXT_ALIGN_CENTER);
}

static void build_companion_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_COMPANION];
    lv_obj_t *card;

    s_mood_label = add_label(page, UI_MARGIN, 46, UI_CONTENT_W, "OFFLINE",
                             &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_CENTER);
    s_companion_host = add_label(page, UI_MARGIN, 63, UI_CONTENT_W, "Waiting for secure link",
                                 &lv_font_montserrat_14, COL_DIM, LV_TEXT_ALIGN_CENTER);

    s_sprite_canvas = lv_canvas_create(page);
    if (s_sprite_canvas != NULL) {
        unsigned i;
        uint8_t *pixels;

        lv_canvas_set_buffer(s_sprite_canvas, s_sprite_buffer, BADGE_SPRITE_CANVAS_W,
                             BADGE_SPRITE_CANVAS_H, LV_COLOR_FORMAT_I4);
        lv_obj_set_pos(s_sprite_canvas, (UI_W - BADGE_SPRITE_CANVAS_W) / 2, 90);
        for (i = 0; i < 16U; ++i) {
            lv_canvas_set_palette(s_sprite_canvas, (uint8_t)i,
                                  lv_color_to_32(lv_color_hex(s_sprite_palette[i]), LV_OPA_COVER));
        }
        pixels = s_sprite_buffer + SPRITE_PALETTE_BYTES;
        badge_surface_init(&s_sprite_surface, pixels, BADGE_SPRITE_CANVAS_W,
                           BADGE_SPRITE_CANVAS_H);
        s_sprite_surface_ready = true;
    }

    card = add_box(page, UI_MARGIN, 194, UI_CONTENT_W, 76, COL_CARD, 10, COL_LINE, 1);
    if (card != NULL) {
        s_companion_stat_a = add_label(card, 10, 8, 188, "--", &lv_font_montserrat_14, COL_TEXT,
                                       LV_TEXT_ALIGN_LEFT);
        s_companion_stat_b = add_label(card, 10, 30, 188, "--", &lv_font_montserrat_14, COL_TEXT,
                                       LV_TEXT_ALIGN_LEFT);
        s_companion_stat_c = add_label(card, 10, 52, 188, "--", &lv_font_montserrat_14, COL_DIM,
                                       LV_TEXT_ALIGN_LEFT);
    }
}

static void build_sessions_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_SESSIONS];
    int i;

    s_sessions_summary = add_label(page, UI_MARGIN, 48, UI_CONTENT_W, "", &lv_font_montserrat_14,
                                   COL_DIM, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < (int)BADGE_SESSION_MAX; ++i) {
        lv_obj_t *card = add_box(page, UI_MARGIN, 72 + i * 64, UI_CONTENT_W, 58, COL_CARD, 10,
                                 COL_LINE, 1);
        s_session_cards[i] = card;
        if (card != NULL) {
            s_session_titles[i] = add_label(card, 10, 9, 188, "", &lv_font_montserrat_14, COL_TEXT,
                                            LV_TEXT_ALIGN_LEFT);
            s_session_subs[i] = add_label(card, 10, 31, 188, "", &lv_font_montserrat_14, COL_DIM,
                                          LV_TEXT_ALIGN_LEFT);
        }
    }
    s_sessions_empty = add_label(page, UI_MARGIN, 150, UI_CONTENT_W, "No sessions reported yet",
                                 &lv_font_montserrat_14, COL_DIM, LV_TEXT_ALIGN_CENTER);
}

static void build_alerts_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_ALERTS];
    int i;

    s_alerts_summary = add_label(page, UI_MARGIN, 48, UI_CONTENT_W, "", &lv_font_montserrat_14,
                                 COL_DIM, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < (int)BADGE_PROMPT_MAX; ++i) {
        lv_obj_t *card = add_box(page, UI_MARGIN, 72 + i * 66, UI_CONTENT_W, 60, COL_CARD, 10,
                                 COL_LINE, 1);
        s_alert_cards[i] = card;
        if (card != NULL) {
            s_alert_kinds[i] = add_label(card, 10, 5, 188, "", &lv_font_montserrat_14, COL_YELLOW,
                                         LV_TEXT_ALIGN_LEFT);
            s_alert_titles[i] = add_label(card, 10, 22, 188, "", &lv_font_montserrat_14, COL_TEXT,
                                          LV_TEXT_ALIGN_LEFT);
            s_alert_subs[i] = add_label(card, 10, 40, 188, "", &lv_font_montserrat_12, COL_DIM,
                                        LV_TEXT_ALIGN_LEFT);
        }
    }
    s_alerts_empty = add_label(page, UI_MARGIN, 150, UI_CONTENT_W, "No pending requests",
                               &lv_font_montserrat_14, COL_DIM, LV_TEXT_ALIGN_CENTER);
}

static void build_link_page(void)
{
    static const char *const keys[9] = {
        "HOST", "VERSION", "LINK", "WIFI", "DEVICE", "BATTERY", "BRIGHT", "SCREEN OFF", "SOLAT",
    };
    lv_obj_t *page = s_pages[BADGE_SCREEN_LINK];
    int i;

    for (i = 0; i < 9; ++i) {
        (void)add_label(page, UI_MARGIN, 52 + i * 24, 96, keys[i], &lv_font_montserrat_14,
                        COL_DIM, LV_TEXT_ALIGN_LEFT);
        s_link_values[i] = add_label(page, 114, 52 + i * 24, 110, "--", &lv_font_montserrat_14,
                                     COL_TEXT, LV_TEXT_ALIGN_LEFT);
    }
}

static void build_display_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_DISPLAY];
    lv_obj_t *card = add_box(page, UI_MARGIN, 54, UI_CONTENT_W, 168, COL_CARD, 16, COL_LINE, 1);
    int i;

    if (card != NULL) {
        (void)add_label(card, 10, 14, 188, "BRIGHTNESS", &lv_font_montserrat_12, COL_DIM,
                        LV_TEXT_ALIGN_CENTER);
        s_display_value = add_label(card, 10, 36, 188, "100%", &lv_font_montserrat_20, COL_TEXT,
                                    LV_TEXT_ALIGN_CENTER);
        for (i = 0; i < (int)BADGE_BRIGHTNESS_LEVEL_COUNT; ++i) {
            s_display_bars[i] = add_box(card, 20 + i * 44, 78, 36, 16, COL_LINE, 6, COL_LINE, 0);
        }
        (void)add_wrap_label(card, 16, 112, 176, 36,
                             "Use UP / DOWN or OK to change screen brightness.",
                             &lv_font_montserrat_12, COL_DIM);
    }
    s_display_sleep = add_label(page, UI_MARGIN, 238, UI_CONTENT_W, "AUTO SCREEN-OFF: 15 MIN",
                                &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_CENTER);
}

static void build_sos_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_SOS];
    lv_obj_t *card;

    card = add_box(page, UI_MARGIN, 52, UI_CONTENT_W, 220, COL_CARD, 18, COL_RED, 1);
    s_sos_card = card;
    if (card != NULL) {
        (void)add_label(card, 12, 14, 184, "EMERGENCY", &lv_font_montserrat_12, COL_RED,
                        LV_TEXT_ALIGN_CENTER);
        s_sos_status = add_label(card, 12, 34, 184, "STANDBY", &lv_font_montserrat_20, COL_TEXT,
                                 LV_TEXT_ALIGN_CENTER);
        s_sos_detail = add_wrap_label(card, 18, 70, 172, 48,
                                      "Press OK to start the siren and flash the screen.",
                                      &lv_font_montserrat_12, COL_DIM);
        (void)add_box(card, 28, 124, 152, 1, COL_LINE, 0, COL_LINE, 0);
        s_sos_name = add_label(card, 12, 134, 184, "Your Name", &lv_font_montserrat_14, COL_TEXT,
                               LV_TEXT_ALIGN_CENTER);
        s_sos_email = add_label(card, 12, 156, 184, "you@example.com", &lv_font_montserrat_12,
                                COL_DIM, LV_TEXT_ALIGN_CENTER);
        (void)add_label(card, 12, 188, 184, "SIREN + SCREEN FLASH", &lv_font_montserrat_12,
                        COL_YELLOW, LV_TEXT_ALIGN_CENTER);
    }
}

static void build_music_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_MUSIC];
    lv_obj_t *card = add_box(page, UI_MARGIN, 56, UI_CONTENT_W, 196, COL_CARD, 16, COL_LINE, 1);
    int i;

    if (card != NULL) {
        (void)add_label(card, 10, 12, 188, LV_SYMBOL_AUDIO, &lv_font_montserrat_20, COL_PURPLE,
                        LV_TEXT_ALIGN_CENTER);
        s_music_name = add_label(card, 10, 44, 188, "Morning Light", &lv_font_montserrat_14,
                                 COL_TEXT, LV_TEXT_ALIGN_CENTER);
        s_music_state = add_label(card, 10, 66, 188, "PAUSED", &lv_font_montserrat_12, COL_DIM,
                                  LV_TEXT_ALIGN_CENTER);
        for (i = 0; i < 6; ++i) {
            s_music_bars[i] = add_box(card, 59 + i * 16, 128, 10, 12, COL_PURPLE, 3, COL_PURPLE, 0);
        }
        s_music_index = add_label(card, 10, 166, 188, "1 / 3", &lv_font_montserrat_12, COL_DIM,
                                  LV_TEXT_ALIGN_CENTER);
    }
}

static void build_radio_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_RADIO];
    lv_obj_t *card = add_box(page, UI_MARGIN, 56, UI_CONTENT_W, 196, COL_CARD, 16, COL_LINE, 1);
    int i;

    if (card != NULL) {
        (void)add_label(card, 10, 12, 188, LV_SYMBOL_WIFI, &lv_font_montserrat_20, COL_GREEN,
                        LV_TEXT_ALIGN_CENTER);
        s_radio_name = add_label(card, 10, 44, 188, "Focus Noise", &lv_font_montserrat_14,
                                 COL_TEXT, LV_TEXT_ALIGN_CENTER);
        s_radio_state = add_label(card, 10, 66, 188, "PAUSED", &lv_font_montserrat_12, COL_DIM,
                                  LV_TEXT_ALIGN_CENTER);
        for (i = 0; i < 6; ++i) {
            s_radio_bars[i] = add_box(card, 59 + i * 16, 128, 10, 12, COL_GREEN, 3, COL_GREEN, 0);
        }
        s_radio_index = add_label(card, 10, 166, 188, "1 / 3", &lv_font_montserrat_12, COL_DIM,
                                  LV_TEXT_ALIGN_CENTER);
    }
}

static void build_camera_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_CAMERA];
    lv_obj_t *card = add_box(page, UI_MARGIN, 56, UI_CONTENT_W, 202, COL_CARD, 16, COL_LINE, 1);

    if (card != NULL) {
        (void)add_label(card, 10, 16, 188, LV_SYMBOL_VIDEO, &lv_font_montserrat_20, COL_PINK,
                        LV_TEXT_ALIGN_CENTER);
        (void)add_label(card, 10, 50, 188, "NO CAMERA", &lv_font_montserrat_20, COL_TEXT,
                        LV_TEXT_ALIGN_CENTER);
        (void)add_wrap_label(card, 18, 88, 172, 72,
                             "AI Passport has no camera sensor. Push photos from the AI Passport "
                             "app and view them in Album.",
                             &lv_font_montserrat_12, COL_DIM);
        (void)add_label(card, 10, 172, 188, "PRESS OK TO OPEN ALBUM", &lv_font_montserrat_12,
                        COL_ACCENT, LV_TEXT_ALIGN_CENTER);
    }
}

static void build_remote_page(void)
{
    static const char *const items[BADGE_REMOTE_ITEM_COUNT] = {
        "Refresh OpenCode",
        "Screen off",
    };
    lv_obj_t *page = s_pages[BADGE_SCREEN_REMOTE];
    int i;

    for (i = 0; i < BADGE_REMOTE_ITEM_COUNT; ++i) {
        lv_obj_t *row = add_box(page, UI_MARGIN, 64 + i * 54, UI_CONTENT_W, 44, COL_CARD, 14,
                                COL_LINE, 1);
        s_remote_rows[i] = row;
        if (row != NULL) {
            (void)add_label(row, 14, 13, 180, items[i], &lv_font_montserrat_14, COL_TEXT,
                            LV_TEXT_ALIGN_LEFT);
        }
    }
    s_remote_status = add_label(page, UI_MARGIN, 184, UI_CONTENT_W, "REMOTE READY",
                                &lv_font_montserrat_12, COL_GREEN, LV_TEXT_ALIGN_CENTER);
    (void)add_wrap_label(page, 24, 212, 192, 56,
                         "Refresh asks OpenCode for a new snapshot. Screen off turns the display "
                         "dark; press any key to wake.",
                         &lv_font_montserrat_12, COL_DIM);
}

static void build_solat_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_SOLAT];
    int i;

    s_solat_location = add_label(page, UI_MARGIN, 44, UI_CONTENT_W,
                                 "K. TERENGGANU | 20 / 18 DEG",
                                 &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_LEFT);
    s_solat_next = add_label(page, UI_MARGIN, 64, UI_CONTENT_W, "NEXT PRAYER", &lv_font_montserrat_14,
                             COL_ACCENT, LV_TEXT_ALIGN_LEFT);
    s_solat_next_sub = add_label(page, UI_MARGIN, 84, UI_CONTENT_W, "Waiting for clock",
                                 &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < (int)BADGE_PRAYER_COUNT; ++i) {
        lv_obj_t *row = add_box(page, UI_MARGIN, 112 + i * 32, UI_CONTENT_W, 28, COL_CARD, 8,
                                COL_LINE, 1);
        s_solat_row_cards[i] = row;
        if (row != NULL) {
            s_solat_names[i] = add_label(row, 12, 6, 100, badge_prayer_name((uint8_t)i),
                                         &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_LEFT);
            s_solat_times[i] = add_label(row, 112, 5, 84, "--:--", &lv_font_montserrat_14,
                                         COL_TEXT, LV_TEXT_ALIGN_RIGHT);
        }
    }
}

static void build_ai_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_AI];
    lv_obj_t *question_card;
    lv_obj_t *answer_card;

    question_card = add_box(page, UI_MARGIN, 48, UI_CONTENT_W, 54, COL_CARD, 10,
                            COL_LINE, 1);
    if (question_card != NULL) {
        (void)add_label(question_card, 10, 4, UI_CONTENT_W - 20, "YOU",
                        &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_LEFT);
        s_ai_question_label = add_wrap_label_align(question_card, 10, 19, UI_CONTENT_W - 20, 30,
                                                   "Ask anything", &lv_font_montserrat_12,
                                                   COL_TEXT, LV_TEXT_ALIGN_LEFT);
    }
    answer_card = add_box(page, UI_MARGIN, 108, UI_CONTENT_W, 160, COL_CARD, 12,
                          COL_LINE, 1);
    if (answer_card != NULL) {
        (void)add_label(answer_card, 10, 4, UI_CONTENT_W - 20, "AI BOT",
                        &lv_font_montserrat_12, COL_AI, LV_TEXT_ALIGN_LEFT);
        s_ai_answer_label = add_wrap_label_align(answer_card, 10, 20, UI_CONTENT_W - 20, 134,
                                                 "Open the AI Passport Bridge app, type or say "
                                                 "your question. Answers are generated by "
                                                 "OpenCode Go (DeepSeek).",
                                                 &lv_font_montserrat_12, COL_DIM,
                                                 LV_TEXT_ALIGN_LEFT);
    }
    s_ai_page_label = add_label(page, UI_MARGIN, 274, UI_CONTENT_W, "OPENCODE GO + DEEPSEEK",
                                &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_CENTER);
}

static void build_album_overlay(void)
{
    s_album_overlay = add_box(s_screen, 0, 0, UI_W, UI_H, 0x000000, 0, 0x000000, 0);
    if (s_album_overlay == NULL) {
        return;
    }
    s_album_image = lv_image_create(s_album_overlay);
    if (s_album_image != NULL) {
        lv_obj_set_pos(s_album_image, 0, 0);
        lv_obj_set_size(s_album_image, UI_W, UI_H);
        lv_obj_add_flag(s_album_image, LV_OBJ_FLAG_HIDDEN);
    }
    s_album_placeholder = add_wrap_label(s_album_overlay, 24, 130, UI_W - 48, 64,
                                         "NO ALBUM PHOTO\nPush a Full-Screen Album photo from AI Passport",
                                         &lv_font_montserrat_14, COL_DIM);
    lv_obj_add_flag(s_album_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void build_pair_overlay(void)
{
    s_pair_overlay = add_box(s_screen, 0, 0, UI_W, UI_H, COL_BG, 0, COL_BG, 0);
    if (s_pair_overlay == NULL) {
        return;
    }
    (void)add_label(s_pair_overlay, 24, 72, 192, "PAIR WITH HOST", &lv_font_montserrat_20,
                    COL_ACCENT, LV_TEXT_ALIGN_CENTER);
    (void)add_wrap_label(s_pair_overlay, 24, 112, 192, 34,
                         "Enter this passkey on the computer:", &lv_font_montserrat_14, COL_DIM);
    {
        lv_obj_t *plate = add_box(s_pair_overlay, 34, 156, 172, 64, COL_CARD, 14, COL_ACCENT, 2);
        if (plate != NULL) {
            s_pair_code = add_label(plate, 8, 20, 156, "000 000", &lv_font_montserrat_20, COL_TEXT,
                                    LV_TEXT_ALIGN_CENTER);
        }
    }
    (void)add_wrap_label(s_pair_overlay, 24, 240, 192, 34,
                         "The badge opens a secure link after pairing.",
                         &lv_font_montserrat_14, COL_DIM);
    lv_obj_add_flag(s_pair_overlay, LV_OBJ_FLAG_HIDDEN);
}

bool badge_ui_init(void)
{
    int i;

    if (s_screen != NULL) {
        return true;
    }
    s_screen = lv_obj_create(NULL);
    if (s_screen == NULL) {
        return false;
    }
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_screen, UI_W, UI_H);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_screen, 0, 0);
    lv_obj_set_style_border_width(s_screen, 0, 0);

    for (i = 0; i < (int)BADGE_SCREEN_COUNT; ++i) {
        s_pages[i] = add_box(s_screen, 0, 0, UI_W, UI_H, COL_BG, 0, COL_BG, 0);
        if (s_pages[i] == NULL) {
            lv_obj_delete(s_screen);
            s_screen = NULL;
            return false;
        }
        lv_obj_set_style_bg_opa(s_pages[i], LV_OPA_TRANSP, 0);
        lv_obj_add_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
    }

    build_status_header();
    build_footer();

    build_launcher_page();
    build_profile_page();
    build_companion_page();
    build_sessions_page();
    build_alerts_page();
    build_link_page();
    build_display_page();
    build_sos_page();
    build_music_page();
    build_radio_page();
    build_camera_page();
    build_remote_page();
    build_solat_page();
    build_ai_page();
    build_album_overlay();

    build_pair_overlay();

    if (s_sprite_canvas == NULL || s_album_overlay == NULL || s_pair_overlay == NULL) {
        lv_obj_delete(s_screen);
        s_screen = NULL;
        s_sprite_canvas = NULL;
        s_album_overlay = NULL;
        s_album_image = NULL;
        s_album_placeholder = NULL;
        s_pair_overlay = NULL;
        s_sprite_surface_ready = false;
        return false;
    }

    lv_screen_load(s_screen);
    return true;
}

static void format_pair_code(uint32_t passkey, char *buffer, size_t capacity)
{
    uint32_t value = passkey % 1000000U;

    (void)snprintf(buffer, capacity, "%03lu %03lu", (unsigned long)(value / 1000U),
                   (unsigned long)(value % 1000U));
}

static void refresh_header(const badge_view_t *view)
{
    set_bg(s_link_dot, header_dot_color(view));

    if (s_batt_root != NULL) {
        if (!view->battery_available) {
            lv_obj_add_flag(s_batt_root, LV_OBJ_FLAG_HIDDEN);
        } else {
            char text[8];
            uint32_t color = view->battery_bucket == BADGE_BATTERY_LOW
                                 ? COL_RED
                                 : (view->battery_bucket == BADGE_BATTERY_WARN ? COL_YELLOW
                                                                               : COL_GREEN);
            int fill_w = (int)((unsigned)view->battery_percent * 14U / 100U);

            lv_obj_remove_flag(s_batt_root, LV_OBJ_FLAG_HIDDEN);
            (void)snprintf(text, sizeof(text), "%u%%", (unsigned)view->battery_percent);
            set_text(s_batt_label, text);
            set_color(s_batt_label, COL_DIM);
            if (s_batt_fill != NULL) {
                if (fill_w < 1) {
                    fill_w = 1;
                }
                lv_obj_set_width(s_batt_fill, fill_w);
                set_bg(s_batt_fill, color);
            }
        }
    }

    if (view->screen == BADGE_SCREEN_LAUNCHER) {
        char time_text[12];
        char date_text[24];

        lv_obj_remove_flag(s_launcher_clock, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_launcher_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_app_title, LV_OBJ_FLAG_HIDDEN);
        if (view->clock_valid) {
            badge_format_time(view->clock_local_epoch, time_text, sizeof(time_text));
            badge_format_weekday_date(view->clock_local_epoch, date_text, sizeof(date_text));
            set_text(s_launcher_clock, time_text);
            set_text(s_launcher_date, date_text);
            set_color(s_launcher_clock, COL_TEXT);
        } else {
            set_text(s_launcher_clock, "--:--");
            set_text(s_launcher_date, "--/--");
            set_color(s_launcher_clock, COL_DIM);
        }
    } else {
        lv_obj_add_flag(s_launcher_clock, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_launcher_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_app_title, LV_OBJ_FLAG_HIDDEN);
        set_text(s_app_title, screen_label(view->screen));
    }
}

static void refresh_launcher(const badge_view_t *view)
{
    int page = (int)view->launcher_index / BADGE_TILES_PER_PAGE;
    int i;

    if (page >= s_tile_pages) {
        page = s_tile_pages - 1;
    }
    if (s_launcher_selected == (int)view->launcher_index && s_launcher_page == page) {
        return;
    }
    for (i = 0; i < s_tile_pages && i < 8; ++i) {
        if (s_launcher_dots[i] != NULL) {
            set_bg(s_launcher_dots[i], i == page ? COL_ACCENT : COL_LINE);
        }
    }
    s_launcher_selected = (int)view->launcher_index;
    s_launcher_page = page;
    for (i = 0; i < BADGE_TILE_COUNT; ++i) {
        lv_obj_t *card = s_tile_cards[i];

        if (card == NULL) {
            continue;
        }
        if (i / BADGE_TILES_PER_PAGE != page) {
            lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(card, LV_OBJ_FLAG_HIDDEN);
        if (i == (int)view->launcher_index) {
            set_bg(card, COL_CARD_ALT);
            set_border_color(card, s_tiles[i].accent);
            lv_obj_set_style_border_width(card, 2, 0);
        } else {
            set_bg(card, COL_CARD);
            set_border_color(card, COL_LINE);
            lv_obj_set_style_border_width(card, 1, 0);
        }
    }
}

static void refresh_profile(const badge_view_t *view)
{
    bool show_avatar = view->avatar_present && view->avatar_pixels != NULL;
    const char *name = view->profile.name[0] != '\0' ? view->profile.name : "Your Name";
    bool use_small_name_font = false;

    {
        lv_point_t measured;

        lv_text_get_size(&measured, name, &lv_font_montserrat_20, 0, 0, LV_COORD_MAX,
                         LV_TEXT_FLAG_NONE);
        use_small_name_font = measured.x > 200;
    }
    if (s_profile_name != NULL && use_small_name_font != s_profile_name_small) {
        const lv_font_t *font = use_small_name_font ? &lv_font_montserrat_14
                                                    : &lv_font_montserrat_20;
        lv_obj_set_style_text_font(s_profile_name, font, 0);
        lv_obj_set_style_pad_top(s_profile_name, use_small_name_font ? 6 : 3, 0);
        s_profile_name_small = use_small_name_font;
    }
    set_text(s_profile_name, name);
    set_text(s_profile_title,
             view->profile.title[0] != '\0' ? view->profile.title : "Designation");
    set_text(s_profile_email,
             view->profile.email[0] != '\0' ? view->profile.email : "you@example.com");

    if (s_avatar_image == NULL) {
        return;
    }
    if (show_avatar) {
        const uint8_t *pixels = (const uint8_t *)view->avatar_pixels;

        if (s_avatar_revision != view->avatar_revision || s_avatar_dsc.data != pixels) {
            s_avatar_dsc.data = pixels;
            lv_image_cache_drop(&s_avatar_dsc);
            lv_image_set_src(s_avatar_image, &s_avatar_dsc);
            s_avatar_revision = view->avatar_revision;
            lv_obj_invalidate(s_avatar_image);
        }
        if (s_avatar_placeholder != NULL) {
            lv_obj_add_flag(s_avatar_placeholder, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(s_avatar_image, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_avatar_image, LV_OBJ_FLAG_HIDDEN);
        if (s_avatar_placeholder != NULL) {
            lv_obj_remove_flag(s_avatar_placeholder, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void refresh_companion(const badge_view_t *view, uint32_t frame)
{
    char buffer[128];
    char age[16];
    char tokens[16];
    const char *mood_text;
    uint32_t mood_color;
    badge_sprite_mood_t mood;

    switch (view->overall) {
    case BADGE_OVERALL_WORKING:
        mood_text = "WORKING";
        mood_color = COL_ACCENT;
        mood = BADGE_SPRITE_FOCUS;
        break;
    case BADGE_OVERALL_WAITING:
        mood_text = "ALERT";
        mood_color = COL_YELLOW;
        mood = BADGE_SPRITE_ALERT;
        break;
    case BADGE_OVERALL_IDLE:
        mood_text = "IDLE";
        mood_color = COL_GREEN;
        mood = BADGE_SPRITE_IDLE;
        break;
    default:
        mood_text = "OFFLINE";
        mood_color = COL_DIM;
        mood = BADGE_SPRITE_SLEEP;
        break;
    }

    set_text(s_mood_label, mood_text);
    set_color(s_mood_label, mood_color);

    badge_format_age(view->snapshot_age_s, age, sizeof(age));
    if (view->overall == BADGE_OVERALL_OFFLINE) {
        if (view->net_state == BADGE_NET_CONNECTING) {
            set_text(s_companion_host, "Connecting to Wi-Fi");
        } else if (view->net_state == BADGE_NET_ERROR) {
            set_text(s_companion_host, "Wi-Fi / server error");
        } else if (view->net_state == BADGE_NET_CONNECTED) {
            if (!view->has_snapshot) {
                set_text(s_companion_host, "Wi-Fi up - waiting for data");
            } else {
                (void)snprintf(buffer, sizeof(buffer), "Snapshot stale for %s", age);
                set_text(s_companion_host, buffer);
            }
        } else if (view->link != BADGE_LINK_SECURE) {
            set_text(s_companion_host, "Waiting for secure link");
        } else if (!view->has_snapshot) {
            set_text(s_companion_host, "Connected - waiting for data");
        } else {
            (void)snprintf(buffer, sizeof(buffer), "Snapshot stale for %s", age);
            set_text(s_companion_host, buffer);
        }
    } else if (strcmp(age, "now") == 0) {
        (void)snprintf(buffer, sizeof(buffer), "Host %s | now", view->host);
        set_text(s_companion_host, buffer);
    } else {
        (void)snprintf(buffer, sizeof(buffer), "Host %s | %s ago", view->host, age);
        set_text(s_companion_host, buffer);
    }

    if (s_sprite_surface_ready) {
        badge_sprite_render(&s_sprite_surface, mood, frame);
        if (s_sprite_canvas != NULL) {
            lv_obj_invalidate(s_sprite_canvas);
        }
    }

    (void)snprintf(buffer, sizeof(buffer), "%lu running | %lu idle",
                   (unsigned long)view->busy_count, (unsigned long)view->idle_count);
    set_text(s_companion_stat_a, buffer);

    badge_format_tokens(view->total_tokens, tokens, sizeof(tokens));
    (void)snprintf(buffer, sizeof(buffer), "%s tokens | %lu sessions", tokens,
                   (unsigned long)view->total_sessions);
    set_text(s_companion_stat_b, buffer);

    if (view->has_snapshot) {
        (void)snprintf(buffer, sizeof(buffer), "seq %lu | fw %s", (unsigned long)view->seq,
                       BADGE_FW_VERSION);
    } else {
        (void)snprintf(buffer, sizeof(buffer), "fw %s | proto v%u", BADGE_FW_VERSION,
                       (unsigned)BADGE_PROTO_VERSION);
    }
    set_text(s_companion_stat_c, buffer);
}

static void refresh_sessions(const badge_view_t *view)
{
    char buffer[128];
    char age[16];
    int i;

    (void)snprintf(buffer, sizeof(buffer), "%lu total | %lu busy | %lu idle",
                   (unsigned long)view->total_sessions, (unsigned long)view->busy_count,
                   (unsigned long)view->idle_count);
    set_text(s_sessions_summary, buffer);

    if (view->session_count == 0U) {
        lv_obj_remove_flag(s_sessions_empty, LV_OBJ_FLAG_HIDDEN);
        for (i = 0; i < (int)BADGE_SESSION_MAX; ++i) {
            lv_obj_add_flag(s_session_cards[i], LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    lv_obj_add_flag(s_sessions_empty, LV_OBJ_FLAG_HIDDEN);

    for (i = 0; i < (int)BADGE_SESSION_MAX; ++i) {
        if ((uint8_t)i >= view->session_count) {
            lv_obj_add_flag(s_session_cards[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        {
            const badge_session_t *session = &view->sessions[i];
            uint32_t state_color = session->state == BADGE_SESSION_BUSY
                                       ? COL_ACCENT
                                       : (session->state == BADGE_SESSION_RETRY ? COL_YELLOW
                                                                                : COL_DIM);
            lv_obj_remove_flag(s_session_cards[i], LV_OBJ_FLAG_HIDDEN);
            set_text(s_session_titles[i], session->title[0] != '\0' ? session->title : session->id);
            badge_format_age(session->age_s, age, sizeof(age));
            if (session->tool[0] != '\0') {
                (void)snprintf(buffer, sizeof(buffer), "%s | %s | %s",
                               badge_session_state_label(session->state),
                               session->agent[0] != '\0' ? session->agent : "agent",
                               session->tool);
            } else {
                (void)snprintf(buffer, sizeof(buffer), "%s | %s | %s",
                               badge_session_state_label(session->state),
                               session->agent[0] != '\0' ? session->agent : "agent", age);
            }
            set_text(s_session_subs[i], buffer);
            set_color(s_session_subs[i], state_color);
        }
    }
}

static void refresh_alerts(const badge_view_t *view)
{
    char buffer[128];
    int i;

    if (view->prompt_count == 0U) {
        set_text(s_alerts_summary, "All clear - nothing pending");
        lv_obj_remove_flag(s_alerts_empty, LV_OBJ_FLAG_HIDDEN);
        for (i = 0; i < (int)BADGE_PROMPT_MAX; ++i) {
            lv_obj_add_flag(s_alert_cards[i], LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    (void)snprintf(buffer, sizeof(buffer), "%u pending | host approval", (unsigned)view->prompt_count);
    set_text(s_alerts_summary, buffer);
    lv_obj_add_flag(s_alerts_empty, LV_OBJ_FLAG_HIDDEN);

    for (i = 0; i < (int)BADGE_PROMPT_MAX; ++i) {
        if ((uint8_t)i >= view->prompt_count) {
            lv_obj_add_flag(s_alert_cards[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        {
            const badge_prompt_t *prompt = &view->prompts[i];
            bool question = prompt->kind == (uint8_t)BADGE_PROMPT_QUESTION;
            bool uptime = prompt->kind == (uint8_t)BADGE_PROMPT_UPTIME;

            lv_obj_remove_flag(s_alert_cards[i], LV_OBJ_FLAG_HIDDEN);
            set_text(s_alert_kinds[i], badge_prompt_kind_label(prompt->kind));
            set_color(s_alert_kinds[i], uptime ? COL_RED : (question ? COL_BLUE : COL_YELLOW));
            set_text(s_alert_titles[i], prompt->title[0] != '\0' ? prompt->title : prompt->id);
            if (uptime) {
                (void)snprintf(buffer, sizeof(buffer), "Uptime Kuma monitor");
            } else {
                (void)snprintf(buffer, sizeof(buffer), "session %s",
                               prompt->session_id[0] != '\0' ? prompt->session_id : "-");
            }
            set_text(s_alert_subs[i], buffer);
        }
    }
}

static void refresh_link(const badge_view_t *view)
{
    char buffer[64];
    char battery[24];

    if (s_link_values[0] == NULL) {
        return;
    }
    set_text(s_link_values[0], view->has_snapshot && view->host[0] != '\0' ? view->host : "--");
    set_text(s_link_values[1], view->oc_version[0] != '\0' ? view->oc_version : "--");
    set_text(s_link_values[2], badge_link_label(view->link));
    set_color(s_link_values[2], link_color(view->link));
    set_text(s_link_values[3], badge_net_state_label(view->net_state));
    set_color(s_link_values[3], net_color(view->net_state));
    (void)snprintf(buffer, sizeof(buffer), "Badge %s", BADGE_FW_VERSION);
    set_text(s_link_values[4], buffer);

    if (view->battery_available) {
        (void)snprintf(battery, sizeof(battery), "%u%%", (unsigned)view->battery_percent);
        set_text(s_link_values[5], battery);
        set_color(s_link_values[5], view->battery_bucket == BADGE_BATTERY_LOW
                                        ? COL_RED
                                        : (view->battery_bucket == BADGE_BATTERY_WARN ? COL_YELLOW
                                                                                      : COL_GREEN));
    } else {
        set_text(s_link_values[5], "not detected");
        set_color(s_link_values[5], COL_DIM);
    }
    (void)snprintf(buffer, sizeof(buffer), "%u%%", (unsigned)view->brightness_percent);
    set_text(s_link_values[6], buffer);
    if (view->sleep_min == 0U) {
        set_text(s_link_values[7], "Off");
    } else {
        (void)snprintf(buffer, sizeof(buffer), "%lu min", (unsigned long)view->sleep_min);
        set_text(s_link_values[7], buffer);
    }
    set_text(s_link_values[8], "K. TERENGGANU");
}

static void refresh_display(const badge_view_t *view)
{
    char buffer[32];
    int i;

    (void)snprintf(buffer, sizeof(buffer), "%u%%", (unsigned)view->brightness_percent);
    set_text(s_display_value, buffer);
    if (s_display_last_level != (int)view->brightness_level) {
        s_display_last_level = (int)view->brightness_level;
        for (i = 0; i < (int)BADGE_BRIGHTNESS_LEVEL_COUNT; ++i) {
            if (s_display_bars[i] != NULL) {
                set_bg(s_display_bars[i],
                       (uint8_t)i <= view->brightness_level ? COL_BLUE : COL_LINE);
            }
        }
    }
    if (view->sleep_min == 0U) {
        set_text(s_display_sleep, "AUTO SCREEN-OFF: OFF");
    } else {
        (void)snprintf(buffer, sizeof(buffer), "AUTO SCREEN-OFF: %lu MIN",
                       (unsigned long)view->sleep_min);
        set_text(s_display_sleep, buffer);
    }
}

static void refresh_sos(const badge_view_t *view, uint32_t frame)
{
    const char *name = view->profile.name[0] != '\0' ? view->profile.name : "Your Name";
    const char *email = view->profile.email[0] != '\0' ? view->profile.email : "you@example.com";
    bool blink = ((frame / 4U) % 2U) == 0U;

    set_text(s_sos_name, name);
    set_text(s_sos_email, email);
    if (view->sos_active) {
        set_text(s_sos_status, "ALERT ACTIVE");
        set_text(s_sos_detail, "Siren sounding and screen flashing. Press OK to stop.");
        if (!s_sos_initialized || !s_sos_last_active || blink != s_sos_last_blink) {
            set_bg(s_sos_card, blink ? COL_ALERT_BG : COL_CARD);
            set_border_color(s_sos_card, COL_RED);
        }
    } else {
        set_text(s_sos_status, "STANDBY");
        set_text(s_sos_detail, "Press OK to start the siren and flash the screen.");
        if (!s_sos_initialized || s_sos_last_active) {
            set_bg(s_sos_card, COL_CARD);
            set_border_color(s_sos_card, COL_RED);
        }
    }
    s_sos_initialized = true;
    s_sos_last_active = view->sos_active;
    s_sos_last_blink = blink;
}

static void refresh_equalizer(lv_obj_t *const bars[6], bool playing, uint32_t frame,
                              uint32_t color, int base_y, bool force)
{
    int i;

    if (!force && !playing) {
        return;
    }
    for (i = 0; i < 6; ++i) {
        int height = 8;
        int top;

        if (bars[i] == NULL) {
            continue;
        }
        if (playing) {
            height = 10 + (int)((frame / 2U + (uint32_t)i * 3U) % 5U) * 7;
        }
        top = base_y - height;
        lv_obj_set_y(bars[i], top);
        lv_obj_set_height(bars[i], height);
        set_bg(bars[i], playing ? color : COL_LINE);
    }
}

static void refresh_music(const badge_view_t *view, uint32_t frame)
{
    char buffer[32];

    set_text(s_music_name, badge_sound_track_name(view->music_track));
    set_text(s_music_state, view->music_playing ? "PLAYING" : "PAUSED");
    set_color(s_music_state, view->music_playing ? COL_PURPLE : COL_DIM);
    (void)snprintf(buffer, sizeof(buffer), "%u / %u", (unsigned)(view->music_track + 1U),
                   (unsigned)BADGE_MUSIC_TRACK_COUNT);
    set_text(s_music_index, buffer);
    refresh_equalizer(s_music_bars, view->music_playing, frame, COL_PURPLE, 140,
                      !s_music_equalizer_init ||
                          s_music_last_playing != view->music_playing);
    s_music_equalizer_init = true;
    s_music_last_playing = view->music_playing;
}

static void refresh_radio(const badge_view_t *view, uint32_t frame)
{
    char buffer[32];

    set_text(s_radio_name, badge_sound_station_name(view->radio_station));
    set_text(s_radio_state, view->radio_playing ? "ON AIR" : "PAUSED");
    set_color(s_radio_state, view->radio_playing ? COL_GREEN : COL_DIM);
    (void)snprintf(buffer, sizeof(buffer), "%u / %u", (unsigned)(view->radio_station + 1U),
                   (unsigned)BADGE_RADIO_STATION_COUNT);
    set_text(s_radio_index, buffer);
    refresh_equalizer(s_radio_bars, view->radio_playing, frame, COL_GREEN, 140,
                      !s_radio_equalizer_init ||
                          s_radio_last_playing != view->radio_playing);
    s_radio_equalizer_init = true;
    s_radio_last_playing = view->radio_playing;
}

static void refresh_remote(const badge_view_t *view)
{
    int i;

    if (s_remote_last_index != (int)view->remote_index) {
        s_remote_last_index = (int)view->remote_index;
        for (i = 0; i < BADGE_REMOTE_ITEM_COUNT; ++i) {
            lv_obj_t *row = s_remote_rows[i];

            if (row == NULL) {
                continue;
            }
            if (i == (int)view->remote_index) {
                set_bg(row, COL_CARD_ALT);
                set_border_color(row, COL_BLUE);
                lv_obj_set_style_border_width(row, 2, 0);
            } else {
                set_bg(row, COL_CARD);
                set_border_color(row, COL_LINE);
                lv_obj_set_style_border_width(row, 1, 0);
            }
        }
    }
    if (s_remote_last_refresh != (view->refresh_active ? 1 : 0)) {
        s_remote_last_refresh = view->refresh_active ? 1 : 0;
        if (view->refresh_active) {
            set_text(s_remote_status, "REFRESH SENT");
            set_color(s_remote_status, COL_GREEN);
        } else {
            set_text(s_remote_status, "REMOTE READY");
            set_color(s_remote_status, COL_DIM);
        }
    }
}

static void refresh_solat(const badge_view_t *view)
{
    uint32_t day = 0U;
    uint32_t minutes;
    uint8_t next = 0U;
    uint32_t remaining = 0U;
    int i;
    char line[64];

    if (view->clock_valid) {
        day = view->clock_local_epoch / 86400U;
        if (day != s_solat_day) {
            badge_prayer_times_t tomorrow;

            s_solat_day = day;
            s_solat_valid =
                badge_prayer_calculate_day(view->clock_local_epoch, SOLAT_LATITUDE,
                                           SOLAT_LONGITUDE, SOLAT_TZ_HOURS, &s_solat_today);
            memset(&tomorrow, 0, sizeof(tomorrow));
            if (s_solat_valid &&
                badge_prayer_calculate_day(view->clock_local_epoch + 86400U, SOLAT_LATITUDE,
                                           SOLAT_LONGITUDE, SOLAT_TZ_HOURS, &tomorrow)) {
                s_solat_tomorrow_fajr = tomorrow.fajr;
            } else {
                s_solat_valid = false;
            }
        }
    } else {
        s_solat_day = 0xffffffffU;
        s_solat_valid = false;
    }

    if (!s_solat_valid || !view->clock_valid) {
        set_text(s_solat_next, "NEXT PRAYER");
        set_text(s_solat_next_sub, "Waiting for clock");
        for (i = 0; i < (int)BADGE_PRAYER_COUNT; ++i) {
            set_text(s_solat_times[i], "--:--");
        }
        if (s_solat_last_next != -1 || s_solat_style_day != 0U) {
            s_solat_last_next = -1;
            s_solat_style_day = 0U;
            for (i = 0; i < (int)BADGE_PRAYER_COUNT; ++i) {
                set_bg(s_solat_row_cards[i], COL_CARD);
                set_border_color(s_solat_row_cards[i], COL_LINE);
                set_color(s_solat_times[i], COL_TEXT);
            }
        }
        return;
    }

    minutes = (view->clock_local_epoch % 86400U) / 60U;
    for (i = 0; i < (int)BADGE_PRAYER_COUNT; ++i) {
        uint16_t prayer = badge_prayer_minutes(&s_solat_today, (uint8_t)i);

        (void)snprintf(line, sizeof(line), "%02u:%02u", (unsigned)(prayer / 60U),
                       (unsigned)(prayer % 60U));
        set_text(s_solat_times[i], line);
        if ((uint32_t)prayer > minutes) {
            next = (uint8_t)i;
            remaining = (uint32_t)prayer - minutes;
            break;
        }
    }
    if (i == (int)BADGE_PRAYER_COUNT) {
        next = 0U;
        remaining = (1440U - minutes) + (uint32_t)s_solat_tomorrow_fajr;
    }
    if (s_solat_last_next != (int)next || s_solat_style_day != day) {
        s_solat_last_next = (int)next;
        s_solat_style_day = day;
        for (i = 0; i < (int)BADGE_PRAYER_COUNT; ++i) {
            bool is_next = i == (int)next;
            set_bg(s_solat_row_cards[i], is_next ? COL_CARD_ALT : COL_CARD);
            set_border_color(s_solat_row_cards[i], is_next ? COL_ACCENT : COL_LINE);
            set_color(s_solat_times[i], is_next ? COL_ACCENT : COL_TEXT);
        }
    }
    (void)snprintf(line, sizeof(line), "NEXT: %s | %02u:%02u", badge_prayer_name(next),
                   (unsigned)(badge_prayer_minutes(&s_solat_today, next) / 60U),
                   (unsigned)(badge_prayer_minutes(&s_solat_today, next) % 60U));
    set_text(s_solat_next, line);
    if (next == 0U) {
        (void)snprintf(line, sizeof(line), "in %luh %02lum (tomorrow)", (unsigned long)(remaining / 60U),
                       (unsigned long)(remaining % 60U));
    } else {
        (void)snprintf(line, sizeof(line), "in %luh %02lum", (unsigned long)(remaining / 60U),
                       (unsigned long)(remaining % 60U));
    }
    set_text(s_solat_next_sub, line);
}

static void refresh_ai(const badge_view_t *view, uint32_t frame)
{
    uint32_t revision = badge_ai_revision();
    uint8_t phase = badge_ai_phase();
    bool fresh = false;
    int page;

    if (revision != s_ai_ui_revision) {
        s_ai_ui_revision = revision;
        badge_ai_get(s_ai_question_copy, sizeof(s_ai_question_copy),
                     s_ai_answer_copy, sizeof(s_ai_answer_copy));
        s_ai_ui_pages = (int)badge_ai_page_count();
        s_ai_ui_page = -1;
        fresh = true;
        set_text(s_ai_question_label,
                 s_ai_question_copy[0] != '\0' ? s_ai_question_copy : "AI Bot");
    }
    if (phase != s_ai_ui_phase) {
        s_ai_ui_phase = phase;
        s_ai_ui_dots = 0xffU;
        s_ai_ui_page = -1;
        fresh = true;
    }
    page = (int)view->ai_page;
    if (page < 0) {
        page = 0;
    }
    if (s_ai_ui_pages < 1) {
        s_ai_ui_pages = 1;
    }
    if (page >= s_ai_ui_pages) {
        page = s_ai_ui_pages - 1;
    }

    if (phase == BADGE_AI_THINKING) {
        static const char *const dots[4] = { "THINKING", "THINKING.", "THINKING..",
                                             "THINKING..." };
        uint8_t dot = (uint8_t)((frame / 2U) % 4U);

        if (dot != s_ai_ui_dots) {
            s_ai_ui_dots = dot;
            set_text(s_ai_answer_label, dots[dot]);
            set_color(s_ai_answer_label, COL_AI);
        }
        set_text(s_ai_page_label, "OPENCODE GO + DEEPSEEK");
    } else if (phase == BADGE_AI_ANSWER || phase == BADGE_AI_ERROR) {
        if (page != s_ai_ui_page || fresh) {
            size_t length = strlen(s_ai_answer_copy);
            size_t start = (size_t)page * BADGE_AI_PAGE_CHARS;
            size_t count = 0U;

            s_ai_ui_page = page;
            if (start < length) {
                count = length - start;
                if (count > BADGE_AI_PAGE_CHARS) {
                    count = BADGE_AI_PAGE_CHARS;
                }
                memcpy(s_ai_page_buf, s_ai_answer_copy + start, count);
            }
            s_ai_page_buf[count] = '\0';
            set_text(s_ai_answer_label, s_ai_page_buf);
            set_color(s_ai_answer_label, phase == BADGE_AI_ERROR ? COL_RED : COL_TEXT);
        }
        if (s_ai_ui_pages > 1) {
            char label[48];

            (void)snprintf(label, sizeof(label), "PAGE %d/%d  UP/DOWN", page + 1,
                           s_ai_ui_pages);
            set_text(s_ai_page_label, label);
            set_color(s_ai_page_label, COL_DIM);
        } else {
            set_text(s_ai_page_label, "OPENCODE GO + DEEPSEEK");
            set_color(s_ai_page_label, COL_DIM);
        }
    } else {
        set_text(s_ai_question_label, "Ask anything");
        set_text(s_ai_answer_label,
                 "Open the AI Passport Bridge app, type or say your question. Answers are "
                 "generated by OpenCode Go (DeepSeek).");
        set_color(s_ai_answer_label, COL_DIM);
        set_text(s_ai_page_label, "OPENCODE GO + DEEPSEEK");
        set_color(s_ai_page_label, COL_DIM);
    }
}

static void refresh_album(const badge_view_t *view)
{
    if (s_album_overlay == NULL || s_album_image == NULL) {
        return;
    }
    if (view->album_present && view->album_revision != 0U) {
        if (s_album_revision != view->album_revision) {
            lv_image_header_t header;
            lv_result_t info = lv_image_decoder_get_info(BADGE_ALBUM_LVGL_SRC, &header);

            s_album_revision = view->album_revision;
            if (info != LV_RESULT_OK) {
                ESP_LOGW(UI_TAG, "album image info failed for %s", BADGE_ALBUM_LVGL_SRC);
                lv_obj_add_flag(s_album_image, LV_OBJ_FLAG_HIDDEN);
                if (s_album_placeholder != NULL) {
                    set_text(s_album_placeholder, "ALBUM DECODE ERROR");
                    lv_obj_remove_flag(s_album_placeholder, LV_OBJ_FLAG_HIDDEN);
                }
                return;
            }
            ESP_LOGI(UI_TAG, "album image %ux%u cf=%u stride=%u", (unsigned)header.w,
                     (unsigned)header.h, (unsigned)header.cf, (unsigned)header.stride);
            lv_image_set_src(s_album_image, (const void *)NULL);
            lv_image_set_src(s_album_image, BADGE_ALBUM_LVGL_SRC);
        }
        if (s_album_placeholder != NULL) {
            lv_obj_add_flag(s_album_placeholder, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(s_album_image, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_album_image, LV_OBJ_FLAG_HIDDEN);
        if (s_album_placeholder != NULL) {
            lv_obj_remove_flag(s_album_placeholder, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void refresh_footer(const badge_view_t *view)
{
    const char *hint = "HOLD OK  HOME";
    uint32_t color = COL_DIM;

    switch (view->screen) {
    case BADGE_SCREEN_LAUNCHER:
        hint = "OK OPEN   HOLD OFF";
        break;
    case BADGE_SCREEN_DISPLAY:
        hint = "UP/DOWN ADJUST   HOLD HOME";
        break;
    case BADGE_SCREEN_SOS:
        hint = "OK START/STOP   HOLD HOME";
        color = view->sos_active ? COL_RED : COL_DIM;
        break;
    case BADGE_SCREEN_MUSIC:
        hint = "OK PLAY  UP/DOWN TRACK";
        break;
    case BADGE_SCREEN_RADIO:
        hint = "OK PLAY  UP/DOWN STATION";
        break;
    case BADGE_SCREEN_REMOTE:
        hint = "UP/DOWN SELECT   OK RUN";
        break;
    case BADGE_SCREEN_CAMERA:
        hint = "OK OPEN ALBUM   HOLD HOME";
        break;
    case BADGE_SCREEN_AI:
        hint = "UP/DOWN SCROLL   HOLD HOME";
        break;
    default:
        break;
    }
    set_text(s_footer_hint, hint);
    set_color(s_footer_hint, color);
}

void badge_ui_refresh(const badge_view_t *view, uint32_t frame)
{
    int i;

    if (s_screen == NULL || view == NULL) {
        return;
    }

    for (i = 0; i < (int)BADGE_SCREEN_COUNT; ++i) {
        if (i == (int)view->screen && view->screen != BADGE_SCREEN_ALBUM) {
            lv_obj_remove_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (s_album_overlay != NULL) {
        if (view->screen == BADGE_SCREEN_ALBUM) {
            refresh_album(view);
            lv_obj_remove_flag(s_album_overlay, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_album_overlay, LV_OBJ_FLAG_HIDDEN);
        }
    }

    refresh_header(view);
    refresh_launcher(view);
    refresh_footer(view);

    refresh_profile(view);
    refresh_companion(view, frame);
    refresh_sessions(view);
    refresh_alerts(view);
    refresh_link(view);
    refresh_display(view);
    refresh_sos(view, frame);
    refresh_music(view, frame);
    refresh_radio(view, frame);
    refresh_remote(view);
    refresh_solat(view);
    refresh_ai(view, frame);

    if (s_pair_overlay != NULL) {
        if (view->passkey_visible) {
            char code[16];
            format_pair_code(view->passkey, code, sizeof(code));
            set_text(s_pair_code, code);
            lv_obj_remove_flag(s_pair_overlay, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_pair_overlay, LV_OBJ_FLAG_HIDDEN);
        }
    }
}
