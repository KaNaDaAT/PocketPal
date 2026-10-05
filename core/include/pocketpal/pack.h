#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A compiled character pack in RAM. See docs/pack-format.md, "Compiled device format". */

#define PACK_NAME_MAX 32

/** One frame, trimmed to its opaque area. An empty frame has img.header.w == 0. */
typedef struct {
    int16_t x;
    int16_t y;
    uint16_t duration_ms;
    lv_image_dsc_t img;
} pack_frame_t;

typedef struct {
    uint16_t frame;
    char name[PACK_NAME_MAX];
} pack_event_t;

typedef struct pack_anim pack_anim_t;

typedef struct {
    const pack_anim_t *anim;
    uint16_t weight;
} pack_pick_t;

struct pack_anim {
    char name[PACK_NAME_MAX];
    uint16_t w;
    uint16_t h;
    uint16_t frame_count;
    pack_frame_t *frames;
    bool loop;
    bool interruptible;
    const pack_anim_t *next;
    uint32_t random_min_ms;
    uint32_t random_max_ms;
    uint16_t pick_count;
    pack_pick_t *picks;
    uint16_t event_count;
    pack_event_t *events;
    int16_t anchor_x;
    int16_t anchor_y;
    int16_t hitbox[4];
    void *pixels;
};

typedef struct {
    char from[PACK_NAME_MAX];
    char to[PACK_NAME_MAX];
    const pack_anim_t *via;
} pack_transition_t;

typedef struct {
    char slot[PACK_NAME_MAX];
    const pack_anim_t *anim;
} pack_alias_t;

typedef struct {
    char id[PACK_NAME_MAX];
    char name[48];
    uint8_t scale;
    bool nearest;
    uint16_t anim_count;
    pack_anim_t *anims;
    uint16_t alias_count;
    pack_alias_t *aliases;
    uint16_t transition_count;
    pack_transition_t *transitions;
    const pack_anim_t *idle;
} pack_t;

/** Loads the pack in `dir` (the folder with manifest.json). Returns NULL on any error and logs why. */
pack_t *pack_load(const char *dir);
void pack_free(pack_t *pack);

/** The animation for a state: the animation of that name, then an alias, then idle. Never NULL. */
const pack_anim_t *pack_resolve(const pack_t *pack, const char *state);

/**
 * The animation to play between two states, or NULL. A rule's `from` matches the state or the
 * animation playing right now, so a rule from fall also applies after jump flowed into fall.
 */
const pack_anim_t *pack_transition(const pack_t *pack, const char *from, const char *playing, const char *to);

#ifdef __cplusplus
}
#endif
