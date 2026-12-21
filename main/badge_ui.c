#include "badge_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "badge_album.h"
#include "badge_png.h"
#include "badge_sprite.h"
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"

#define UI_W 240
#define UI_H 320
#define UI_PAGE_COUNT_BADGE ((int)BADGE_SCREEN_COUNT)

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

#define SPRITE_PALETTE_BYTES (16U * sizeof(lv_color32_t))

/* Palette indices shared with badge_sprite.c. */
static const uint32_t s_sprite_palette[16] = {
    0x080A0C, 0x14161A, 0x5A5F66, 0x39332F, 0x1C2026, 0xE17B52, 0xF08A5D, 0x64C987,
    0xF1C75B, 0xEF4B38, 0x72A7D8, 0xB48EAD, 0xF7E9D7, 0xFFFFFF, 0xD2C3AF, 0x0F1115,
};

static lv_obj_t *s_screen;
static lv_obj_t *s_pages[UI_PAGE_COUNT_BADGE];
static lv_obj_t *s_dots[UI_PAGE_COUNT_BADGE];
static lv_obj_t *s_link_dot;
static lv_obj_t *s_header_clock;
static lv_obj_t *s_batt_root;
static lv_obj_t *s_batt_label;
static lv_obj_t *s_batt_fill;
static lv_obj_t *s_footer_hint;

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

/* Fixed box for intentional multi-line copy. */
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
    /* DOTS mode temporarily rewrites the stored label text, so compare a
     * hash of the desired text instead of lv_label_get_text(). */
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

static void build_header(void)
{
    s_link_dot = add_box(s_screen, UI_MARGIN, 18, 6, 6, COL_DIM, 3, COL_DIM, 0);
    s_header_clock = add_label(s_screen, 54, 12, 104, "--/-- --:--", &lv_font_montserrat_14,
                               COL_TEXT, LV_TEXT_ALIGN_CENTER);

    s_batt_root = add_box(s_screen, 166, 12, 60, 18, COL_BG, 0, COL_BG, 0);
    if (s_batt_root != NULL) {
        lv_obj_set_style_bg_opa(s_batt_root, LV_OPA_TRANSP, 0);
        s_batt_label = add_label(s_batt_root, 0, 1, 36, "", &lv_font_montserrat_14, COL_DIM,
                                 LV_TEXT_ALIGN_RIGHT);
        (void)add_box(s_batt_root, 38, 4, 18, 10, COL_BG, 2, COL_DIM, 1);
        s_batt_fill = add_box(s_batt_root, 40, 6, 14, 6, COL_GREEN, 1, COL_GREEN, 0);
        (void)add_box(s_batt_root, 57, 7, 2, 5, COL_DIM, 1, COL_DIM, 0);
    }

    (void)add_box(s_screen, UI_MARGIN, 40, UI_CONTENT_W, 1, COL_LINE, 0, COL_LINE, 0);
}

static void build_footer(void)
{
    int i;
    const int dot_size = 6;
    const int gap = 8;
    const int total = UI_PAGE_COUNT_BADGE * dot_size + (UI_PAGE_COUNT_BADGE - 1) * gap;
    int start_x = (UI_W - total) / 2;

    for (i = 0; i < UI_PAGE_COUNT_BADGE; ++i) {
        s_dots[i] = add_box(s_screen, start_x + i * (dot_size + gap), 284, dot_size, dot_size,
                            COL_LINE, dot_size / 2, COL_LINE, 0);
    }
    s_footer_hint = add_label(s_screen, 30, 298, 180, "OK: REFRESH", &lv_font_montserrat_14,
                              COL_DIM, LV_TEXT_ALIGN_CENTER);
}

