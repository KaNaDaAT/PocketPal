#pragma once

#include "lvgl.h"
#include "pocketpal/pack.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Plays a character pack on screen. The logic sets states, the player picks the animations:
 * transitions, next, random picks and the end of one-shots all follow docs/pack-format.md. */

typedef struct player player_t;

/** A non-looping animation of `state` ended and nothing follows. The last frame stays up. */
typedef void (*player_done_cb_t)(player_t *player, const char *state, void *user);
/** A frame with an event (for example "step") came up. */
typedef void (*player_event_cb_t)(player_t *player, const char *event, void *user);

/** Starts in the idle state. The pack must outlive the player. */
player_t *player_create(lv_obj_t *parent, const pack_t *pack);
void player_delete(player_t *player);

/** Screen point where the animation's anchor (the feet) sits. */
void player_set_pos(player_t *player, int32_t x, int32_t y);

/**
 * Switches to a state. Setting the current state again restarts it, unless it loops. While a
 * non-interruptible animation plays, the newest request waits until it ends.
 */
void player_set_state(player_t *player, const char *state);
const char *player_get_state(const player_t *player);

void player_set_callbacks(player_t *player, player_done_cb_t on_done, player_event_cb_t on_event, void *user);

#ifdef __cplusplus
}
#endif
