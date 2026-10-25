#include "pocketpal/scene.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frames.h"
#include "manifest.h"
#include "pocketpal/hal.h"
#include "pocketpal/pack.h"

#define FORMAT 1
#define IMAGES_MAX 64
#define LAYERS_MAX 16
#define FRAMES_MAX 1024
#define SIZE_MAX_PX 4096
#define TILES_MAX 8
#define ANIM_MS 33

typedef struct {
    char name[PACK_NAME_MAX];
    uint16_t count;
    uint16_t w;
    uint16_t h;
    pack_frame_t *frames;
    frames_data_t data;
} scene_image_t;

typedef struct {
    const scene_image_t *day;
    const scene_image_t *night;
    float scroll;
    float drift;
    bool repeat;
    bool loop;
    int32_t y;
    uint16_t *durations;
    uint32_t cycle_ms;
} scene_layer_t;

struct scene {
    char id[PACK_NAME_MAX];
    uint8_t scale;
    bool nearest;
    bool upscaled; /**< pixel art images were scaled up at load, so they draw at 1x */
    int32_t ground_y;
    uint16_t image_count;
    scene_image_t *images;
    uint16_t layer_count;
    scene_layer_t *layers;
    size_t ram;
};

typedef struct {
    const scene_layer_t *layer;
    lv_obj_t *tiles[TILES_MAX];
    int tile_count;
    const lv_image_dsc_t *shown;
} view_layer_t;

struct scene_view {
    const scene_t *scene;
    lv_obj_t *root;
    view_layer_t *layers;
    lv_timer_t *timer;
    uint32_t start;
    int32_t screen_w;
    int32_t screen_h;
    bool night;
    float cam_x; /**< world point in the middle of the view. At zoom 1 the world is the view */
    float cam_y;
    int32_t zoom;
    float scroll; /**< how far the runner moved, in world pixels */
    lv_obj_t *still; /**< while zoomed in: the whole scene as one picture, see still_build */
    lv_image_dsc_t still_dsc;
    float still_cam_y;
    bool still_night;
};

static scene_image_t *image_find(const scene_t *scene, const cJSON *item)
{
    for (uint16_t i = 0; cJSON_IsString(item) && i < scene->image_count; i++) {
        if (strcmp(scene->images[i].name, item->valuestring) == 0) {
            return &scene->images[i];
        }
    }
    return NULL;
}

/** Replaces the frames of a pixel art image with copies scaled up by `s`. */
static bool image_upscale(scene_image_t *img, int32_t s)
{
    size_t total = 0;
    for (uint16_t i = 0; i < img->count; i++) {
        total += FRAMES_ALIGN((size_t)img->frames[i].img.data_size * s * s);
    }
    uint8_t *block = total ? hal_bulk_alloc(total) : NULL;
    if (total && !block) {
        return false;
    }
    uint8_t *dst = block;
    for (uint16_t i = 0; i < img->count; i++) {
        pack_frame_t *f = &img->frames[i];
        if (f->img.header.w) {
            lv_image_dsc_t scaled;
            frames_upscale(&f->img, s, false, dst, &scaled);
            f->img = scaled;
            dst += FRAMES_ALIGN(scaled.data_size);
        }
    }
    hal_bulk_free(img->data.block);
    img->data.block = block;
    img->data.bytes = total;
    return true;
}

static bool images_parse(scene_t *scene, const cJSON *images, const char *dir)
{
    const int count = cJSON_GetArraySize(images);
    if (!cJSON_IsObject(images) || count < 1 || count > IMAGES_MAX ||
        !(scene->images = calloc(count, sizeof *scene->images))) {
        return false;
    }
    scene->image_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, images) {
        scene_image_t *img = &scene->images[i++];
        int32_t frames, size[2];
        if (!manifest_name_copy(img->name, sizeof img->name, item->string) ||
            !manifest_int(manifest_field(item, "frames"), 1, FRAMES_MAX, &frames) ||
            !manifest_ints(manifest_field(item, "size"), 2, 1, SIZE_MAX_PX, size) ||
            !(img->frames = calloc(frames, sizeof *img->frames))) {
            return false;
        }
        img->count = (uint16_t)frames;
        img->w = (uint16_t)size[0];
        img->h = (uint16_t)size[1];
        char path[PACK_PATH_MAX + PACK_NAME_MAX + 16];
        snprintf(path, sizeof path, "%s/img/%s.bin", dir, img->name);
        if (!frames_load(path, img->count, img->w, img->h, false, img->frames, &img->data) ||
            (scene->upscaled && !image_upscale(img, scene->scale))) {
            return false;
        }
        scene->ram += img->data.bytes;
    }
    return true;
}