static void build_profile_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_PROFILE];
    lv_obj_t *profile_card;
    const int avatar_x = (UI_W - BADGE_AVATAR_SIZE) / 2;
    const int avatar_y = 60;
    const int text_y = avatar_y + BADGE_AVATAR_SIZE + 16;

    profile_card = add_box(page, UI_MARGIN, 44, UI_CONTENT_W, 236, COL_CARD, 14, COL_LINE, 1);
    if (profile_card != NULL) {
        s_profile_name = add_label(profile_card, 8, text_y - 44, UI_CONTENT_W - 16, "Your Name",
                                   &lv_font_montserrat_20, COL_TEXT, LV_TEXT_ALIGN_CENTER);
        s_profile_title = add_wrap_label_align(profile_card, 8, text_y - 16, UI_CONTENT_W - 16, 30,
                                               "Designation", &lv_font_montserrat_14, COL_ACCENT,
                                               LV_TEXT_ALIGN_CENTER);
        s_profile_email = add_label(profile_card, 8, text_y + 20, UI_CONTENT_W - 16, "you@example.com",
                                    &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_CENTER);
    }
    (void)add_box(page, avatar_x - 3, avatar_y - 3, BADGE_AVATAR_SIZE + 6,
                  BADGE_AVATAR_SIZE + 6, COL_BG, 16, COL_LINE, 1);
    s_avatar_placeholder = add_label(page, avatar_x,
                                     avatar_y + (BADGE_AVATAR_SIZE - UI_LINE_H_14) / 2,
                                     BADGE_AVATAR_SIZE, "PHOTO", &lv_font_montserrat_14, COL_DIM,
                                     LV_TEXT_ALIGN_CENTER);
    s_avatar_image = lv_image_create(page);
    if (s_avatar_image != NULL) {
        lv_obj_set_pos(s_avatar_image, avatar_x, avatar_y);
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
}

