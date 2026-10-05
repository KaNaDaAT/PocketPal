/* PocketPal simulator: runs core/ in a 466x466 SDL window. */
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "png_write.h"
#include "pocketpal/app.h"

#define PANEL_RES 466
#define MASK_RING 100
#define KEY_QUEUE 16

static const char USAGE[] =
    "usage: pocketpal_sim [--storage DIR] [--pack ID] [--state NAME] [--snapshot OUT.png [--after MS]]\n"
    "keys: left/right state, up/down pack, space poke, i idle\n";

static struct {
    SDL_Keycode keys[KEY_QUEUE];
    int count;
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

static int snapshot_save(const char *path)
{
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!buf) {
        fprintf(stderr, "snapshot failed\n");
        return 1;
    }
    const bool ok = png_write_round(path, buf->data, buf->header.w, buf->header.h, buf->header.stride);
    lv_draw_buf_destroy(buf);
    if (!ok) {
        fprintf(stderr, "cannot write %s\n", path);
    }
    return ok ? 0 : 1;
}

/** Queues key presses. They run after lv_timer_handler, not inside the SDL pump LVGL drives. */
static int key_watch(void *user, SDL_Event *e)
{
    (void)user;
    if (e->type == SDL_KEYDOWN && !e->key.repeat && key_queue.count < KEY_QUEUE) {
        key_queue.keys[key_queue.count++] = e->key.keysym.sym;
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
        case SDLK_SPACE: app_debug_set_state("poked"); break;
        case SDLK_i: app_debug_set_state("idle"); break;
        default: break;
        }
    }
    key_queue.count = 0;
}

int main(int argc, char **argv)
{
    static char storage[512];
    const char *storage_arg = NULL;
    const char *pack = NULL;
    const char *state = NULL;
    const char *snapshot_path = NULL;
    uint32_t snapshot_ms = 1000;
    for (int i = 1; i < argc; i++) {
        const bool has_value = i + 1 < argc;
        if (!strcmp(argv[i], "--storage") && has_value) {
            storage_arg = argv[++i];
        } else if (!strcmp(argv[i], "--pack") && has_value) {
            pack = argv[++i];
        } else if (!strcmp(argv[i], "--state") && has_value) {
            state = argv[++i];
        } else if (!strcmp(argv[i], "--snapshot") && has_value) {
            snapshot_path = argv[++i];
        } else if (!strcmp(argv[i], "--after") && has_value) {
            snapshot_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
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

    app_create(&(app_config_t){.storage_dir = storage, .pack_id = pack, .debug = true});
    if (state) {
        app_debug_set_state(state);
    }
    round_mask_create();

    const uint32_t start = lv_tick_get();
    for (;;) {
        const uint32_t idle_ms = lv_timer_handler();
        keys_handle();
        if (snapshot_path && lv_tick_elaps(start) >= snapshot_ms) {
            return snapshot_save(snapshot_path);
        }
        SDL_Delay(idle_ms < 5 ? idle_ms : 5);
    }
}