static bool layers_parse(scene_t *scene, const cJSON *layers)
{
    const int count = cJSON_GetArraySize(layers);
    if (!cJSON_IsArray(layers) || count < 1 || count > LAYERS_MAX ||
        !(scene->layers = calloc(count, sizeof *scene->layers))) {
        return false;
    }
    scene->layer_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, layers) {
        scene_layer_t *l = &scene->layers[i++];
        const cJSON *night = manifest_field(item, "night");
        const cJSON *durations = manifest_field(item, "durations_ms");
        if (!(l->day = image_find(scene, manifest_field(item, "image"))) ||
            (night && !(l->night = image_find(scene, night))) ||
            !manifest_number(manifest_field(item, "scroll"), 0, 4, &l->scroll) ||
            !manifest_number(manifest_field(item, "drift"), -1000, 1000, &l->drift) ||
            !manifest_int(manifest_field(item, "y"), -SIZE_MAX_PX, SIZE_MAX_PX, &l->y) ||
            !cJSON_IsArray(durations) || cJSON_GetArraySize(durations) != l->day->count ||
            (l->night && (l->night->count != l->day->count || l->night->w != l->day->w || l->night->h != l->day->h)) ||
            !(l->durations = calloc(l->day->count, sizeof *l->durations))) {
            return false;
        }
        l->repeat = cJSON_IsTrue(manifest_field(item, "repeat"));
        l->loop = !cJSON_IsFalse(manifest_field(item, "loop"));
        int f = 0;
        const cJSON *d;
        cJSON_ArrayForEach(d, durations) {
            int32_t ms;
            if (!manifest_int(d, 1, 60000, &ms)) {
                return false;
            }
            l->durations[f++] = (uint16_t)ms;
            l->cycle_ms += (uint32_t)ms;
        }
    }
    return true;
}

static bool scene_parse(scene_t *scene, const cJSON *root, const char *dir)
{
    int32_t format, scale;
    const cJSON *type = manifest_field(root, "type");
    const cJSON *filter = manifest_field(root, "filter");
    const cJSON *ground = manifest_field(root, "ground_y");
    if (!manifest_int(manifest_field(root, "format"), FORMAT, FORMAT, &format) || !cJSON_IsString(type) ||
        strcmp(type->valuestring, "scene") != 0 || !manifest_name(scene->id, sizeof scene->id, manifest_field(root, "id")) ||
        !manifest_int(manifest_field(root, "scale"), 1, 8, &scale) || !cJSON_IsString(filter)) {
        return false;
    }
    scene->scale = (uint8_t)scale;
    scene->nearest = strcmp(filter->valuestring, "nearest") == 0;
    scene->upscaled = scale > 1 && scene->nearest;
    scene->ground_y = -1;
    if (ground && !manifest_int(ground, 0, SIZE_MAX_PX, &scene->ground_y)) {
        return false;
    }
    return images_parse(scene, manifest_field(root, "images"), dir) && layers_parse(scene, manifest_field(root, "layers"));
}

scene_t *scene_load(const char *dir)
{
    cJSON *root = manifest_read(dir);
    scene_t *scene = calloc(1, sizeof *scene);
    const bool ok = root && scene && scene_parse(scene, root, dir);
    cJSON_Delete(root);
    if (!ok) {
        LV_LOG_WARN("scene: %s is damaged or from a newer tool", dir);
        scene_free(scene);
        return NULL;
    }
    return scene;
}

void scene_free(scene_t *scene)
{
    if (!scene) {
        return;
    }
    for (uint16_t i = 0; i < scene->image_count; i++) {
        frames_free(&scene->images[i].data, NULL, 0);
        free(scene->images[i].frames);
    }
    for (uint16_t i = 0; i < scene->layer_count; i++) {
        free(scene->layers[i].durations);
    }
    free(scene->images);
    free(scene->layers);
    free(scene);
}

const char *scene_id(const scene_t *scene)
{
    return scene->id;
}

