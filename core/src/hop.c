#include "hop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pocketpal/hal.h"
#include "pocketpal/player.h"
#include "pocketpal/sound.h"

#define TICK_MS 15
#define MAX_STEP_MS 50
#define START_FEET_Y 400 /**< where the pet stands at the start, from the top of the screen */
#define CAMERA_LINE 0.42f /**< the camera climbs once the feet pass this share of the screen */
#define FALL_OUT_PX 60
#define OVER_DELAY_MS 700

/* Speeds in pixels per second. A bounce reaches about 206 px, a spring about 560. */
#define GRAVITY 1400.0f
#define BOUNCE_SPEED 760.0f
#define SPRING_SPEED 1250.0f
#define MAX_SIDE_SPEED 340.0f
#define SIDE_ACCEL 2400.0f
#define TILT_DEAD_G 0.05f
#define TILT_FULL_G 0.40f
#define HITBOX_INSET 0.2f

#define PLATFORMS_MAX 16
#define PLATFORM_W 72
#define PLATFORM_H 14
#define START_W 140
#define SPRING_W 18
#define SPRING_H 10
#define EDGE_PX 30
#define GAP_MIN 70.0f
#define GAP_MAX 175.0f
#define GAP_GROWS_OVER 9000.0f /**< climbed pixels until gaps reach GAP_MAX */
#define MOVING_FROM 2500.0f
#define CRUMBLE_FROM 6000.0f
#define MOVING_SPEED 90.0f
#define SPRING_PERCENT 8
#define POINT_PX 10

#define TEXT 0xEEEEEE

typedef enum { PLAIN, MOVING, CRUMBLE } kind_t;

static const uint32_t FILL[] = {[PLAIN] = 0x6CC06A, [MOVING] = 0x5AA9E6, [CRUMBLE] = 0xB98A5A};
static const uint32_t EDGE[] = {[PLAIN] = 0x3F7F3E, [MOVING] = 0x2F6EA6, [CRUMBLE] = 0x7A5634};

typedef struct {
    lv_obj_t *obj;
    lv_obj_t *spring;
    bool active;
    bool has_spring;
    kind_t kind;
    float x; /**< world x of the left edge */
    float y; /**< world y of the top */
    float vx;
    int32_t w;
} platform_t;

typedef enum { READY, PLAYING, OVER } phase_t;

struct hop {
    pack_t *pack;
    hop_over_cb_t on_over;
    lv_obj_t *root;
    lv_obj_t *score;
    lv_obj_t *hint;
    player_t *player;
    lv_timer_t *timer;
    platform_t platforms[PLATFORMS_MAX];
    int32_t w;
    int32_t h;

    phase_t phase;
    bool paused;
    bool over_reported;
    uint32_t last_tick;
    uint32_t now;
    uint32_t run_ms;
    uint32_t over_at;
    float x;    /**< feet, world pixels. World y grows downward like the screen's */
    float y;
    float drawn_x; /**< x the pet was last drawn at, which its hitbox refers to */
    float vx;
    float vy;   /**< downward speed */
    float cam;  /**< world y at the top of the screen */
    float start_y;
    float top_y; /**< highest feet position reached */
    float next_y;
    bool facing_left;
    bool touching;
    int32_t touch_x;
    float level; /**< the tilt when the game started, which counts as level */
    uint32_t score_shown;
};

/** The pet's animations and events play the pack's sounds of the same name. */
static void sound_cb(player_t *player, const char *event, void *user)
{
    LV_UNUSED(player);
    LV_UNUSED(user);
    sound_play(event);
}

static uint32_t points(const hop_t *h)
{
    return h->phase == READY ? 0 : (uint32_t)((h->start_y - h->top_y) / POINT_PX);
}

static lv_obj_t *box_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_scrollable(obj, false);
    return obj;
}

static platform_t *platform_add(hop_t *h, kind_t kind, float x, float y, int32_t w, bool spring)
{
    for (int i = 0; i < PLATFORMS_MAX; i++) {
        platform_t *p = &h->platforms[i];
        if (p->active) {
            continue;
        }
        *p = (platform_t){p->obj, p->spring, true, spring, kind, x, y, 0.0f, w};
        if (kind == MOVING) {
            p->vx = lv_rand(0, 1) ? MOVING_SPEED : -MOVING_SPEED;
        }
        lv_obj_set_size(p->obj, w, PLATFORM_H);
        lv_obj_set_style_bg_color(p->obj, lv_color_hex(FILL[kind]), 0);
        lv_obj_set_style_border_color(p->obj, lv_color_hex(EDGE[kind]), 0);
        lv_obj_set_hidden(p->obj, false);
        lv_obj_set_hidden(p->spring, !spring);
        return p;
    }
    return NULL;
}

