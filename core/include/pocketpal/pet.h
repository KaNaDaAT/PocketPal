#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The pet's needs and how time and care change them. Plain C without LVGL. */

typedef struct {
    float hunger;             /**< 0 full, 100 starving */
    float energy;             /**< 0 exhausted, 100 rested */
    float mood;               /**< 0 miserable, 100 happy */
    bool asleep;
    int64_t stay_awake_until; /**< unix time. Set when woken, so it does not fall right back asleep */
} pet_t;

typedef enum {
    PET_NONE,
    PET_STROKE,
    PET_POKE,
    PET_SHAKE,
    PET_NOISE,
    PET_WAKE,
} pet_action_t;

void pet_init(pet_t *pet);

/**
 * Lets `seconds` pass, ending at unix time `now`. Gaps are walked in steps of at most an hour so a
 * night spent switched off still counts as night. Gaps longer than a week count as a week.
 */
void pet_advance(pet_t *pet, int64_t now, int64_t seconds);

void pet_act(pet_t *pet, pet_action_t action, int64_t now);

/**
 * Feeds the pet: `hunger` and `mood` are added (hunger is usually negative). A pet that is already
 * full refuses, loses a little mood, and the function returns false.
 */
bool pet_feed(pet_t *pet, float hunger, float mood);

/** False when the pet is too exhausted to play. */
bool pet_can_play(const pet_t *pet);

/** A game that lasted `seconds`: mood goes up by at most 15, energy goes down by 8 a minute. */
void pet_play(pet_t *pet, int64_t seconds);

/**
 * The looping state that fits the needs right now: sleep, hungry, tired, sad or idle. The pet
 * sleeps at night and when exhausted, and wakes during the day once its energy is back.
 */
const char *pet_base_state(const pet_t *pet);

/** True between 22:00 and 07:00 local time. Always false while the clock is unset (before 2025). */
bool pet_is_night(int64_t now);

#ifdef __cplusplus
}
#endif
