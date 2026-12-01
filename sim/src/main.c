/* PocketPal simulator: runs core/ in a 466x466 SDL window. */
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "controls.h"
#include "hal_sim.h"
#include "lvgl.h"
#include "png_write.h"
#include "pocketpal/app.h"
#include "script.h"

#define PANEL_RES 466
#define MASK_RING 100
#define KEY_QUEUE 16
#define HOUR 3600

static const char USAGE[] =
    "usage: pocketpal_sim [--storage DIR] [--pack ID] [--scene ID] [--state NAME] [--advance HOURS]\n"
    "                     [--keep auto|all|on_demand] [--form auto|decoded|compressed] [--budget KB]\n"
    "                     [--do MS:ACTION[:ARGS][@board]]... [--snapshot OUT.png [--after MS] [--board]] [--mute] [--clean]\n"
    "actions: tap/double/long/stroke[:X,Y], swipe:up|down|left|right, key:C, tilt:G\n"
    "keys: left/right state, i back to the pet logic, up/down pack, c next scene, f one hour later,\n"
    "      b BOOT (menu), h BOOT held, s shake, n loud sound, p power button, 1 and 2 or the wheel zoom,\n"
    "      j jump and run, k sky hop (a, d or the arrows tilt)\n"
    "The Board window has the same buttons. It stays closed with --snapshot unless --board is given,\n"
    "which also saves it as OUT_board.png.\n";

static struct {
    SDL_Keycode keys[KEY_QUEUE];
    int count;
    uint32_t panel_window;
} key_queue;

/** The panel is round, so hide the corners the way the hardware does. */
static void round_mask_create(void)
{
    lv_obj_t *layer = lv_layer_sys();
    lv_obj_set_scrollable(layer, false);

    lv_obj_t *mask = lv_obj_create(layer);
    lv_obj_remove_style_all(mask);
    lv_obj_set_size(mask, PANEL_RES + 2 * MASK_RING, PANEL_RES + 2 * MASK_RING);
    lv_obj_center(mask);
    lv_obj_set_style_radius(mask, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(mask, MASK_RING, 0);
    lv_obj_set_style_border_color(mask, lv_color_black(), 0);
    lv_obj_set_style_border_opa(mask, LV_OPA_COVER, 0);
    lv_obj_set_clickable(mask, false);
}

/** Blends the top layer (menus, overlays) over the screen, as the display shows them. */
static void blend_top(lv_draw_buf_t *screen, const lv_draw_buf_t *top)
{
    for (uint32_t y = 0; y < screen->header.h && y < top->header.h; y++) {
        uint8_t *dst = screen->data + y * screen->header.stride;
        const uint8_t *src = top->data + y * top->header.stride;
        for (uint32_t x = 0; x < screen->header.w && x < top->header.w; x++, dst += 3, src += 4) {
            const uint32_t a = src[3];
            for (int c = 0; c < 3; c++) {
                dst[c] = (uint8_t)((src[c] * a + dst[c] * (255 - a)) / 255);
            }
        }
    }
}

/** Saves the round panel, and the Board window next to it as <path>_board.png if it is open. */
static int snapshot_save(const char *path, lv_display_t *board)
{
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    lv_draw_buf_t *top = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);
    if (!buf || !top) {
        fprintf(stderr, "snapshot failed\n");
        return 1;
    }
    blend_top(buf, top);
    lv_draw_buf_destroy(top);
    bool ok = png_write(path, buf->data, buf->header.w, buf->header.h, buf->header.stride, true);
    lv_draw_buf_destroy(buf);

    if (ok && board) {
        char board_path[512];
        const size_t len = strlen(path);
        const int stem = len > 4 && !strcmp(path + len - 4, ".png") ? (int)len - 4 : (int)len;
        snprintf(board_path, sizeof board_path, "%.*s_board.png", stem, path);
        buf = lv_snapshot_take(lv_display_get_screen_active(board), LV_COLOR_FORMAT_RGB888);
        ok = buf && png_write(board_path, buf->data, buf->header.w, buf->header.h, buf->header.stride, false);
        lv_draw_buf_destroy(buf);
    }
    if (!ok) {
        fprintf(stderr, "cannot write %s\n", path);
    }
    return ok ? 0 : 1;
}

/** Queues key presses. They run after lv_timer_handler, not inside the SDL pump LVGL drives. */
static int key_watch(void *user, SDL_Event *e)
{
    (void)user;
    if (key_queue.count == KEY_QUEUE) {
        return 0;
    }
    if (e->type == SDL_KEYDOWN && !e->key.repeat) {
        key_queue.keys[key_queue.count++] = e->key.keysym.sym;
    } else if (e->type == SDL_MOUSEWHEEL && e->wheel.windowID == key_queue.panel_window && e->wheel.y) {
        key_queue.keys[key_queue.count++] = e->wheel.y > 0 ? SDLK_2 : SDLK_1;
    }
    return 0;
}