int32_t scene_ground_y(const scene_t *scene)
{
    return scene->ground_y < 0 ? -1 : scene->ground_y * scene->scale;
}

size_t scene_ram_bytes(const scene_t *scene)
{
    return scene->ram;
}

static uint16_t frame_at(const scene_layer_t *l, uint32_t elapsed)
{
    if (l->day->count < 2) {
        return 0;
    }
    uint32_t t = l->loop ? elapsed % l->cycle_ms : LV_MIN(elapsed, l->cycle_ms - 1);
    uint16_t frame = 0;
    while (frame + 1 < l->day->count && t >= l->durations[frame]) {
        t -= l->durations[frame++];
    }
    return frame;
}

/** Horizontal position of a layer's left edge. Drift and runner scroll move it left, and it wraps around. */
static int32_t layer_x(const scene_view_t *v, const scene_layer_t *l, int32_t w, uint32_t elapsed)
{
    const float offset = l->drift * v->scene->scale * (float)elapsed / 1000.0f + v->scroll * l->scroll;
    if (l->repeat) {
        int32_t x = -(int32_t)fmodf(offset, (float)w);
        return x > 0 ? x - w : x;
    }
    const int32_t x0 = (v->screen_w - w) / 2;
    if (offset == 0.0f) {
        return x0;
    }
    const float period = (float)(v->screen_w + w);
    float pos = fmodf((float)(x0 + w) - offset, period);
    if (pos < 0) {
        pos += period;
    }
    return (int32_t)pos - w;
}

/** The factor LVGL scales tiles by, after pixel art was scaled up at load. */
static int32_t lvgl_scale(const scene_view_t *v)
{
    return (v->scene->upscaled ? 1 : v->scene->scale) * v->zoom;
}

static void layer_place(scene_view_t *v, view_layer_t *vl, uint32_t elapsed)
{
    const scene_layer_t *l = vl->layer;
    const scene_image_t *img = v->night && l->night ? l->night : l->day;
    const int32_t s = v->scene->scale;
    const int32_t z = v->zoom;
    const int32_t w = img->w * s;
    const pack_frame_t *f = &img->frames[frame_at(l, elapsed)];

    /* World x of the layer, with parallax: a layer with scroll 0 follows the camera. */
    float x = (float)layer_x(v, l, w, elapsed) + (v->cam_x - v->screen_w / 2.0f) * (1.0f - l->scroll);
    if (l->repeat) {
        const float world_left = v->cam_x - v->screen_w / (2.0f * z);
        while (x > world_left) {
            x -= w;
        }
        while (x + w <= world_left) {
            x += w;
        }
    }
    const int32_t sx = (int32_t)lroundf((x + f->x * s - v->cam_x) * z) + v->screen_w / 2;
    const int32_t sy = (int32_t)lroundf((float)(l->y * s + f->y * s) - v->cam_y) * z + v->screen_h / 2;
    /* LVGL drops lvgl_scale - 1 columns at the right edge of a scaled image, so tiles overlap by that. */
    const int32_t step = w * z - (lvgl_scale(v) - 1);
    const bool empty = !f->img.header.w;
    for (int i = 0; i < vl->tile_count; i++) {
        lv_obj_t *tile = vl->tiles[i];
        lv_obj_set_hidden(tile, empty);
        if (empty) {
            continue;
        }
        if (vl->shown != &f->img) {
            frames_image_show(tile, &f->img, lvgl_scale(v));
        }
        lv_obj_set_pos(tile, sx + i * step, sy);
    }
    vl->shown = empty ? NULL : &f->img;
}

static uint16_t blend565(uint16_t fg, uint16_t bg, uint32_t a)
{
    const uint32_t ia = 255 - a;
    const uint32_t r = (((fg >> 11) & 31) * a + ((bg >> 11) & 31) * ia) / 255;
    const uint32_t g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * ia) / 255;
    const uint32_t b = ((fg & 31) * a + (bg & 31) * ia) / 255;
    return (uint16_t)(r << 11 | g << 5 | b);
}

