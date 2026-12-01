#include "pocketpal/player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frames.h"
#include "pocketpal/hal.h"

#define TICK_MS 5
#define MAX_LAG_MS 1000
#define PINS 4

struct player {
    pack_t *pack;
    lv_obj_t *img;
    lv_timer_t *timer;
    int32_t x;
    int32_t y;
    int32_t zoom;
    bool mirror;
    char state[PACK_NAME_MAX];
    char pending[PACK_NAME_MAX];
    pack_anim_t *anim;
    pack_anim_t *after;
    pack_anim_t *resume;
    uint16_t frame;
    uint32_t frame_start;
    uint32_t random_start;
    uint32_t random_delay;
    bool held;
    player_done_cb_t on_done;
    player_event_cb_t on_event;
    void *user;

    pack_anim_t *pinned[PINS];
    int pinned_count;
    /* Frames that are decoded, scaled or mirrored first go to one of two buffers, so the one on
     * screen stays intact. */
    uint8_t *scratch[2];
    lv_image_dsc_t decoded[2];
    int next_scratch;
};

static bool has(pack_anim_t *const *set, int n, const pack_anim_t *a)
{
    for (int i = 0; i < n; i++) {
        if (set[i] == a) {
            return true;
        }
    }
    return false;
}

/** Keeps the animations that may play next in RAM: the current one, what follows it, and what it returns to. */
static void pins_update(player_t *p)
{
    pack_anim_t *const candidates[PINS] = {p->anim, p->after, p->resume, p->anim ? p->anim->next : NULL};
    pack_anim_t *want[PINS];
    int n = 0;
    for (int i = 0; i < PINS; i++) {
        if (candidates[i] && !has(want, n, candidates[i])) {
            want[n++] = candidates[i];
        }
    }
    for (int i = 0; i < p->pinned_count; i++) {
        if (!has(want, n, p->pinned[i])) {
            pack_release(p->pack, p->pinned[i]);
        }
    }
    int kept = 0;
    for (int i = 0; i < n; i++) {
        if (has(p->pinned, p->pinned_count, want[i]) || pack_acquire(p->pack, want[i])) {
            want[kept++] = want[i];
        }
    }
    memcpy(p->pinned, want, kept * sizeof want[0]);
    p->pinned_count = kept;
}

/** The factor LVGL still scales by. Core scales by the zoom, and pixel art by the pack scale too. */
static int32_t lvgl_scale(const player_t *p)
{
    return p->pack->upscale ? 1 : p->pack->scale;
}

/** Left edge of a span [x, x + w) of frame pixels, relative to the anchor, after mirroring. */
static int32_t span_left(const player_t *p, int32_t x, int32_t w)
{
    return p->mirror ? p->anim->anchor_x - x - w : x - p->anim->anchor_x;
}

static void show(player_t *p)
{
    const pack_frame_t *f = &p->anim->frames[p->frame];
    uint8_t *scratch = p->scratch[p->next_scratch];
    const lv_image_dsc_t *img =
        pack_frame_image(p->pack, p->anim, p->frame, p->zoom, p->mirror, scratch, &p->decoded[p->next_scratch]);
    if (!img) {
        lv_obj_set_hidden(p->img, true);
        return;
    }
    if (img->data == scratch) {
        p->next_scratch ^= 1;
    }
    const int32_t s = p->pack->scale * p->zoom;
    lv_obj_set_hidden(p->img, false);
    frames_image_show(p->img, img, lvgl_scale(p));
    lv_obj_set_pos(p->img, p->x + span_left(p, f->x, f->img.header.w) * s, p->y + (f->y - p->anim->anchor_y) * s);
}

/** Fires the events of the current frame. Returns false if a callback switched animations. */
static bool fire_events(player_t *p)
{
    const pack_anim_t *anim = p->anim;
    for (uint16_t i = 0; i < anim->event_count && p->on_event; i++) {
        if (anim->events[i].frame == p->frame) {
            p->on_event(p, anim->events[i].name, p->user);
            if (p->anim != anim) {
                return false;
            }
        }
    }
    return true;
}

static void start(player_t *p, pack_anim_t *anim)
{
    p->anim = anim;
    pins_update(p);
    if (!p->anim->loaded) {
        p->anim = p->pack->idle;
        p->after = NULL;
        pins_update(p);
    }
    p->frame = 0;
    p->frame_start = lv_tick_get();
    p->held = false;
    p->random_delay = 0;
    if (p->anim->loop && p->anim->pick_count) {
        p->random_start = p->frame_start;
        p->random_delay = lv_rand(p->anim->random_min_ms, p->anim->random_max_ms);
    }
    show(p);
    if (p->on_event) {
        pack_anim_t *anim = p->anim;
        p->on_event(p, anim->name, p->user);
        if (p->anim != anim) {
            return;
        }
    }
    fire_events(p);
}

static pack_anim_t *random_pick(const pack_anim_t *a)
{
    uint32_t total = 0;
    for (uint16_t i = 0; i < a->pick_count; i++) {
        total += a->picks[i].weight;
    }
    uint32_t r = lv_rand(0, total - 1);
    for (uint16_t i = 0; i < a->pick_count; i++) {
        if (r < a->picks[i].weight) {
            return a->picks[i].anim;
        }
        r -= a->picks[i].weight;
    }
    return a->picks[0].anim;
}

