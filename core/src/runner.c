#include "runner.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pocketpal/player.h"
#include "pocketpal/sound.h"

#define BAND_TOP 70
#define BAND_H 326
#define GROUND_Y 260 /**< the ground line, from the top of the band */
#define FEET_X 150
#define HOME_FEET_Y 343 /**< where the home screen puts the feet when a scene has no ground_y */
#define TICK_MS 15
#define MAX_STEP_MS 50
#define SPAWN_AHEAD 60

/* Speeds in pixels per second, times in milliseconds. */
#define READY_SPEED 120.0f
#define START_SPEED 200.0f
#define SPEED_RAMP 4.0f
#define MAX_SPEED 480.0f
#define RUN_AT 290.0f
#define GRAVITY 1850.0f
#define JUMP_SPEED 700.0f
#define JUMP_CUT 260.0f
#define JUMP_BUFFER_MS 120
#define DASH_MS 320
#define DASH_BOOST 1.8f
#define DASH_COOLDOWN_MS 600
#define SWIPE_PX 40
#define SWIPE_MS 300
#define HEARTS 3
#define HURT_MS 450
#define SAFE_MS 1500
#define BLINK_MS 100
#define HIT_SLOWDOWN 0.8f
#define OVER_DELAY_MS 1000
#define HITBOX_INSET 0.15f

#define OBSTACLES_MAX 6
#define COINS_MAX 16
#define COIN_PX 22
#define COIN_GAP 34
#define COIN_POINTS 10
#define CRATE_POINTS 25
#define POINT_PX 10 /**< distance per point */

#define TEXT 0xEEEEEE
#define HEART_ON 0xF05A78
#define HEART_OFF 0x3A3A3A

typedef enum { ROCK, CRATE, STACK } kind_t;

static const struct {
    int32_t w;
    int32_t h;
    uint32_t fill;
    uint32_t edge;
    int32_t radius;
} KINDS[] = {
    [ROCK] = {42, 34, 0x8E8E8E, 0x5F5F5F, 14},
    [CRATE] = {44, 44, 0xB57B45, 0x6F4626, 4},
    [STACK] = {44, 88, 0xB57B45, 0x6F4626, 4},
};

typedef struct {
    lv_obj_t *obj;
    lv_obj_t *seam; /**< the line between two stacked crates */
    bool active;
    kind_t kind;
    float x; /**< world x of the left edge */
} obstacle_t;

typedef struct {
    lv_obj_t *obj;
    bool active;
    float x;
    int32_t lift; /**< bottom edge above the ground */
} coin_t;

typedef enum { READY, RUNNING, OVER } phase_t;

struct runner {
    pack_t *pack;
    runner_over_cb_t on_over;
    lv_obj_t *root;
    lv_obj_t *band;
    lv_obj_t *score;
    lv_obj_t *hint;
    lv_obj_t *hearts[HEARTS];
    scene_view_t *view;
    player_t *player;
    lv_timer_t *timer;
    obstacle_t obstacles[OBSTACLES_MAX];
    coin_t coins[COINS_MAX];
    int32_t w;

    phase_t phase;
    bool paused;
    bool over_reported;
    uint32_t last_tick;
    uint32_t now; /**< the runner's clock, stopped while paused */
    uint32_t run_ms;
    float dist;   /**< how far the world scrolled */
    float start_dist;
    float speed;
    float height; /**< feet above the ground */
    float vy;     /**< upward speed */
    float next_spawn;
    int hearts_left;
    uint32_t bonus;
    uint32_t score_shown;

    bool holding;
    bool swiped;
    lv_point_t press;
    uint32_t press_tick;
    bool jump_wanted;
    uint32_t jump_wanted_at;
    uint32_t dash_until;
    uint32_t dash_ready_at;
    uint32_t hurt_until;
    uint32_t safe_until;
    uint32_t over_at;
    char shown[PACK_NAME_MAX];
};

static bool airborne(const runner_t *r)
{
    return r->height > 0.0f || r->vy > 0.0f;
}

static bool dashing(const runner_t *r)
{
    return r->now < r->dash_until;
}

/** The pet's animations and events play the pack's sounds of the same name. */
static void sound_cb(player_t *player, const char *event, void *user)
{
    LV_UNUSED(player);
    LV_UNUSED(user);
    sound_play(event);
}

static void show_state(runner_t *r, const char *state)
{
    snprintf(r->shown, sizeof r->shown, "%s", state);
    player_set_state(r->player, state);
}