/** The gap to the next platform grows as the pet climbs. */
static float gap(const hop_t *h)
{
    const float t = LV_MIN(1.0f, (h->start_y - h->next_y) / GAP_GROWS_OVER);
    return GAP_MIN + (GAP_MAX - GAP_MIN) * t * (float)lv_rand(60, 100) / 100.0f;
}

/** Adds platforms up to one screen above the top of the screen. */
static void spawn(hop_t *h)
{
    while (h->next_y > h->cam - h->h) {
        const float climbed = h->start_y - h->next_y;
        const int32_t roll = (int32_t)lv_rand(0, 99);
        const kind_t kind = climbed > CRUMBLE_FROM && roll < 15 ? CRUMBLE : climbed > MOVING_FROM && roll < 40 ? MOVING : PLAIN;
        const float x = (float)lv_rand(EDGE_PX, (uint32_t)(h->w - EDGE_PX - PLATFORM_W));
        platform_add(h, kind, x, h->next_y, PLATFORM_W, kind != CRUMBLE && lv_rand(0, 99) < SPRING_PERCENT);
        h->next_y -= gap(h);
    }
}

/** The pet's hitbox in world pixels, a bit narrower than drawn. */
static void pet_span(const hop_t *h, float *left, float *right)
{
    lv_area_t box;
    player_get_hitbox(h->player, &box);
    const float inset = (box.x2 - box.x1) * HITBOX_INSET;
    *left = box.x1 + inset;
    *right = box.x2 - inset;
}

static void bounce(hop_t *h, platform_t *p, float left, float right)
{
    const float spring_x = p->x + p->w / 2.0f - SPRING_W / 2.0f;
    const bool spring = p->has_spring && right >= spring_x && left <= spring_x + SPRING_W;
    h->vy = -(spring ? SPRING_SPEED : BOUNCE_SPEED);
    if (spring) {
        sound_play("spring");
    }
    h->y = p->y;
    if (p->kind == CRUMBLE) {
        p->active = false;
        lv_obj_set_hidden(p->obj, true);
    }
    player_set_state(h->player, "jump");
}

static void steer(hop_t *h, float dt)
{
    float target = 0.0f;
    float tilt;
    if (h->touching) {
        target = LV_CLAMP(-1.0f, (h->touch_x - h->w / 2.0f) / (h->w / 4.0f), 1.0f) * MAX_SIDE_SPEED;
    } else if (hal_tilt(&tilt) && fabsf(tilt - h->level) > TILT_DEAD_G) {
        tilt -= h->level;
        const float t = (fabsf(tilt) - TILT_DEAD_G) / (TILT_FULL_G - TILT_DEAD_G);
        target = (tilt > 0 ? 1.0f : -1.0f) * LV_MIN(1.0f, t) * MAX_SIDE_SPEED;
    }
    const float change = SIDE_ACCEL * dt;
    h->vx += LV_CLAMP(-change, target - h->vx, change);
    if (fabsf(h->vx) > 20.0f) {
        h->facing_left = h->vx < 0;
    }
}

