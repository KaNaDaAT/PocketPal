#include "pocketpal/player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS 5
#define MAX_LAG_MS 1000

struct player {
    const pack_t *pack;
    lv_obj_t *img;
    lv_timer_t *timer;
    int32_t x;
    int32_t y;
    char state[PACK_NAME_MAX];
    char pending[PACK_NAME_MAX];
    const pack_anim_t *anim;
    const pack_anim_t *after;
    const pack_anim_t *resume;
    uint16_t frame;
    uint32_t frame_start;
    uint32_t random_start;
    uint32_t random_delay;
    bool held;
    player_done_cb_t on_done;
    player_event_cb_t on_event;
    void *user;
};

static void show(player_t *p)
{
    const pack_frame_t *f = &p->anim->frames[p->frame];
    if (!f->img.header.w) {
        lv_obj_set_hidden(p->img, true);
        return;
    }
    const int32_t s = p->pack->scale;
    lv_obj_set_hidden(p->img, false);
    lv_image_set_src(p->img, &f->img);
    lv_obj_set_pos(p->img, p->x + (f->x - p->anim->anchor_x) * s, p->y + (f->y - p->anim->anchor_y) * s);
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

static void start(player_t *p, const pack_anim_t *anim)
{
    p->anim = anim;
    p->frame = 0;
    p->frame_start = lv_tick_get();
    p->held = false;
    p->random_delay = 0;
    if (anim->loop && anim->pick_count) {
        p->random_start = p->frame_start;
        p->random_delay = lv_rand(anim->random_min_ms, anim->random_max_ms);
    }
    show(p);
    fire_events(p);
}

static const pack_anim_t *random_pick(const pack_anim_t *a)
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
    const pack_anim_t *anim = p->anim;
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

    const pack_anim_t *next = anim->next;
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

player_t *player_create(lv_obj_t *parent, const pack_t *pack)
{
    player_t *p = calloc(1, sizeof *p);
    if (!p) {
        return NULL;
    }
    p->pack = pack;
    p->img = lv_image_create(parent);
    lv_obj_set_clickable(p->img, false);
    lv_image_set_pivot(p->img, 0, 0);
    lv_image_set_scale(p->img, LV_SCALE_NONE * pack->scale);
    lv_image_set_antialias(p->img, !pack->nearest);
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
    lv_timer_delete(p->timer);
    lv_obj_delete(p->img);
    free(p);
}

void player_set_pos(player_t *p, int32_t x, int32_t y)
{
    p->x = x;
    p->y = y;
    show(p);
}

void player_set_state(player_t *p, const char *state)
{
    if (!p->held && !p->anim->interruptible) {
        snprintf(p->pending, sizeof p->pending, "%s", state);
        return;
    }
    const bool same = strcmp(p->state, state) == 0;
    const pack_anim_t *target = pack_resolve(p->pack, state);
    if (same && !p->held && target->loop) {
        return;
    }
    const pack_anim_t *via = same ? NULL : pack_transition(p->pack, p->state, p->anim->name, state);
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