/** The state the movement calls for. Airborne after a dash or a hit, the pet falls. */
static const char *wanted(const runner_t *r)
{
    if (r->phase == OVER || r->now < r->hurt_until) {
        return "hurt";
    }
    if (dashing(r)) {
        return "dash";
    }
    if (airborne(r)) {
        return strcmp(r->shown, "jump") == 0 ? "jump" : "fall";
    }
    return r->phase == RUNNING && r->speed >= RUN_AT ? "run" : "walk";
}

static uint32_t points(const runner_t *r)
{
    return r->phase == READY ? 0 : (uint32_t)((r->dist - r->start_dist) / POINT_PX) + r->bonus;
}

static void hearts_update(runner_t *r)
{
    for (int i = 0; i < HEARTS; i++) {
        lv_obj_set_style_bg_color(r->hearts[i], lv_color_hex(i < r->hearts_left ? HEART_ON : HEART_OFF), 0);
    }
}

static void jump(runner_t *r)
{
    r->vy = r->holding ? JUMP_SPEED : JUMP_CUT;
    r->jump_wanted = false;
    show_state(r, "jump");
}

static void dash(runner_t *r)
{
    if (r->now < r->dash_ready_at || r->now < r->hurt_until) {
        return;
    }
    r->dash_until = r->now + DASH_MS;
    r->dash_ready_at = r->dash_until + DASH_COOLDOWN_MS;
    if (airborne(r)) {
        r->vy = 0.0f; /* hovers until the dash ends */
    }
    show_state(r, "dash");
}

