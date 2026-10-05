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

int main(int argc, char **argv)
{
    const char *snapshot_path = NULL;
    uint32_t snapshot_ms = 1000;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) {
            snapshot_path = argv[++i];
        } else if (!strcmp(argv[i], "--after") && i + 1 < argc) {
            snapshot_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else {
            fprintf(stderr, "usage: %s [--snapshot out.png [--after ms]]\n", argv[0]);
            return 2;
        }
    }

    SDL_SetMainReady();
    lv_init();
    lv_display_t *disp = lv_sdl_window_create(PANEL_RES, PANEL_RES);
    lv_sdl_window_set_title(disp, "PocketPal");
    lv_sdl_mouse_create();

    app_create();
    round_mask_create();

    const uint32_t start = lv_tick_get();
    for (;;) {
        const uint32_t idle_ms = lv_timer_handler();
        if (snapshot_path && lv_tick_elaps(start) >= snapshot_ms) {
            return snapshot_save(snapshot_path);
        }
        SDL_Delay(idle_ms < 5 ? idle_ms : 5);
    }
}
