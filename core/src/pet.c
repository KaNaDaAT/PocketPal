#include "pocketpal/pet.h"

#include <time.h>

#define HOUR 3600
#define MAX_GAP (7 * 24 * HOUR)
#define NIGHT_START 22
#define NIGHT_END 7
#define CLOCK_SET_AFTER 1735689600 /* 2025-01-01. Earlier means the board has not set its clock */

/* Change per hour. Awake, a fed and rested pet lasts about half a day before it needs care. */
#define HUNGER_AWAKE 6.0f
#define HUNGER_ASLEEP 3.0f
#define ENERGY_AWAKE (-5.0f)
#define ENERGY_ASLEEP 15.0f
#define MOOD_AWAKE (-2.0f)
#define MOOD_NEEDY (-4.0f)

#define HUNGRY_AT 70.0f
#define TIRED_AT 25.0f
#define SAD_AT 25.0f
#define EXHAUSTED_AT 10.0f
#define FULL_AT 10.0f
#define MORNING_ENERGY 60.0f
#define PLAY_MOOD 3.0f
#define PLAY_MOOD_PER_MIN 6.0f
#define PLAY_MOOD_MAX 15.0f
#define PLAY_ENERGY_PER_MIN 8.0f
#define WOKEN_AWAKE_S (15 * 60)

static float clamp(float v)
{
    return v < 0.0f ? 0.0f : v > 100.0f ? 100.0f : v;
}

bool pet_is_night(int64_t now)
{
    if (now < CLOCK_SET_AFTER) {
        return false;
    }
    const time_t t = (time_t)now;
    const struct tm *local = localtime(&t);
    return local && (local->tm_hour >= NIGHT_START || local->tm_hour < NIGHT_END);
}

/** Sleeps at night or when exhausted, and wakes during the day once rested. */
static void sleep_update(pet_t *pet, int64_t now)
{
    const bool night = pet_is_night(now);
    if (pet->asleep) {
        if (!night && pet->energy >= MORNING_ENERGY) {
            pet->asleep = false;
        }
    } else if (now >= pet->stay_awake_until && (night || pet->energy <= EXHAUSTED_AT)) {
        pet->asleep = true;
    }
}

void pet_init(pet_t *pet)
{
    *pet = (pet_t){.hunger = 30.0f, .energy = 80.0f, .mood = 70.0f};
}

void pet_advance(pet_t *pet, int64_t now, int64_t seconds)
{
    if (seconds > MAX_GAP) {
        seconds = MAX_GAP;
    }
    while (seconds > 0) {
        const int64_t step = seconds < HOUR ? seconds : HOUR;
        seconds -= step;
        const float h = (float)step / HOUR;
        if (pet->asleep) {
            pet->hunger = clamp(pet->hunger + HUNGER_ASLEEP * h);
            pet->energy = clamp(pet->energy + ENERGY_ASLEEP * h);
        } else {
            const bool needy = pet->hunger >= HUNGRY_AT || pet->energy <= EXHAUSTED_AT;
            pet->hunger = clamp(pet->hunger + HUNGER_AWAKE * h);
            pet->energy = clamp(pet->energy + ENERGY_AWAKE * h);
            pet->mood = clamp(pet->mood + (MOOD_AWAKE + (needy ? MOOD_NEEDY : 0.0f)) * h);
        }
        sleep_update(pet, now - seconds);
    }
}

void pet_act(pet_t *pet, pet_action_t action, int64_t now)
{
    switch (action) {
    case PET_STROKE:
        pet->mood = clamp(pet->mood + 6.0f);
        break;
    case PET_POKE:
        pet->mood = clamp(pet->mood + 1.0f);
        break;
    case PET_SHAKE:
        pet->mood = clamp(pet->mood - 3.0f);
        break;
    case PET_NOISE:
        pet->mood = clamp(pet->mood - 1.0f);
        break;
    case PET_WAKE:
        if (pet->asleep) {
            pet->asleep = false;
            pet->stay_awake_until = now + WOKEN_AWAKE_S;
            pet->mood = clamp(pet->mood - 5.0f);
        }
        break;
    case PET_NONE:
        break;
    }
}

bool pet_feed(pet_t *pet, float hunger, float mood)
{
    if (pet->hunger <= FULL_AT) {
        pet->mood = clamp(pet->mood - 2.0f);
        return false;
    }
    pet->hunger = clamp(pet->hunger + hunger);
    pet->mood = clamp(pet->mood + mood);
    return true;
}

bool pet_can_play(const pet_t *pet)
{
    return pet->energy > EXHAUSTED_AT;
}

void pet_play(pet_t *pet, int64_t seconds)
{
    const float minutes = (float)seconds / 60.0f;
    const float mood = PLAY_MOOD + PLAY_MOOD_PER_MIN * minutes;
    pet->mood = clamp(pet->mood + (mood < PLAY_MOOD_MAX ? mood : PLAY_MOOD_MAX));
    pet->energy = clamp(pet->energy - PLAY_ENERGY_PER_MIN * minutes);
}

const char *pet_base_state(const pet_t *pet)
{
    if (pet->asleep) {
        return "sleep";
    }
    if (pet->hunger >= HUNGRY_AT) {
        return "hungry";
    }
    if (pet->energy <= TIRED_AT) {
        return "tired";
    }
    if (pet->mood <= SAD_AT) {
        return "sad";
    }
    return "idle";
}