static void step(hop_t *h, uint32_t ms)
{
    const float dt = ms / 1000.0f;
    for (int i = 0; i < PLATFORMS_MAX; i++) {
        platform_t *p = &h->platforms[i];
        if (p->active && p->kind == MOVING) {
            p->x += p->vx * dt;
            if (p->x < EDGE_PX || p->x + p->w > h->w - EDGE_PX) {
                p->vx = -p->vx;
                p->x = LV_CLAMP(EDGE_PX, p->x, h->w - EDGE_PX - p->w);
            }
        }
    }
    if (h->phase == READY) {
        return;
    }
    if (h->phase == PLAYING) {
        h->run_ms += ms;
        steer(h, dt);
    }
    const float last_y = h->y;
    h->x += h->vx * dt;
    if (h->x < 0) {
        h->x += h->w;
    } else if (h->x >= h->w) {
        h->x -= h->w;
    }
    h->vy += GRAVITY * dt;
    h->y += h->vy * dt;
    if (h->phase == PLAYING && h->vy > 0) {
        float left, right;
        pet_span(h, &left, &right);
        float shift = h->x - h->drawn_x;
        if (fabsf(shift) > h->w / 2.0f) {
            shift -= shift > 0 ? h->w : -h->w; /* wrapped around since it was drawn */
        }
        for (int i = 0; i < PLATFORMS_MAX; i++) {
            platform_t *p = &h->platforms[i];
            if (p->active && last_y <= p->y && h->y >= p->y && right + shift >= p->x && left + shift <= p->x + p->w) {
                bounce(h, p, left + shift, right + shift);
                break;
            }
        }
    }
    h->top_y = LV_MIN(h->top_y, h->y);
    h->cam = LV_MIN(h->cam, h->y - h->h * CAMERA_LINE);
    for (int i = 0; i < PLATFORMS_MAX; i++) {
        platform_t *p = &h->platforms[i];
        if (p->active && p->y - h->cam > h->h + PLATFORM_H) {
            p->active = false;
            lv_obj_set_hidden(p->obj, true);
        }
    }
    if (h->phase == PLAYING) {
        spawn(h);
        if (h->y - h->cam > h->h + FALL_OUT_PX) {
            sound_play("game_over");
            h->phase = OVER;
            h->over_at = h->now;
        }
    } else if (!h->over_reported && h->now - h->over_at >= OVER_DELAY_MS) {
        h->over_reported = true;
        h->on_over(h);
    }
}

static void place(hop_t *h)
{
    player_set_view(h->player, 1, h->facing_left != h->pack->faces_left);
    h->drawn_x = (float)lroundf(h->x);
    player_set_pos(h->player, (int32_t)h->drawn_x, (int32_t)lroundf(h->y - h->cam));
    for (int i = 0; i < PLATFORMS_MAX; i++) {
        const platform_t *p = &h->platforms[i];
        if (p->active) {
            lv_obj_set_pos(p->obj, (int32_t)lroundf(p->x), (int32_t)lroundf(p->y - h->cam));
        }
    }
    const uint32_t score = points(h);
    if (score != h->score_shown) {
        h->score_shown = score;
        lv_label_set_text_fmt(h->score, "%u", (unsigned)score);
    }
}

static void tick(lv_timer_t *t)
{
    hop_t *h = lv_timer_get_user_data(t);
    const uint32_t ms = LV_MIN(lv_tick_elaps(h->last_tick), MAX_STEP_MS);
    h->last_tick = lv_tick_get();
    if (h->paused) {
        return;
    }
    h->now += ms;
    step(h, ms);
    place(h);
}

static void touch_cb(lv_event_t *e)
{
    hop_t *h = lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p = {0, 0};
    if (indev) {
        lv_indev_get_point(indev, &p);
    }
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        if (h->paused) {
            break;
        }
        if (h->phase == READY) {
            /* However the board is held when the game starts counts as level. */
            if (!hal_tilt(&h->level)) {
                h->level = 0.0f;
            }
            h->phase = PLAYING;
            h->vy = -BOUNCE_SPEED;
            player_set_state(h->player, "jump");
            lv_obj_set_hidden(h->hint, true);
            break;
        }
        h->touching = true;
        h->touch_x = p.x;
        break;
    case LV_EVENT_PRESSING:
        h->touch_x = p.x;
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        h->touching = false;
        break;
    default:
        break;
    }
}

