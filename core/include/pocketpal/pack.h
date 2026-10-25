#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A compiled character pack. See docs/pack-format.md, "Compiled device format", and
 * docs/design.md, "Memory and loading", for how frames are kept in RAM. */

#define PACK_NAME_MAX 32
#define PACK_PATH_MAX 256

/** One frame, trimmed to its opaque area. An empty frame has img.header.w == 0. */
typedef struct {
    int16_t x;
    int16_t y;
    uint16_t duration_ms;
    lv_image_dsc_t img; /**< img.data is NULL while the frame is unloaded or compressed */
} pack_frame_t;

typedef struct {
    uint16_t frame;
    char name[PACK_NAME_MAX];
} pack_event_t;

typedef struct pack_anim pack_anim_t;

typedef struct {
    pack_anim_t *anim;
    uint16_t weight;
} pack_pick_t;

/** Opaque RAM bookkeeping of one animation, see frames.h. */
typedef struct {
    uint8_t *block;
    size_t bytes;
    uint32_t *offsets;
    uint32_t *lengths;
    bool compressed;
} pack_frames_data_t;

struct pack_anim {
    char name[PACK_NAME_MAX];
    uint16_t w;
    uint16_t h;
    uint16_t frame_count;
    pack_frame_t *frames;
    bool loop;
    bool interruptible;
    pack_anim_t *next;
    uint32_t random_min_ms;
    uint32_t random_max_ms;
    uint16_t pick_count;
    pack_pick_t *picks;
    uint16_t event_count;
    pack_event_t *events;
    int16_t anchor_x;
    int16_t anchor_y;
    int16_t hitbox[4];

    uint32_t ram_bytes;    /**< decoded size, from the manifest */
    uint32_t stored_bytes; /**< size in the file, so roughly the compressed size in RAM */
    bool loaded;
    bool resident;         /**< never evicted: idle and its random picks */
    bool runner;           /**< in the runner group, so the runner pins it while it runs */
    uint8_t pins;          /**< pack_acquire count, never evicted while above 0 */
    uint32_t last_used;
    pack_frames_data_t data;
};

typedef struct {
    char from[PACK_NAME_MAX];
    char to[PACK_NAME_MAX];
    pack_anim_t *via;
} pack_transition_t;

typedef struct {
    char slot[PACK_NAME_MAX];
    pack_anim_t *anim;
} pack_alias_t;

typedef struct {
    char input[PACK_NAME_MAX];
    char state[PACK_NAME_MAX]; /**< empty when the pack turned this input off */
} pack_reaction_t;

typedef enum {
    PACK_KEEP_AUTO,      /**< all if it fits, else on demand */
    PACK_KEEP_ALL,       /**< every animation loads when the pack opens */
    PACK_KEEP_ON_DEMAND, /**< animations load when needed and the least recently used ones leave */
} pack_keep_t;

typedef enum {
    PACK_FORM_AUTO,       /**< decoded if it fits, else compressed */
    PACK_FORM_DECODED,    /**< ready to draw, most RAM */
    PACK_FORM_COMPRESSED, /**< LZ4 in RAM, each frame decoded when shown */
} pack_form_t;

typedef struct {
    pack_keep_t keep;
    pack_form_t form;
    size_t budget; /**< bytes of RAM for this pack's frames */
} pack_options_t;

#define PACK_DEFAULT_BUDGET (4u * 1024 * 1024)
#define PACK_ZOOM_MAX 2

typedef struct {
    char id[PACK_NAME_MAX];
    char name[48];
    char dir[PACK_PATH_MAX];
    uint8_t scale;
    bool nearest;
    bool faces_left;        /**< the frames look left, so walking right needs mirroring */
    uint16_t anim_count;
    pack_anim_t *anims;
    uint16_t alias_count;
    pack_alias_t *aliases;
    uint16_t transition_count;
    pack_transition_t *transitions;
    uint16_t reaction_count;
    pack_reaction_t *reactions;
    pack_anim_t *idle;

    bool keep_all;          /**< the mode picked from the options and the pack's hint */
    bool compressed;
    bool upscale;           /**< pixel art: frames stay small and get scaled up when shown */
    size_t budget;
    size_t used;            /**< bytes of frames in RAM right now */
    size_t max_frame_bytes; /**< largest decoded frame */
    size_t scratch_bytes;   /**< what a pack_frame_image scratch buffer needs */
    uint8_t *decode_tmp;    /**< compressed frames decode here before they are scaled or mirrored */
} pack_t;

typedef struct {
    char type[16]; /**< "character" or "scene" */
    char name[48]; /**< display name */
    bool home;     /**< scenes: selectable on the home screen */
    bool runner;   /**< scenes: selectable in the runner */
} pack_info_t;

/** Reads only what a pack list needs from the manifest in `dir`. */
bool pack_peek(const char *dir, pack_info_t *info);

/**
 * Loads the character pack in `dir`. `options` may be NULL for auto with the default budget.
 * Returns NULL on any error and logs why.
 */
pack_t *pack_load(const char *dir, const pack_options_t *options);
void pack_free(pack_t *pack);

/** The animation for a state: the animation of that name, then an alias, then idle. Never NULL. */
pack_anim_t *pack_resolve(const pack_t *pack, const char *state);

/**
 * The animation to play between two states, or NULL. A rule's `from` matches the state or the
 * animation playing right now, so a rule from fall also applies after jump flowed into fall.
 */
pack_anim_t *pack_transition(const pack_t *pack, const char *from, const char *playing, const char *to);

/**
 * The pack's reaction to an input such as "tap". Returns false if the pack does not set one, so
 * the default applies. Otherwise `state` is the state to play, or NULL if the pack turned it off.
 */
bool pack_reaction(const pack_t *pack, const char *input, const char **state);

/**
 * Makes sure the frames of `anim` are in RAM and pins them until pack_release. Loads from storage
 * if needed, which can take a moment, and evicts the least recently used animations to stay in the
 * budget. Returns false if the frames cannot be loaded.
 */
bool pack_acquire(pack_t *pack, pack_anim_t *anim);
void pack_release(pack_t *pack, pack_anim_t *anim);

/**
 * The image of frame `i` of an acquired animation, scaled up by `zoom` (nearest neighbor) and mirrored
 * with `mirror`. With pack->upscale it is also scaled by pack->scale and ready to draw. Otherwise LVGL
 * still scales it by pack->scale. Frames that are compressed, scaled or mirrored are written to
 * `scratch` (pack->scratch_bytes) and described by `out`. NULL for an empty or damaged frame.
 */
const lv_image_dsc_t *pack_frame_image(const pack_t *pack, const pack_anim_t *anim, uint16_t i, int32_t zoom,
                                       bool mirror, uint8_t *scratch, lv_image_dsc_t *out);

#ifdef __cplusplus
}
#endif