static void hurt(runner_t *r)
{
    r->hearts_left--;
    hearts_update(r);
    r->hurt_until = r->now + HURT_MS;
    r->safe_until = r->now + SAFE_MS;
    r->dash_until = 0;
    r->speed = LV_MAX(START_SPEED, r->speed * HIT_SLOWDOWN);
    if (r->hearts_left <= 0) {
        sound_play("game_over");
        r->phase = OVER;
        r->over_at = r->now;
        r->speed = 0.0f;
    }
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

static void obstacle_add(runner_t *r, kind_t kind, float x)
{
    for (int i = 0; i < OBSTACLES_MAX; i++) {
        obstacle_t *ob = &r->obstacles[i];
        if (ob->active) {
            continue;
        }
        ob->active = true;
        ob->kind = kind;
        ob->x = x;
        lv_obj_set_size(ob->obj, KINDS[kind].w, KINDS[kind].h);
        lv_obj_set_style_bg_color(ob->obj, lv_color_hex(KINDS[kind].fill), 0);
        lv_obj_set_style_border_color(ob->obj, lv_color_hex(KINDS[kind].edge), 0);
        lv_obj_set_style_radius(ob->obj, KINDS[kind].radius, 0);
        lv_obj_set_hidden(ob->seam, kind != STACK);
        lv_obj_set_hidden(ob->obj, false);
        return;
    }
}

static void coin_add(runner_t *r, float x, int32_t lift)
{
    for (int i = 0; i < COINS_MAX; i++) {
        coin_t *c = &r->coins[i];
        if (!c->active) {
            *c = (coin_t){c->obj, true, x, lift};
            lv_obj_set_hidden(c->obj, false);
            return;
        }
    }
}

/** Five coins on the arc of a jump over the obstacle that starts at `x`. */
static void coin_arc(runner_t *r, float x, kind_t kind)
{
    static const int32_t LIFT[] = {60, 90, 100, 90, 60};
    const float mid = x + KINDS[kind].w / 2.0f - COIN_PX / 2.0f;
    for (int i = 0; i < 5; i++) {
        coin_add(r, mid + (i - 2) * COIN_GAP, LIFT[i] + KINDS[kind].h / 2);
    }
}

/** Places obstacles and coins until just past the right edge of the screen. */
static void spawn(runner_t *r)
{
    while (r->next_spawn - r->dist < r->w + SPAWN_AHEAD) {
        const uint32_t t = r->run_ms / 1000;
        const int32_t roll = (int32_t)lv_rand(0, 99);
        const kind_t kind = t < 8 ? ROCK : t < 20 ? (roll < 60 ? ROCK : CRATE) : roll < 45 ? ROCK : roll < 75 ? CRATE : STACK;
        const float x = r->next_spawn;
        obstacle_add(r, kind, x);
        if (kind != STACK && lv_rand(0, 99) < 30) {
            coin_arc(r, x, kind);
        }
        const float gap = r->speed * (float)lv_rand(105, 185) / 100.0f;
        if (lv_rand(0, 99) < 30) {
            const float row = x + KINDS[kind].w + gap / 2.0f - 2 * COIN_GAP;
            for (int i = 0; i < 4; i++) {
                coin_add(r, row + i * COIN_GAP, 8);
            }
        }
        r->next_spawn = x + KINDS[kind].w + gap;
    }
}

static bool overlap(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

/** The pet's hitbox in band pixels, a bit smaller than drawn so near misses count as misses. */
static void pet_box(const runner_t *r, lv_area_t *box)
{
    player_get_hitbox(r->player, box);
    const int32_t inset = (int32_t)((box->x2 - box->x1) * HITBOX_INSET);
    box->x1 += inset;
    box->x2 -= inset;
    box->y1 += inset;
}

static void collide(runner_t *r)
{
    lv_area_t pet;
    pet_box(r, &pet);
    for (int i = 0; i < OBSTACLES_MAX; i++) {
        obstacle_t *ob = &r->obstacles[i];
        const int32_t x = (int32_t)lroundf(ob->x - r->dist);
        const lv_area_t box = {x, GROUND_Y - KINDS[ob->kind].h, x + KINDS[ob->kind].w - 1, GROUND_Y - 1};
        if (!ob->active || !overlap(&pet, &box)) {
            continue;
        }
        if (dashing(r) && ob->kind != ROCK) {
            ob->active = false;
            lv_obj_set_hidden(ob->obj, true);
            r->bonus += CRATE_POINTS;
            sound_play("crate");
        } else if (r->now >= r->safe_until) {
            hurt(r);
            return;
        }
    }
    for (int i = 0; i < COINS_MAX; i++) {
        coin_t *c = &r->coins[i];
        const int32_t x = (int32_t)lroundf(c->x - r->dist);
        const lv_area_t box = {x, GROUND_Y - c->lift - COIN_PX, x + COIN_PX - 1, GROUND_Y - c->lift - 1};
        if (c->active && overlap(&pet, &box)) {
            c->active = false;
            lv_obj_set_hidden(c->obj, true);
            r->bonus += COIN_POINTS;
            sound_play("coin");
        }
    }
}

/** Drops what scrolled off the left edge. */
static void recycle(runner_t *r)
{
    for (int i = 0; i < OBSTACLES_MAX; i++) {
        obstacle_t *ob = &r->obstacles[i];
        if (ob->active && ob->x + KINDS[ob->kind].w < r->dist) {
            ob->active = false;
            lv_obj_set_hidden(ob->obj, true);
        }
    }
    for (int i = 0; i < COINS_MAX; i++) {
        coin_t *c = &r->coins[i];
        if (c->active && c->x + COIN_PX < r->dist) {
            c->active = false;
            lv_obj_set_hidden(c->obj, true);
        }
    }
}

static void step(runner_t *r, uint32_t ms)
{
    const float dt = ms / 1000.0f;
    if (r->phase == RUNNING) {
        r->run_ms += ms;
        r->speed = LV_MIN(MAX_SPEED, r->speed + SPEED_RAMP * dt);
    }
    r->dist += r->speed * (dashing(r) ? DASH_BOOST : 1.0f) * dt;
    if (airborne(r)) {
        if (!dashing(r)) {
            r->vy -= GRAVITY * dt;
        }
        r->height += r->vy * dt;
        if (r->height <= 0.0f) {
            r->height = 0.0f;
            r->vy = 0.0f;
            if (r->phase == RUNNING && r->jump_wanted && r->now - r->jump_wanted_at <= JUMP_BUFFER_MS) {
                jump(r);
            }
            r->jump_wanted = false;
        }
    }
    if (r->phase == RUNNING) {
        spawn(r);
        collide(r);
    }
    recycle(r);
    const char *state = wanted(r);
    if (strcmp(state, r->shown) != 0) {
        show_state(r, state);
    }
    if (r->phase == OVER && !r->over_reported && r->now - r->over_at >= OVER_DELAY_MS) {
        r->over_reported = true;
        r->on_over(r);
    }
}

static void place(runner_t *r)
{
    player_set_pos(r->player, FEET_X, GROUND_Y - (int32_t)lroundf(r->height));
    const bool blink = r->phase == RUNNING && r->now < r->safe_until && (r->now / BLINK_MS) % 2;
    player_set_opa(r->player, blink ? LV_OPA_40 : LV_OPA_COVER);
    scene_view_set_scroll(r->view, r->dist);
    for (int i = 0; i < OBSTACLES_MAX; i++) {
        const obstacle_t *ob = &r->obstacles[i];
        if (ob->active) {
            lv_obj_set_pos(ob->obj, (int32_t)lroundf(ob->x - r->dist), GROUND_Y - KINDS[ob->kind].h);
        }
    }
    for (int i = 0; i < COINS_MAX; i++) {
        const coin_t *c = &r->coins[i];
        if (c->active) {
            lv_obj_set_pos(c->obj, (int32_t)lroundf(c->x - r->dist), GROUND_Y - c->lift - COIN_PX);
        }
    }
    const uint32_t score = points(r);
    if (score != r->score_shown) {
        r->score_shown = score;
        lv_label_set_text_fmt(r->score, "%u", (unsigned)score);
    }
}

static void tick(lv_timer_t *t)
{
    runner_t *r = lv_timer_get_user_data(t);
    const uint32_t ms = LV_MIN(lv_tick_elaps(r->last_tick), MAX_STEP_MS);
    r->last_tick = lv_tick_get();
    if (r->paused) {
        return;
    }
    r->now += ms;
    step(r, ms);
    place(r);
}

static void start_running(runner_t *r)
{
    r->phase = RUNNING;
    r->speed = START_SPEED;
    r->start_dist = r->dist;
    r->next_spawn = r->dist + r->w + START_SPEED;
    lv_obj_set_hidden(r->hint, true);
}

static void touch_cb(lv_event_t *e)
{
    runner_t *r = lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p = {0, 0};
    if (indev) {
        lv_indev_get_point(indev, &p);
    }
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        r->holding = true;
        r->swiped = false;
        r->press = p;
        r->press_tick = lv_tick_get();
        if (r->paused) {
            break;
        }
        if (r->phase == READY) {
            start_running(r);
        } else if (r->phase == RUNNING && (airborne(r) || dashing(r))) {
            r->jump_wanted = true;
            r->jump_wanted_at = r->now;
        } else if (r->phase == RUNNING) {
            jump(r);
        }
        break;
    case LV_EVENT_PRESSING: {
        const int32_t dx = p.x - r->press.x;
        if (!r->paused && r->phase == RUNNING && !r->swiped && lv_tick_elaps(r->press_tick) <= SWIPE_MS &&
            dx >= SWIPE_PX && dx > 2 * LV_ABS(p.y - r->press.y)) {
            r->swiped = true;
            dash(r);
        }
        break;
    }
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        r->holding = false;
        if (r->vy > JUMP_CUT) {
            r->vy = JUMP_CUT;
        }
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

static void hint_create(runner_t *r)
{
    r->hint = box_create(r->band);
    lv_obj_set_size(r->hint, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r->hint, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(r->hint, LV_OPA_50, 0);
    lv_obj_set_style_radius(r->hint, 24, 0);
    lv_obj_set_style_pad_hor(r->hint, 22, 0);
    lv_obj_set_style_pad_ver(r->hint, 10, 0);
    lv_obj_set_flex_flow(r->hint, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(r->hint, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_label_set_text(label_create(r->hint, &lv_font_montserrat_24), "Tap to run");
    lv_label_set_text(label_create(r->hint, &lv_font_montserrat_14), "tap: jump, hold: higher\nswipe right: dash");
    lv_obj_align(r->hint, LV_ALIGN_TOP_MID, 0, 36);
}

/** Flat ground for a run without a scene. */
static void plain_create(runner_t *r)
{
    lv_obj_set_style_bg_color(r->band, lv_color_hex(0x9FD3F0), 0);
    lv_obj_set_style_bg_opa(r->band, LV_OPA_COVER, 0);
    lv_obj_t *ground = box_create(r->band);
    lv_obj_set_size(ground, r->w, BAND_H - GROUND_Y);
    lv_obj_set_pos(ground, 0, GROUND_Y);
    lv_obj_set_style_bg_color(ground, lv_color_hex(0x7A5639), 0);
    lv_obj_set_style_border_side(ground, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(ground, 10, 0);
    lv_obj_set_style_border_color(ground, lv_color_hex(0x68B25C), 0);
}

runner_t *runner_create(lv_obj_t *parent, pack_t *pack, const scene_t *scene, bool night, runner_over_cb_t on_over)
{
    runner_t *r = calloc(1, sizeof *r);
    if (!r) {
        return NULL;
    }
    r->pack = pack;
    r->on_over = on_over;
    r->w = lv_display_get_horizontal_resolution(lv_display_get_default());
    for (uint16_t i = 0; i < pack->anim_count; i++) {
        if (pack->anims[i].runner) {
            pack_acquire(pack, &pack->anims[i]);
        }
    }

    r->root = box_create(parent);
    lv_obj_set_size(r->root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(r->root, lv_color_black(), 0);
    lv_obj_set_clickable(r->root, true);
    lv_obj_set_gesture_bubble(r->root, false);
    lv_obj_add_event_cb(r->root, touch_cb, LV_EVENT_ALL, r);

    /* Only the band redraws while running. Children outside it are clipped. */
    r->band = box_create(r->root);
    lv_obj_set_style_bg_opa(r->band, LV_OPA_TRANSP, 0);
    lv_obj_set_size(r->band, r->w, BAND_H);
    lv_obj_set_pos(r->band, 0, BAND_TOP);
    if (scene) {
        r->view = scene_view_create(r->band, scene);
        const int32_t ground = scene_ground_y(scene);
        scene_view_set_camera(r->view, r->w / 2.0f, (float)(ground >= 0 ? ground : HOME_FEET_Y) - GROUND_Y + BAND_H / 2.0f, 1);
        scene_view_set_night(r->view, night);
    } else {
        plain_create(r);
    }
    for (int i = 0; i < COINS_MAX; i++) {
        lv_obj_t *coin = r->coins[i].obj = box_create(r->band);
        lv_obj_set_size(coin, COIN_PX, COIN_PX);
        lv_obj_set_style_radius(coin, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(coin, lv_color_hex(0xFFC45C), 0);
        lv_obj_set_style_border_width(coin, 3, 0);
        lv_obj_set_style_border_color(coin, lv_color_hex(0xC98A1E), 0);
        lv_obj_set_hidden(coin, true);
    }
    for (int i = 0; i < OBSTACLES_MAX; i++) {
        obstacle_t *ob = &r->obstacles[i];
        ob->obj = box_create(r->band);
        lv_obj_set_style_border_width(ob->obj, 4, 0);
        ob->seam = box_create(ob->obj);
        lv_obj_set_size(ob->seam, LV_PCT(100), 4);
        lv_obj_align(ob->seam, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_bg_color(ob->seam, lv_color_hex(KINDS[STACK].edge), 0);
        lv_obj_set_hidden(ob->obj, true);
    }
    r->player = player_create(r->band, pack);
    player_set_callbacks(r->player, NULL, sound_cb, NULL);
    player_set_view(r->player, 1, pack->faces_left);
    hint_create(r);

    r->score = label_create(r->root, &lv_font_montserrat_24);
    lv_obj_align(r->score, LV_ALIGN_TOP_MID, 0, 24);
    for (int i = 0; i < HEARTS; i++) {
        r->hearts[i] = box_create(r->root);
        lv_obj_set_size(r->hearts[i], 18, 18);
        lv_obj_set_style_radius(r->hearts[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_align(r->hearts[i], LV_ALIGN_TOP_MID, (i - 1) * 28, BAND_TOP + BAND_H + 16);
    }
    runner_restart(r);
    r->last_tick = lv_tick_get();
    r->timer = lv_timer_create(tick, TICK_MS, r);
    return r;
}

void runner_delete(runner_t *r)
{
    if (!r) {
        return;
    }
    lv_timer_delete(r->timer);
    player_delete(r->player);
    scene_view_delete(r->view);
    lv_obj_delete(r->root);
    for (uint16_t i = 0; i < r->pack->anim_count; i++) {
        if (r->pack->anims[i].runner) {
            pack_release(r->pack, &r->pack->anims[i]);
        }
    }
    free(r);
}

void runner_set_paused(runner_t *r, bool paused)
{
    r->paused = paused;
}

void runner_restart(runner_t *r)
{
    for (int i = 0; i < OBSTACLES_MAX; i++) {
        r->obstacles[i].active = false;
        lv_obj_set_hidden(r->obstacles[i].obj, true);
    }
    for (int i = 0; i < COINS_MAX; i++) {
        r->coins[i].active = false;
        lv_obj_set_hidden(r->coins[i].obj, true);
    }
    r->phase = READY;
    r->paused = false;
    r->over_reported = false;
    r->run_ms = 0;
    r->speed = READY_SPEED;
    r->height = 0.0f;
    r->vy = 0.0f;
    r->hearts_left = HEARTS;
    r->bonus = 0;
    r->jump_wanted = false;
    r->dash_until = r->dash_ready_at = r->hurt_until = r->safe_until = 0;
    r->now = 0;
    hearts_update(r);
    lv_obj_set_hidden(r->hint, false);
    lv_label_set_text(r->score, "0");
    r->score_shown = 0;
    show_state(r, "walk");
    place(r);
}

runner_result_t runner_result(const runner_t *r)
{
    return (runner_result_t){points(r), r->run_ms / 1000};
}
