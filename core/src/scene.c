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
    bool night;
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
            frames_upscale(&f->img, s, dst, &scaled);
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

/** Horizontal position of a layer's left edge. Drift moves it left, and it wraps around. */
static int32_t layer_x(const scene_view_t *v, const scene_layer_t *l, int32_t w, uint32_t elapsed)
{
    const float offset = l->drift * v->scene->scale * (float)elapsed / 1000.0f;
    if (l->repeat) {
        int32_t x = -(int32_t)fmodf(offset, (float)w);
        return x > 0 ? x - w : x;
    }
    const int32_t x0 = (v->screen_w - w) / 2;
    if (l->drift == 0.0f) {
        return x0;
    }
    const float period = (float)(v->screen_w + w);
    float pos = fmodf((float)(x0 + w) - offset, period);
    if (pos < 0) {
        pos += period;
    }
    return (int32_t)pos - w;
}

static void layer_place(scene_view_t *v, view_layer_t *vl, uint32_t elapsed)
{
    const scene_layer_t *l = vl->layer;
    const scene_image_t *img = v->night && l->night ? l->night : l->day;
    const int32_t s = v->scene->scale;
    const int32_t w = img->w * s;
    const pack_frame_t *f = &img->frames[frame_at(l, elapsed)];
    const int32_t x = layer_x(v, l, w, elapsed);
    const bool empty = !f->img.header.w;
    for (int i = 0; i < vl->tile_count; i++) {
        lv_obj_t *tile = vl->tiles[i];
        lv_obj_set_hidden(tile, empty);
        if (empty) {
            continue;
        }
        if (vl->shown != &f->img) {
            frames_image_show(tile, &f->img, v->scene->upscaled ? 1 : s);
        }
        lv_obj_set_pos(tile, x + i * w + f->x * s, l->y * s + f->y * s);
    }
    vl->shown = empty ? NULL : &f->img;
}

static void view_tick(lv_timer_t *t)
{
    scene_view_t *v = lv_timer_get_user_data(t);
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
    v->screen_w = lv_display_get_horizontal_resolution(lv_display_get_default());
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
            vl->tiles[t] = frames_image_create(v->root, scene->upscaled ? 1 : scene->scale, scene->nearest);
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
    free(v->layers);
    free(v);
}

void scene_view_set_night(scene_view_t *v, bool night)
{
    if (!v || v->night == night) {
        return;
    }
    v->night = night;
    const uint32_t elapsed = lv_tick_elaps(v->start);
    for (uint16_t i = 0; i < v->scene->layer_count; i++) {
        if (v->layers[i].layer->night) {
            layer_place(v, &v->layers[i], elapsed);
        }
    }
}
