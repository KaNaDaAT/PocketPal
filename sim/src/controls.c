#include "controls.h"

#include <SDL2/SDL.h>
#include <stdint.h>

#include "pocketpal/app.h"

#define WIDTH 230
#define HEIGHT 560
#define GAP 12
#define ROW_H 36
#define HOUR 3600

typedef enum {
    ACT_POWER,
    ACT_SHAKE,
    ACT_LOUD,
    ACT_HOUR,
    ACT_STATE_PREV,
    ACT_STATE_NEXT,
    ACT_LOGIC,
    ACT_PACK_PREV,
    ACT_PACK_NEXT,
    ACT_SCENE,
    ACT_ZOOM_1,
    ACT_ZOOM_2,
    ACT_PLAY,
    ACT_HOP,
} action_t;

static void action_cb(lv_event_t *e)
{
    switch ((action_t)(uintptr_t)lv_event_get_user_data(e)) {
    case ACT_POWER: app_input(APP_INPUT_POWER); break;
    case ACT_SHAKE: app_input(APP_INPUT_SHAKE); break;
    case ACT_LOUD: app_input(APP_INPUT_LOUD_SOUND); break;
    case ACT_HOUR: app_debug_advance(HOUR); break;
    case ACT_STATE_PREV: app_debug_step_state(-1); break;
    case ACT_STATE_NEXT: app_debug_step_state(1); break;
    case ACT_LOGIC: app_debug_set_state(NULL); break;
    case ACT_PACK_PREV: app_debug_step_pack(-1); break;
    case ACT_PACK_NEXT: app_debug_step_pack(1); break;
    case ACT_SCENE: app_next_scene(); break;
    case ACT_ZOOM_1: app_set_zoom(1); break;
    case ACT_ZOOM_2: app_set_zoom(2); break;
    case ACT_PLAY: app_play(APP_GAME_RUNNER); break;
    case ACT_HOP: app_play(APP_GAME_HOP); break;
    }
}

/** BOOT tells a short press (the menu) from a hold, like the firmware will. */
static void boot_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) {
        app_input(APP_INPUT_BUTTON);
    } else if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        app_input(APP_INPUT_BUTTON_HOLD);
    }
}

static void heading(lv_obj_t *parent, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(0x8A8A8A), 0);
    lv_obj_set_style_pad_top(label, GAP / 2, 0);
}

static lv_obj_t *row(lv_obj_t *parent)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), ROW_H);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, GAP / 2, 0);
    return r;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, lv_event_code_t code, void *user)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_flex_grow(btn, 1);
    lv_obj_set_height(btn, ROW_H);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x4A4A4A), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_add_event_cb(btn, cb, code, user);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(0xEEEEEE), 0);
    lv_obj_center(label);
    return btn;
}

static void action(lv_obj_t *parent, const char *text, action_t act)
{
    button(parent, text, action_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)act);
}

static void build(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x161616), 0);
    lv_obj_set_style_pad_all(scr, GAP, 0);
    lv_obj_set_style_pad_row(scr, GAP / 2, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);

    heading(scr, "Buttons");
    lv_obj_t *r = row(scr);
    button(r, "BOOT (menu)", boot_cb, LV_EVENT_ALL, NULL);
    action(r, "PWR", ACT_POWER);
    lv_obj_t *hint = lv_label_create(scr);
    lv_label_set_text(hint, "Hold BOOT for a long press");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x5A5A5A), 0);

    heading(scr, "Sensors");
    r = row(scr);
    action(r, "Shake", ACT_SHAKE);
    action(r, "Loud", ACT_LOUD);

    heading(scr, "Debug");
    action(row(scr), "1 hour later", ACT_HOUR);
    r = row(scr);
    action(r, LV_SYMBOL_LEFT " State", ACT_STATE_PREV);
    action(r, "State " LV_SYMBOL_RIGHT, ACT_STATE_NEXT);
    action(row(scr), "Back to pet logic", ACT_LOGIC);
    r = row(scr);
    action(r, LV_SYMBOL_LEFT " Pet", ACT_PACK_PREV);
    action(r, "Pet " LV_SYMBOL_RIGHT, ACT_PACK_NEXT);
    action(row(scr), "Next scene", ACT_SCENE);
    r = row(scr);
    action(r, "Jump & Run", ACT_PLAY);
    action(r, "Sky Hop", ACT_HOP);
    r = row(scr);
    action(r, "Zoom 1x", ACT_ZOOM_1);
    action(r, "Zoom 2x", ACT_ZOOM_2);
}

lv_display_t *controls_create(lv_display_t *panel)
{
    lv_display_t *disp = lv_sdl_window_create(WIDTH, HEIGHT);
    lv_sdl_window_set_title(disp, "Board");
    lv_display_set_default(disp);
    lv_sdl_mouse_create();
    build(lv_display_get_screen_active(disp));
    lv_display_set_default(panel);

    int x, y, w, h;
    SDL_Window *main_win = lv_sdl_window_get_window(panel);
    SDL_GetWindowPosition(main_win, &x, &y);
    SDL_GetWindowSize(main_win, &w, &h);
    SDL_SetWindowPosition(lv_sdl_window_get_window(disp), x + w + GAP, y);
    return disp;
}
