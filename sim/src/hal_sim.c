#include "hal_sim.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#include "pocketpal/hal.h"
#include "pocketpal/sound.h"

#define KEY_TILT_G 0.4f

static char save_dir[512];
static float tilt_override;
static bool tilt_set;
static SDL_AudioDeviceID audio;
static bool muted;
static int volume = 100;

void hal_sim_init(const char *storage_dir)
{
    snprintf(save_dir, sizeof save_dir, "%s", storage_dir);
}

void *hal_bulk_alloc(size_t size)
{
    return malloc(size);
}

void hal_bulk_free(void *ptr)
{
    free(ptr);
}

static bool save_path(char *path, size_t cap, const char *key)
{
    return snprintf(path, cap, "%s/save_%s.bin", save_dir, key) < (int)cap;
}

bool hal_save(const char *key, const void *data, size_t len)
{
    char path[600];
    FILE *f = save_path(path, sizeof path, key) ? fopen(path, "wb") : NULL;
    if (!f) {
        return false;
    }
    const bool ok = fwrite(data, 1, len, f) == len;
    return fclose(f) == 0 && ok;
}

size_t hal_load(const char *key, void *data, size_t cap)
{
    char path[600];
    FILE *f = save_path(path, sizeof path, key) ? fopen(path, "rb") : NULL;
    if (!f) {
        return 0;
    }
    const size_t len = fread(data, 1, cap, f);
    const bool fits = fgetc(f) == EOF;
    fclose(f);
    return fits ? len : 0;
}

void hal_screen_set(bool on)
{
    (void)on;
}

void hal_sim_mute(void)
{
    muted = true;
}

static void audio_cb(void *user, Uint8 *stream, int len)
{
    (void)user;
    int16_t *out = (int16_t *)stream;
    const size_t frames = (size_t)len / 2;
    sound_mix(out, frames);
    for (size_t i = 0; i < frames; i++) {
        out[i] = (int16_t)(out[i] * volume / 100);
    }
}

bool hal_audio_start(uint32_t rate)
{
    if (muted || SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        return false;
    }
    SDL_AudioSpec want = {.freq = (int)rate, .format = AUDIO_S16SYS, .channels = 1, .samples = 512, .callback = audio_cb};
    audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (!audio) {
        fprintf(stderr, "no audio: %s\n", SDL_GetError());
        return false;
    }
    SDL_PauseAudioDevice(audio, 0);
    return true;
}

void hal_audio_lock(void)
{
    if (audio) {
        SDL_LockAudioDevice(audio);
    }
}

void hal_audio_unlock(void)
{
    if (audio) {
        SDL_UnlockAudioDevice(audio);
    }
}

void hal_audio_volume(int percent)
{
    volume = percent;
}

void hal_sim_set_tilt(float x)
{
    tilt_override = x;
    tilt_set = x != 0.0f;
}

/** A or Left tilts left, D or Right tilts right, unless a script set a tilt. */
bool hal_tilt(float *x)
{
    if (tilt_set) {
        *x = tilt_override;
        return true;
    }
    const Uint8 *keys = SDL_GetKeyboardState(NULL);
    const bool left = keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT];
    const bool right = keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT];
    *x = (right ? KEY_TILT_G : 0.0f) - (left ? KEY_TILT_G : 0.0f);
    return true;
}

bool hal_sync_start(hal_sync_t *info)
{
    (void)info;
    return false;
}

void hal_sync_stop(void)
{
}
