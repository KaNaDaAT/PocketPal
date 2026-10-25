#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "pocketpal/pack.h"

/* Sky Hop: the pet bounces up from platform to platform, steered by tilting the board (or by
 * holding a finger left or right of the middle). See docs/design.md, "Sky Hop". */

typedef struct hop hop_t;

typedef struct {
    uint32_t score;
    uint32_t seconds; /**< time spent playing, without pauses */
} hop_result_t;

/** The pet fell off the bottom. The game stays on screen until it is deleted or restarted. */
typedef void (*hop_over_cb_t)(hop_t *hop);

/**
 * Covers `parent` with the game and waits for the first tap. Pins the pack's runner animations
 * (jump and fall) until hop_delete. The pack must outlive the game.
 */
hop_t *hop_create(lv_obj_t *parent, pack_t *pack, bool night, hop_over_cb_t on_over);
void hop_delete(hop_t *hop);

/** Freezes the game and ignores touch while paused. */
void hop_set_paused(hop_t *hop, bool paused);

/** Back to the start, waiting for the first tap. */
void hop_restart(hop_t *hop);

hop_result_t hop_result(const hop_t *hop);