/** The last frame of the current animation ran out. */
static void cycle_end(player_t *p)
{
    pack_anim_t *anim = p->anim;
    if (p->pending[0]) {
        char state[PACK_NAME_MAX];
        memcpy(state, p->pending, sizeof state);
        p->pending[0] = 0;
        p->held = true;
        player_set_state(p, state);
        return;
    }
    if (anim->loop) {
        if (p->random_delay && lv_tick_elaps(p->random_start) >= p->random_delay) {
            p->resume = anim;
            start(p, random_pick(anim));
            return;
        }
        p->frame = 0;
        show(p);
        fire_events(p);
        return;
    }

    pack_anim_t *next = anim->next;
    if (p->after) {
        next = p->after;
        p->after = NULL;
    } else if (p->resume) {
        next = p->resume;
        p->resume = NULL;
    }
    if (next) {
        start(p, next);
        return;
    }
    p->held = true;
    if (p->on_done) {
        p->on_done(p, p->state, p->user);
    }
}

static void tick(lv_timer_t *timer)
{
    player_t *p = lv_timer_get_user_data(timer);
    if (p->held) {
        return;
    }
    if (lv_tick_elaps(p->frame_start) > MAX_LAG_MS) {
        p->frame_start = lv_tick_get();
    }
    const pack_anim_t *anim = p->anim;
    const uint16_t shown = p->frame;
    while (lv_tick_elaps(p->frame_start) >= anim->frames[p->frame].duration_ms) {
        p->frame_start += anim->frames[p->frame].duration_ms;
        if (p->frame + 1 >= anim->frame_count) {
            cycle_end(p);
            return;
        }
        p->frame++;
        if (!fire_events(p)) {
            return;
        }
    }
    if (p->frame != shown) {
        show(p);
    }
}

player_t *player_create(lv_obj_t *parent, pack_t *pack)
{
    player_t *p = calloc(1, sizeof *p);
    if (!p) {
        return NULL;
    }
    p->pack = pack;
    p->scratch[0] = hal_bulk_alloc(pack->scratch_bytes);
    p->scratch[1] = hal_bulk_alloc(pack->scratch_bytes);
    p->zoom = 1;
    p->img = frames_image_create(parent, lvgl_scale(p), pack->nearest);
    snprintf(p->state, sizeof p->state, "idle");
    p->timer = lv_timer_create(tick, TICK_MS, p);
    start(p, pack->idle);
    return p;
}

void player_delete(player_t *p)
{
    if (!p) {
        return;
    }
    for (int i = 0; i < p->pinned_count; i++) {
        pack_release(p->pack, p->pinned[i]);
    }
    lv_timer_delete(p->timer);
    lv_obj_delete(p->img);
    hal_bulk_free(p->scratch[0]);
    hal_bulk_free(p->scratch[1]);
    free(p);
}

void player_set_pos(player_t *p, int32_t x, int32_t y)
{
    if (p->x != x || p->y != y) {
        p->x = x;
        p->y = y;
        show(p);
    }
}

void player_set_view(player_t *p, int32_t zoom, bool mirror)
{
    zoom = LV_CLAMP(1, zoom, PACK_ZOOM_MAX);
    if (p->zoom != zoom || p->mirror != mirror) {
        p->zoom = zoom;
        p->mirror = mirror;
        lv_image_set_scale(p->img, LV_SCALE_NONE * lvgl_scale(p));
        show(p);
    }
}

void player_get_hitbox(const player_t *p, lv_area_t *area)
{
    const pack_anim_t *a = p->anim;
    const int32_t s = p->pack->scale * p->zoom;
    area->x1 = p->x + span_left(p, a->hitbox[0], a->hitbox[2]) * s;
    area->y1 = p->y + (a->hitbox[1] - a->anchor_y) * s;
    area->x2 = area->x1 + a->hitbox[2] * s - 1;
    area->y2 = area->y1 + a->hitbox[3] * s - 1;
}

bool player_hit(const player_t *p, int32_t x, int32_t y)
{
    lv_area_t a;
    player_get_hitbox(p, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

void player_set_paused(player_t *p, bool paused)
{
    if (paused) {
        lv_timer_pause(p->timer);
    } else {
        p->frame_start = lv_tick_get();
        lv_timer_resume(p->timer);
    }
}

void player_set_opa(player_t *p, lv_opa_t opa)
{
    if (lv_obj_get_style_opa(p->img, 0) != opa) {
        lv_obj_set_style_opa(p->img, opa, 0);
    }
}

void player_set_state(player_t *p, const char *state)
{
    if (!p->held && !p->anim->interruptible) {
        snprintf(p->pending, sizeof p->pending, "%s", state);
        return;
    }
    const bool same = strcmp(p->state, state) == 0;
    pack_anim_t *target = pack_resolve(p->pack, state);
    if (same && !p->held && target->loop) {
        return;
    }
    pack_anim_t *via = same ? NULL : pack_transition(p->pack, p->state, p->anim->name, state);
    snprintf(p->state, sizeof p->state, "%s", state);
    p->pending[0] = 0;
    p->resume = NULL;
    p->after = via ? target : NULL;
    start(p, via ? via : target);
}

const char *player_get_state(const player_t *p)
{
    return p->state;
}

void player_set_callbacks(player_t *p, player_done_cb_t on_done, player_event_cb_t on_event, void *user)
{
    p->on_done = on_done;
    p->on_event = on_event;
    p->user = user;
}
