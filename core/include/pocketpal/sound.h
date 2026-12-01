#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sound effects and music from packs, mixed in software. A pack maps triggers to WAV files:
 * animation names (played when the animation starts), event names (played on that frame) and
 * game triggers such as "coin". Triggers starting with "music" loop as music. Compiled sounds are
 * 16-bit mono WAV at SOUND_RATE. See docs/pack-format.md, "Sounds". */

#define SOUND_RATE 16000
#define SOUND_VOLUME_DEFAULT 50

typedef struct sound_bank sound_bank_t;

/** Starts output through the HAL. Without audio hardware everything below still works, silently. */
void sound_init(void);

/** Loads the sounds of the compiled pack in `dir`. NULL if it has none. Effects are read into RAM. */
sound_bank_t *sound_bank_load(const char *dir);
void sound_bank_free(sound_bank_t *bank);

/** Where triggers are looked up: the pet's pack first, then the scene's. Either may be NULL. */
void sound_set_banks(sound_bank_t *pet, sound_bank_t *scene);

/** Plays the effect for a trigger. False if neither bank has one. */
bool sound_play(const char *trigger);

/** Loops the music for a trigger, or stops music with NULL. The same music keeps playing on. */
void sound_music(const char *trigger);

void sound_set_volume(int percent);
int sound_volume(void);
void sound_set_music_on(bool on);
bool sound_music_on(void);

/** Fills `out` with `frames` samples. The platform calls it from its audio thread. */
void sound_mix(int16_t *out, size_t frames);

#ifdef __cplusplus
}
#endif