/** Blends an RGB565A8 frame into the still picture, k picture pixels per frame pixel, top left at (left, top). */
static void still_blend(scene_view_t *v, const lv_image_dsc_t *img, int32_t k, int32_t left, int32_t top)
{
    const int32_t pw = v->still_dsc.header.w, ph = v->still_dsc.header.h;
    const int32_t w = img->header.w, h = img->header.h;
    const uint16_t *color = (const uint16_t *)img->data;
    const uint8_t *alpha = img->data + (size_t)w * h * 2;
    uint16_t *picture = (uint16_t *)v->still_dsc.data;
    const int32_t x0 = LV_MAX(0, left), x1 = LV_MIN(pw, left + w * k);
    for (int32_t y = LV_MAX(0, top); y < LV_MIN(ph, top + h * k); y++) {
        const int32_t sy = (y - top) / k;
        uint16_t *row = picture + (size_t)y * pw;
        for (int32_t x = x0; x < x1; x++) {
            const int32_t i = sy * w + (x - left) / k;
            const uint8_t a = alpha[i];
            if (a == 255) {
                row[x] = color[i];
            } else if (a) {
                row[x] = blend565(color[i], row[x], a);
            }
        }
    }
}

/**
 * Paints every layer, as it looks right now, into one picture `zoom` times larger that spans the
 * world's width and the screen's height. Zoomed in, LVGL then only slides one plain image instead of
 * scaling every layer on every refresh, which the board cannot do quickly. The price is that layers
 * hold still while zoomed in: no parallax, drift or animation.
 */
static bool still_build(scene_view_t *v)
{
    const int32_t z = v->zoom;
    const int32_t pw = v->screen_w * z, ph = v->screen_h;
    const size_t bytes = (size_t)pw * ph * 2;
    if (!v->still_dsc.data) {
        uint8_t *data = hal_bulk_alloc(bytes);
        if (!data) {
            LV_LOG_WARN("scene: no RAM for the zoomed in picture");
            return false;
        }
        v->still_dsc = (lv_image_dsc_t){.data = data, .data_size = (uint32_t)bytes};
        v->still_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        v->still_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        v->still_dsc.header.w = pw;
        v->still_dsc.header.h = ph;
        v->still_dsc.header.stride = pw * 2;
        v->still = lv_image_create(v->root);
        lv_obj_set_clickable(v->still, false);
    }
    memset((uint8_t *)v->still_dsc.data, 0, bytes);
    const float top = v->cam_y - v->screen_h / (2.0f * z);
    const uint32_t elapsed = lv_tick_elaps(v->start);
    const int32_t s = v->scene->scale;
    const int32_t k = (v->scene->upscaled ? 1 : s) * z;
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        const scene_layer_t *l = &v->scene->layers[i];
        const scene_image_t *img = v->night && l->night ? l->night : l->day;
        const pack_frame_t *f = &img->frames[frame_at(l, elapsed)];
        const int32_t w = img->w * s;
        if (!f->img.header.w) {
            continue;
        }
        float x = (float)layer_x(v, l, w, elapsed);
        while (l->repeat && x > 0) {
            x -= w;
        }
        do {
            still_blend(v, &f->img, k, (int32_t)lroundf((x + f->x * s) * z),
                        (int32_t)lroundf(((float)(l->y * s + f->y * s) - top) * z));
            x += w;
        } while (l->repeat && x < v->screen_w);
    }
    v->still_cam_y = v->cam_y;
    v->still_night = v->night;
    lv_image_set_src(v->still, NULL);
    lv_image_set_src(v->still, &v->still_dsc);
    return true;
}

static void still_free(scene_view_t *v)
{
    if (v->still) {
        lv_obj_delete(v->still);
        v->still = NULL;
    }
    hal_bulk_free((void *)v->still_dsc.data);
    v->still_dsc.data = NULL;
}

/** Shows either the layers (zoom 1) or the still picture (zoomed in). */
static void layers_show(scene_view_t *v, bool show)
{
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        for (int t = 0; t < v->layers[i].tile_count; t++) {
            lv_obj_set_hidden(v->layers[i].tiles[t], !show);
        }
        v->layers[i].shown = NULL;
    }
}

static void view_tick(lv_timer_t *t)
{
    scene_view_t *v = lv_timer_get_user_data(t);
    if (v->still) {
        return;
    }
    const uint32_t elapsed = lv_tick_elaps(v->start);
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        const scene_layer_t *l = v->layers[i].layer;
        if (l->drift != 0.0f || l->day->count > 1) {
            layer_place(v, &v->layers[i], elapsed);
        }
    }
}