static lv_obj_t *label_create(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(TEXT), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

static void hint_create(hop_t *h)
{
    h->hint = box_create(h->root);
    lv_obj_set_size(h->hint, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(h->hint, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(h->hint, LV_OPA_50, 0);
    lv_obj_set_style_radius(h->hint, 24, 0);
    lv_obj_set_style_pad_hor(h->hint, 22, 0);
    lv_obj_set_style_pad_ver(h->hint, 10, 0);
    lv_obj_set_flex_flow(h->hint, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(h->hint, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_label_set_text(label_create(h->hint, &lv_font_montserrat_24), "Tap to hop");
    lv_label_set_text(label_create(h->hint, &lv_font_montserrat_14), "tilt the board to steer\nor hold left or right");
    lv_obj_align(h->hint, LV_ALIGN_TOP_MID, 0, 120);
}

hop_t *hop_create(lv_obj_t *parent, pack_t *pack, bool night, hop_over_cb_t on_over)
{
    hop_t *h = calloc(1, sizeof *h);
    if (!h) {
        return NULL;
    }
    h->pack = pack;
    h->on_over = on_over;
    lv_display_t *disp = lv_display_get_default();
    h->w = lv_display_get_horizontal_resolution(disp);
    h->h = lv_display_get_vertical_resolution(disp);
    for (uint16_t i = 0; i < pack->anim_count; i++) {
        if (pack->anims[i].runner) {
            pack_acquire(pack, &pack->anims[i]);
        }
    }

    h->root = box_create(parent);
    lv_obj_set_size(h->root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(h->root, lv_color_hex(night ? 0x0E1430 : 0x5AA0E6), 0);
    lv_obj_set_style_bg_grad_color(h->root, lv_color_hex(night ? 0x26305E : 0xBEE1F5), 0);
    lv_obj_set_style_bg_grad_dir(h->root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_clickable(h->root, true);
    lv_obj_set_gesture_bubble(h->root, false);
    lv_obj_add_event_cb(h->root, touch_cb, LV_EVENT_ALL, h);

    for (int i = 0; i < PLATFORMS_MAX; i++) {
        platform_t *p = &h->platforms[i];
        p->obj = box_create(h->root);
        lv_obj_set_style_radius(p->obj, PLATFORM_H / 2, 0);
        lv_obj_set_style_border_width(p->obj, 3, 0);
        p->spring = box_create(p->obj);
        lv_obj_set_size(p->spring, SPRING_W, SPRING_H);
        lv_obj_set_style_radius(p->spring, 3, 0);
        lv_obj_set_style_bg_color(p->spring, lv_color_hex(0xFFC45C), 0);
        lv_obj_set_style_border_width(p->spring, 2, 0);
        lv_obj_set_style_border_color(p->spring, lv_color_hex(0xC98A1E), 0);
        lv_obj_align(p->spring, LV_ALIGN_TOP_MID, 0, -SPRING_H - 1);
        lv_obj_set_overflow_visible(p->obj, true);
        lv_obj_set_hidden(p->obj, true);
    }
    h->player = player_create(h->root, pack);
    player_set_callbacks(h->player, NULL, sound_cb, NULL);
    hint_create(h);
    h->score = label_create(h->root, &lv_font_montserrat_24);
    lv_obj_align(h->score, LV_ALIGN_TOP_MID, 0, 24);
    hop_restart(h);
    h->last_tick = lv_tick_get();
    h->timer = lv_timer_create(tick, TICK_MS, h);
    return h;
}

void hop_delete(hop_t *h)
{
    if (!h) {
        return;
    }
    lv_timer_delete(h->timer);
    player_delete(h->player);
    lv_obj_delete(h->root);
    for (uint16_t i = 0; i < h->pack->anim_count; i++) {
        if (h->pack->anims[i].runner) {
            pack_release(h->pack, &h->pack->anims[i]);
        }
    }
    free(h);
}

void hop_set_paused(hop_t *h, bool paused)
{
    h->paused = paused;
}

void hop_restart(hop_t *h)
{
    for (int i = 0; i < PLATFORMS_MAX; i++) {
        h->platforms[i].active = false;
        lv_obj_set_hidden(h->platforms[i].obj, true);
    }
    h->phase = READY;
    h->paused = false;
    h->over_reported = false;
    h->run_ms = 0;
    h->now = 0;
    h->cam = 0.0f;
    h->x = h->w / 2.0f;
    h->y = h->start_y = h->top_y = START_FEET_Y;
    h->vx = h->vy = 0.0f;
    h->touching = false;
    h->facing_left = false;
    platform_add(h, PLAIN, h->x - START_W / 2.0f, h->y, START_W, false);
    h->next_y = h->y - GAP_MIN;
    spawn(h);
    player_set_state(h->player, "walk");
    lv_obj_set_hidden(h->hint, false);
    lv_label_set_text(h->score, "0");
    h->score_shown = 0;
    place(h);
}

hop_result_t hop_result(const hop_t *h)
{
    return (hop_result_t){points(h), h->run_ms / 1000};
}
