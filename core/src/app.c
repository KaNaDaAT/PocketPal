#include "pocketpal/app.h"

#include "lvgl.h"

/* Placeholder pet for M0. The pack-driven animation player replaces it in M1. */

#define ROOT_Y 20
#define BODY_W 170
#define BODY_H 150
#define BREATH_PX 8
#define EYE_W 18
#define EYE_H 26
#define EYE_DX 32
#define EYE_Y 44
#define SHADOW_W 140
#define SHADOW_H 16
#define JUMP_PX 70

typedef struct {
    lv_obj_t *root;
    lv_obj_t *body;
    lv_obj_t *eyes[2];
    lv_obj_t *shadow;
    lv_obj_t *hint;
} pet_t;

static pet_t pet;

static lv_obj_t *blob_create(lv_obj_t *parent, int32_t w, int32_t h, uint32_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_scrollable(obj, false);
    return obj;
}

/** Eyes close toward their middle, so the offset follows the height. */
static void eyes_place(int32_t h)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_height(pet.eyes[i], h);
        lv_obj_align(pet.eyes[i], LV_ALIGN_TOP_MID, i ? EYE_DX : -EYE_DX, EYE_Y + (EYE_H - h) / 2);
    }
}

static void breathe_cb(void *var, int32_t v)
{
    LV_UNUSED(var);
    lv_obj_set_height(pet.body, BODY_H - v);
}

static void blink_cb(void *var, int32_t v)
{
    LV_UNUSED(var);
    eyes_place(v);
}

static void jump_cb(void *var, int32_t v)
{
    LV_UNUSED(var);
    lv_obj_set_style_translate_y(pet.root, -v, 0);
    lv_obj_set_width(pet.shadow, SHADOW_W - v);
}

/** Sets up an animation that runs from, to, and back again. */
static void anim_setup(lv_anim_t *a, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms,
                       uint32_t reverse_ms, lv_anim_path_cb_t path)
{
    lv_anim_init(a);
    lv_anim_set_var(a, &pet);
    lv_anim_set_exec_cb(a, cb);
    lv_anim_set_values(a, from, to);
    lv_anim_set_duration(a, ms);
    lv_anim_set_reverse_duration(a, reverse_ms);
    lv_anim_set_path_cb(a, path);
}

static void anim_play(lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms,
                      uint32_t reverse_ms, lv_anim_path_cb_t path)
{
    lv_anim_t a;
    anim_setup(&a, cb, from, to, ms, reverse_ms, path);
    lv_anim_start(&a);
}

static void anim_loop(lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms,
                      uint32_t pause_ms, lv_anim_path_cb_t path)
{
    lv_anim_t a;
    anim_setup(&a, cb, from, to, ms, ms, path);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_repeat_delay(&a, pause_ms);
    lv_anim_start(&a);
}

static void screen_clicked_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (lv_anim_get(&pet, jump_cb)) {
        return;
    }
    anim_play(jump_cb, 0, JUMP_PX, 260, 300, lv_anim_path_ease_out);
    if (pet.hint) {
        lv_obj_fade_out(pet.hint, 300, 0);
        pet.hint = NULL;
    }
}

static lv_obj_t *label_create(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0x7A7A7A), 0);
    return label;
}

void app_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);
    lv_obj_add_event_cb(scr, screen_clicked_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = label_create(scr, "PocketPal", &lv_font_montserrat_24);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 70);

    pet.shadow = blob_create(scr, SHADOW_W, SHADOW_H, 0x262626);
    lv_obj_align(pet.shadow, LV_ALIGN_CENTER, 0, ROOT_Y + BODY_H / 2);

    pet.root = lv_obj_create(scr);
    lv_obj_remove_style_all(pet.root);
    lv_obj_set_size(pet.root, BODY_W, BODY_H);
    lv_obj_align(pet.root, LV_ALIGN_CENTER, 0, ROOT_Y);
    lv_obj_set_clickable(pet.root, false);
    lv_obj_set_scrollable(pet.root, false);

    pet.body = blob_create(pet.root, BODY_W, BODY_H, 0x7FD1AE);
    lv_obj_align(pet.body, LV_ALIGN_BOTTOM_MID, 0, 0);
    for (int i = 0; i < 2; i++) {
        pet.eyes[i] = blob_create(pet.body, EYE_W, EYE_H, 0x1B1B1B);
    }
    eyes_place(EYE_H);

    pet.hint = label_create(scr, "tap me", &lv_font_montserrat_14);
    lv_obj_align(pet.hint, LV_ALIGN_BOTTOM_MID, 0, -80);

    anim_loop(breathe_cb, 0, BREATH_PX, 1400, 0, lv_anim_path_ease_in_out);
    anim_loop(blink_cb, EYE_H, 3, 90, 3200, lv_anim_path_ease_in_out);
}