scene_view_t *scene_view_create(lv_obj_t *parent, const scene_t *scene)
{
    scene_view_t *v = calloc(1, sizeof *v);
    if (!v || !(v->layers = calloc(scene->layer_count, sizeof *v->layers))) {
        free(v);
        return NULL;
    }
    v->scene = scene;
    lv_obj_update_layout(parent);
    v->screen_w = lv_obj_get_width(parent);
    v->screen_h = lv_obj_get_height(parent);
    v->cam_x = v->screen_w / 2.0f;
    v->cam_y = v->screen_h / 2.0f;
    v->zoom = 1;
    v->start = lv_tick_get();
    v->root = lv_obj_create(parent);
    lv_obj_remove_style_all(v->root);
    lv_obj_set_size(v->root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_clickable(v->root, false);
    lv_obj_set_scrollable(v->root, false);

    bool moves = false;
    for (uint16_t i = 0; i < scene->layer_count; i++) {
        view_layer_t *vl = &v->layers[i];
        vl->layer = &scene->layers[i];
        const int32_t w = vl->layer->day->w * scene->scale;
        vl->tile_count = vl->layer->repeat ? LV_MIN(TILES_MAX, v->screen_w / w + 2) : 1;
        for (int t = 0; t < vl->tile_count; t++) {
            vl->tiles[t] = frames_image_create(v->root, lvgl_scale(v), scene->nearest);
        }
        layer_place(v, vl, 0);
        moves |= vl->layer->drift != 0.0f || vl->layer->day->count > 1;
    }
    if (moves) {
        v->timer = lv_timer_create(view_tick, ANIM_MS, v);
    }
    return v;
}

void scene_view_delete(scene_view_t *v)
{
    if (!v) {
        return;
    }
    if (v->timer) {
        lv_timer_delete(v->timer);
    }
    lv_obj_delete(v->root);
    hal_bulk_free((void *)v->still_dsc.data);
    free(v->layers);
    free(v);
}

void scene_view_set_paused(scene_view_t *v, bool paused)
{
    if (v && v->timer) {
        if (paused) {
            lv_timer_pause(v->timer);
        } else {
            lv_timer_resume(v->timer);
        }
    }
}

void scene_view_set_night(scene_view_t *v, bool night)
{
    if (!v || v->night == night) {
        return;
    }
    v->night = night;
    if (v->still) {
        still_build(v);
        return;
    }
    const uint32_t elapsed = lv_tick_elaps(v->start);
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        if (v->layers[i].layer->night) {
            layer_place(v, &v->layers[i], elapsed);
        }
    }
}

void scene_view_set_camera(scene_view_t *v, float cam_x, float cam_y, int32_t zoom)
{
    if (!v || (v->cam_x == cam_x && v->cam_y == cam_y && v->zoom == zoom)) {
        return;
    }
    const bool rescale = v->zoom != zoom;
    v->cam_x = cam_x;
    v->cam_y = cam_y;
    v->zoom = zoom;
    if (zoom > 1) {
        bool ready = v->still && !rescale && v->still_cam_y == cam_y && v->still_night == v->night;
        if (!ready) {
            if (rescale) {
                still_free(v);
            }
            ready = still_build(v);
            if (ready) {
                layers_show(v, false);
            } else {
                still_free(v); /* falls back to LVGL scaling the layers */
            }
        }
        if (ready) {
            lv_obj_set_pos(v->still, (int32_t)lroundf(-cam_x * zoom + v->screen_w / 2.0f), 0);
            return;
        }
    } else if (v->still) {
        still_free(v);
        layers_show(v, true);
    }
    const uint32_t elapsed = lv_tick_elaps(v->start);
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        view_layer_t *vl = &v->layers[i];
        if (rescale) {
            for (int t = 0; t < vl->tile_count; t++) {
                lv_image_set_scale(vl->tiles[t], LV_SCALE_NONE * lvgl_scale(v));
            }
            vl->shown = NULL;
        }
        layer_place(v, vl, elapsed);
    }
}

void scene_view_set_scroll(scene_view_t *v, float distance)
{
    if (!v || v->scroll == distance) {
        return;
    }
    v->scroll = distance;
    const uint32_t elapsed = lv_tick_elaps(v->start);
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        if (v->layers[i].layer->scroll != 0.0f) {
            layer_place(v, &v->layers[i], elapsed);
        }
    }
}