static void build_companion_page(void)
{
    lv_obj_t *page = s_pages[BADGE_SCREEN_COMPANION];
    lv_obj_t *card;

    s_mood_label = add_label(page, UI_MARGIN, 48, UI_CONTENT_W, "OFFLINE",
                             &lv_font_montserrat_12, COL_DIM, LV_TEXT_ALIGN_CENTER);
    s_companion_host = add_label(page, UI_MARGIN, 65, UI_CONTENT_W, "Waiting for secure link",
                                 &lv_font_montserrat_14, COL_DIM, LV_TEXT_ALIGN_CENTER);

    s_sprite_canvas = lv_canvas_create(page);
    if (s_sprite_canvas != NULL) {
        unsigned i;
        uint8_t *pixels;

        lv_canvas_set_buffer(s_sprite_canvas, s_sprite_buffer, BADGE_SPRITE_CANVAS_W,
                             BADGE_SPRITE_CANVAS_H, LV_COLOR_FORMAT_I4);
        lv_obj_set_pos(s_sprite_canvas, (UI_W - BADGE_SPRITE_CANVAS_W) / 2, 92);
        for (i = 0; i < 16U; ++i) {
            lv_canvas_set_palette(s_sprite_canvas, (uint8_t)i,
                                  lv_color_to_32(lv_color_hex(s_sprite_palette[i]), LV_OPA_COVER));
        }
        pixels = s_sprite_buffer + SPRITE_PALETTE_BYTES;
        badge_surface_init(&s_sprite_surface, pixels, BADGE_SPRITE_CANVAS_W,
                           BADGE_SPRITE_CANVAS_H);
        s_sprite_surface_ready = true;
    }

    card = add_box(page, UI_MARGIN, 196, UI_CONTENT_W, 76, COL_CARD, 10, COL_LINE, 1);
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

    (void)add_label(page, UI_MARGIN, 46, UI_CONTENT_W, "SESSIONS", &lv_font_montserrat_20, COL_TEXT,
                    LV_TEXT_ALIGN_LEFT);
    s_sessions_summary = add_label(page, UI_MARGIN, 73, UI_CONTENT_W, "", &lv_font_montserrat_14,
                                   COL_DIM, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < (int)BADGE_SESSION_MAX; ++i) {
        lv_obj_t *card = add_box(page, UI_MARGIN, 96 + i * 58, UI_CONTENT_W, 52, COL_CARD, 10,
                                 COL_LINE, 1);
        s_session_cards[i] = card;
        if (card != NULL) {
            s_session_titles[i] = add_label(card, 10, 8, 188, "", &lv_font_montserrat_14, COL_TEXT,
                                            LV_TEXT_ALIGN_LEFT);
            s_session_subs[i] = add_label(card, 10, 28, 188, "", &lv_font_montserrat_14, COL_DIM,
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

    (void)add_label(page, UI_MARGIN, 46, UI_CONTENT_W, "ALERTS", &lv_font_montserrat_20, COL_TEXT,
                    LV_TEXT_ALIGN_LEFT);
    s_alerts_summary = add_label(page, UI_MARGIN, 73, UI_CONTENT_W, "", &lv_font_montserrat_14,
                                 COL_DIM, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < (int)BADGE_PROMPT_MAX; ++i) {
        lv_obj_t *card = add_box(page, UI_MARGIN, 96 + i * 62, UI_CONTENT_W, 56, COL_CARD, 10,
                                 COL_LINE, 1);
        s_alert_cards[i] = card;
        if (card != NULL) {
            s_alert_kinds[i] = add_label(card, 10, 5, 188, "", &lv_font_montserrat_14, COL_YELLOW,
                                         LV_TEXT_ALIGN_LEFT);
            s_alert_titles[i] = add_label(card, 10, 21, 188, "", &lv_font_montserrat_14, COL_TEXT,
                                          LV_TEXT_ALIGN_LEFT);
            s_alert_subs[i] = add_label(card, 10, 38, 188, "", &lv_font_montserrat_14, COL_DIM,
                                        LV_TEXT_ALIGN_LEFT);
        }
    }
    s_alerts_empty = add_label(page, UI_MARGIN, 150, UI_CONTENT_W, "No pending requests",
                               &lv_font_montserrat_14, COL_DIM, LV_TEXT_ALIGN_CENTER);
}

static void build_link_page(void)
{
    static const char *const keys[9] = {
        "HOST", "VERSION", "LINK", "WIFI", "DEVICE", "BATTERY", "SCREENS", "REFRESH",
        "SCREEN OFF",
    };
    lv_obj_t *page = s_pages[BADGE_SCREEN_LINK];
    int i;

    (void)add_label(page, UI_MARGIN, 46, UI_CONTENT_W, "LINK & INFO", &lv_font_montserrat_20,
                    COL_TEXT, LV_TEXT_ALIGN_LEFT);
    for (i = 0; i < 9; ++i) {
        (void)add_label(page, UI_MARGIN, 84 + i * 21, 96, keys[i], &lv_font_montserrat_14,
                        COL_DIM, LV_TEXT_ALIGN_LEFT);
        s_link_values[i] = add_label(page, 114, 84 + i * 21, 110, "--", &lv_font_montserrat_14,
                                     COL_TEXT, LV_TEXT_ALIGN_LEFT);
    }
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

    for (i = 0; i < UI_PAGE_COUNT_BADGE; ++i) {
        s_pages[i] = add_box(s_screen, 0, 0, UI_W, UI_H, COL_BG, 0, COL_BG, 0);
        if (s_pages[i] == NULL) {
            lv_obj_delete(s_screen);
            s_screen = NULL;
            return false;
        }
        lv_obj_set_style_bg_opa(s_pages[i], LV_OPA_TRANSP, 0);
        lv_obj_add_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
    }

    build_header();
    build_footer();

    build_profile_page();
    build_companion_page();
    build_sessions_page();
    build_alerts_page();
    build_link_page();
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
    uint32_t dot = header_dot_color(view);
    char clock_text[24];

    set_bg(s_link_dot, dot);
    if (view->clock_valid) {
        badge_format_clock(view->clock_local_epoch, clock_text, sizeof(clock_text));
        set_text(s_header_clock, clock_text);
        set_color(s_header_clock, COL_TEXT);
    } else {
        set_text(s_header_clock, "--/-- --:--");
        set_color(s_header_clock, COL_DIM);
    }

    if (s_batt_root != NULL) {
        if (!view->battery_available) {
            lv_obj_add_flag(s_batt_root, LV_OBJ_FLAG_HIDDEN);
        } else {
            char text[8];
            uint32_t color = view->battery_bucket == BADGE_BATTERY_LOW
                                 ? COL_RED
                                 : (view->battery_bucket == BADGE_BATTERY_WARN ? COL_YELLOW : COL_GREEN);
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
        lv_obj_set_height(s_profile_name, use_small_name_font ? UI_LINE_H_14 : UI_LINE_H_20);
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
    set_text(s_link_values[6], "UP / DOWN");
    set_text(s_link_values[7], "OK click");
    set_text(s_link_values[8], "OK long press");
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

void badge_ui_refresh(const badge_view_t *view, uint32_t frame)
{
    int i;

    if (s_screen == NULL || view == NULL) {
        return;
    }

    for (i = 0; i < UI_PAGE_COUNT_BADGE; ++i) {
        if (i == (int)view->screen && view->screen != BADGE_SCREEN_ALBUM) {
            lv_obj_remove_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (s_dots[i] != NULL) {
            set_bg(s_dots[i], i == (int)view->screen ? COL_ACCENT : COL_LINE);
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

    if (s_footer_hint != NULL) {
        if (view->refresh_active) {
            set_text(s_footer_hint, "REFRESH REQUESTED");
            set_color(s_footer_hint, COL_ACCENT);
        } else {
            set_text(s_footer_hint, "OK: REFRESH");
            set_color(s_footer_hint, COL_DIM);
        }
    }

    refresh_header(view);
    refresh_profile(view);
    refresh_companion(view, frame);
    refresh_sessions(view);
    refresh_alerts(view);
    refresh_link(view);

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
