#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A compiled scene pack: background layers. See docs/pack-format.md, "Scene pack". */

typedef struct scene scene_t;
typedef struct scene_view scene_view_t;

/** Loads the scene in `dir`. Its images always stay decoded. NULL on any error, which is logged. */
scene_t *scene_load(const char *dir);
void scene_free(scene_t *scene);

const char *scene_id(const scene_t *scene);
/** Where a character's feet go, in screen pixels from the top, or -1 if the scene does not say. */
int32_t scene_ground_y(const scene_t *scene);
size_t scene_ram_bytes(const scene_t *scene);

/** Draws the scene into `parent`'s area at scroll position 0. The scene must outlive the view. */
scene_view_t *scene_view_create(lv_obj_t *parent, const scene_t *scene);
void scene_view_delete(scene_view_t *view);
void scene_view_set_night(scene_view_t *view, bool night);

/** Stops drifting and animated layers, or lets them go on. */
void scene_view_set_paused(scene_view_t *view, bool paused);

/**
 * Looks at world point (cam_x, cam_y) `zoom` times larger. The world is the view at zoom 1, so
 * the middle of the view with zoom 1 is the home view. Layers move with their scroll factor.
 */
void scene_view_set_camera(scene_view_t *view, float cam_x, float cam_y, int32_t zoom);

/** Moves the layers left by `distance` times their scroll factor, as the runner advances. */
void scene_view_set_scroll(scene_view_t *view, float distance);

#ifdef __cplusplus
}
#endif