static void keys_handle(void)
{
    for (int i = 0; i < key_queue.count; i++) {
        switch (key_queue.keys[i]) {
        case SDLK_RIGHT: app_debug_step_state(1); break;
        case SDLK_LEFT: app_debug_step_state(-1); break;
        case SDLK_DOWN: app_debug_step_pack(1); break;
        case SDLK_UP: app_debug_step_pack(-1); break;
        case SDLK_i: app_debug_set_state(NULL); break;
        case SDLK_f: app_debug_advance(HOUR); break;
        case SDLK_c: app_next_scene(); break;
        case SDLK_b: app_input(APP_INPUT_BUTTON); break;
        case SDLK_h: app_input(APP_INPUT_BUTTON_HOLD); break;
        case SDLK_s: app_input(APP_INPUT_SHAKE); break;
        case SDLK_n: app_input(APP_INPUT_LOUD_SOUND); break;
        case SDLK_p: app_input(APP_INPUT_POWER); break;
        case SDLK_1: app_set_zoom(1); break;
        case SDLK_2: app_set_zoom(2); break;
        case SDLK_j: app_play(APP_GAME_RUNNER); break;
        case SDLK_k: app_play(APP_GAME_HOP); break;
        default: break;
        }
    }
    key_queue.count = 0;
}

/** Finds `value` in `names` and stores its index. */
static bool pick(const char *value, const char *const *names, int count, int *out)
{
    for (int i = 0; i < count; i++) {
        if (!strcmp(value, names[i])) {
            *out = i;
            return true;
        }
    }
    return false;
}

int main(int argc, char **argv)
{
    static char storage[512];
    const char *storage_arg = NULL;
    const char *pack = NULL;
    const char *scene = NULL;
    const char *state = NULL;
    const char *snapshot_path = NULL;
    uint32_t snapshot_ms = 1000;
    long advance_hours = 0;
    bool show_board = false;
    bool clean = false; /* no debug text, for screenshots */
    pack_options_t options = {PACK_KEEP_AUTO, PACK_FORM_AUTO, 0};
    static const char *const KEEP[] = {"auto", "all", "on_demand"};
    static const char *const FORM[] = {"auto", "decoded", "compressed"};
    for (int i = 1; i < argc; i++) {
        const bool has_value = i + 1 < argc;
        if (!strcmp(argv[i], "--keep") && has_value && pick(argv[i + 1], KEEP, 3, (int *)&options.keep)) {
            i++;
        } else if (!strcmp(argv[i], "--form") && has_value && pick(argv[i + 1], FORM, 3, (int *)&options.form)) {
            i++;
        } else if (!strcmp(argv[i], "--budget") && has_value) {
            options.budget = strtoul(argv[++i], NULL, 10) * 1024;
        } else if (!strcmp(argv[i], "--storage") && has_value) {
            storage_arg = argv[++i];
        } else if (!strcmp(argv[i], "--pack") && has_value) {
            pack = argv[++i];
        } else if (!strcmp(argv[i], "--scene") && has_value) {
            scene = argv[++i];
        } else if (!strcmp(argv[i], "--state") && has_value) {
            state = argv[++i];
        } else if (!strcmp(argv[i], "--advance") && has_value) {
            advance_hours = strtol(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--do") && has_value && script_add(argv[i + 1])) {
            i++;
        } else if (!strcmp(argv[i], "--snapshot") && has_value) {
            snapshot_path = argv[++i];
        } else if (!strcmp(argv[i], "--after") && has_value) {
            snapshot_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--board")) {
            show_board = true;
        } else if (!strcmp(argv[i], "--mute")) {
            hal_sim_mute();
        } else if (!strcmp(argv[i], "--clean")) {
            clean = true;
        } else {
            fputs(USAGE, stderr);
            return 2;
        }
    }

    SDL_SetMainReady();
    lv_init();
    lv_display_t *disp = lv_sdl_window_create(PANEL_RES, PANEL_RES);
    lv_sdl_window_set_title(disp, "PocketPal");
    lv_sdl_mouse_create();
    SDL_AddEventWatch(key_watch, NULL);

    if (storage_arg) {
        snprintf(storage, sizeof storage, "%s", storage_arg);
    } else {
        char *base = SDL_GetBasePath();
        snprintf(storage, sizeof storage, "%s../storage", base ? base : "");
        SDL_free(base);
    }

    hal_sim_init(storage);
    app_create(&(app_config_t){
        .storage_dir = storage, .pack_id = pack, .scene_id = scene, .pack_options = options, .debug = !clean, .version = "simulator"});
    if (advance_hours) {
        app_debug_advance((int64_t)advance_hours * HOUR);
    }
    if (state) {
        app_debug_set_state(state);
    }
    round_mask_create();
    lv_display_t *board = !snapshot_path || show_board ? controls_create(disp) : NULL;

    const uint32_t panel_id = SDL_GetWindowID(lv_sdl_window_get_window(disp));
    key_queue.panel_window = panel_id;
    const uint32_t board_id = board ? SDL_GetWindowID(lv_sdl_window_get_window(board)) : 0;
    const uint32_t start = lv_tick_get();
    for (;;) {
        script_run(lv_tick_elaps(start), panel_id, board_id);
        const uint32_t idle_ms = lv_timer_handler();
        keys_handle();
        if (snapshot_path && lv_tick_elaps(start) >= snapshot_ms) {
            return snapshot_save(snapshot_path, board);
        }
        SDL_Delay(idle_ms < 5 ? idle_ms : 5);
    }
}
