#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "pocketpal/pack.h"
#include "pocketpal/scene.h"

/* The jump and run: the pet runs to the right in a band through the middle of the screen. Tap to
 * jump (hold for higher), swipe right to dash through crates. See docs/design.md, "Runner". */

typedef struct runner runner_t;

typedef struct {
    uint32_t score;
    uint32_t seconds; /**< time spent running, without pauses */
} runner_result_t;

/** The pet ran out of hearts. The runner stays on screen until it is deleted or restarted. */
typedef void (*runner_over_cb_t)(runner_t *runner);

/**
 * Covers `parent` with the runner and waits for the first tap. Pins the pack's runner animations
 * until runner_delete, so a jump never waits on storage. `scene` may be NULL for plain ground.
 * Pack and scene must outlive the runner.
 */
runner_t *runner_create(lv_obj_t *parent, pack_t *pack, const scene_t *scene, bool night, runner_over_cb_t on_over);
void runner_delete(runner_t *runner);

/** Freezes the world and ignores touch while paused. */
void runner_set_paused(runner_t *runner, bool paused);

/** Back to the start, waiting for the first tap. */
void runner_restart(runner_t *runner);

runner_result_t runner_result(const runner_t *runner);
