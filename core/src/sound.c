#include "pocketpal/sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frames.h"
#include "lvgl.h"
#include "manifest.h"
#include "pocketpal/hal.h"
#include "pocketpal/pack.h"

#define TRIGGERS_MAX 64
#define FILES_MAX 32
#define VOICES 4
#define EFFECT_MAX_BYTES (2u * 1024 * 1024)
#define MIX_CHUNK 256
#define MUSIC_GAIN 160 /* of 256, so music sits under the effects */

typedef struct {
    char name[PACK_NAME_MAX];
    bool music;
    uint8_t *data;       /**< effects: the whole file, read at load */
    const int16_t *pcm;  /**< effects: samples inside data */
    uint32_t frames;
} sound_file_t;

typedef struct {
    char trigger[PACK_NAME_MAX];
    sound_file_t *file;
} sound_trigger_t;

struct sound_bank {
    char dir[PACK_PATH_MAX];
    sound_file_t files[FILES_MAX];
    int file_count;
    sound_trigger_t triggers[TRIGGERS_MAX];
    int trigger_count;
};

typedef struct {
    const sound_bank_t *bank;
    const int16_t *pcm;
    uint32_t frames;
    uint32_t pos;
} voice_t;

/* Shared with the audio thread: everything below `lock` is read by sound_mix. */
static struct {
    voice_t voices[VOICES];
    FILE *music;
    const sound_bank_t *music_bank;
    const sound_file_t *music_file;
    long music_start;
    uint32_t music_frames;
    uint32_t music_pos;
    int16_t stream[MIX_CHUNK];
} mix;

static struct {
    sound_bank_t *pet;
    sound_bank_t *scene;
    int volume;
    bool music_on;
    char music_trigger[PACK_NAME_MAX];
} state = {.volume = SOUND_VOLUME_DEFAULT, .music_on = true};

static uint32_t le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/**
 * Finds the samples of a 16-bit mono WAV at SOUND_RATE in the first `len` bytes of a file. `data`
 * gets their offset and `size` their byte count. Other formats are refused, the PC tool converts.
 */
static bool wav_parse(const uint8_t *buf, size_t len, size_t *data, uint32_t *size)
{
    if (len < 12 || memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool format_ok = false;
    for (size_t off = 12; off + 8 <= len;) {
        const uint32_t chunk = le32(buf + off + 4);
        if (memcmp(buf + off, "fmt ", 4) == 0 && off + 8 + 16 <= len) {
            const uint8_t *f = buf + off + 8;
            format_ok = (f[0] | f[1] << 8) == 1 && (f[2] | f[3] << 8) == 1 && le32(f + 4) == SOUND_RATE &&
                        (f[14] | f[15] << 8) == 16;
        } else if (memcmp(buf + off, "data", 4) == 0) {
            *data = off + 8;
            *size = chunk;
            return format_ok;
        }
        off += 8 + chunk + (chunk & 1);
    }
    return false;
}

static sound_file_t *file_add(sound_bank_t *b, const char *name)
{
    for (int i = 0; i < b->file_count; i++) {
        if (strcmp(b->files[i].name, name) == 0) {
            return &b->files[i];
        }
    }
    if (b->file_count == FILES_MAX) {
        return NULL;
    }
    sound_file_t *f = &b->files[b->file_count++];
    snprintf(f->name, sizeof f->name, "%s", name);
    return f;
}

static bool file_path(const sound_bank_t *b, const sound_file_t *f, char *path, size_t cap)
{
    return snprintf(path, cap, "%s/snd/%s.wav", b->dir, f->name) < (int)cap;
}

static bool effect_load(const sound_bank_t *b, sound_file_t *f)
{
    char path[PACK_PATH_MAX + PACK_NAME_MAX + 16];
    size_t len, data;
    uint32_t size;
    if (!file_path(b, f, path, sizeof path) || !(f->data = frames_read_file(path, EFFECT_MAX_BYTES, &len))) {
        return false;
    }
    if (!wav_parse(f->data, len, &data, &size) || data + size > len) {
        LV_LOG_WARN("sound: %s is not 16-bit mono %u Hz", path, SOUND_RATE);
        free(f->data);
        f->data = NULL;
        return false;
    }
    f->pcm = (const int16_t *)(f->data + data);
    f->frames = size / 2;
    return true;
}

sound_bank_t *sound_bank_load(const char *dir)
{
    cJSON *root = manifest_read(dir);
    const cJSON *sounds = manifest_field(root, "sounds");
    sound_bank_t *b = cJSON_IsObject(sounds) && cJSON_GetArraySize(sounds) ? calloc(1, sizeof *b) : NULL;
    if (!b) {
        cJSON_Delete(root);
        return NULL;
    }
    snprintf(b->dir, sizeof b->dir, "%s", dir);
    const cJSON *item;
    cJSON_ArrayForEach(item, sounds) {
        char trigger[PACK_NAME_MAX], name[PACK_NAME_MAX];
        if (b->trigger_count == TRIGGERS_MAX || !manifest_name_copy(trigger, sizeof trigger, item->string) ||
            !manifest_name(name, sizeof name, item)) {
            continue;
        }
        sound_file_t *f = file_add(b, name);
        if (f) {
            f->music |= strncmp(trigger, "music", 5) == 0;
            b->triggers[b->trigger_count++] = (sound_trigger_t){.file = f};
            snprintf(b->triggers[b->trigger_count - 1].trigger, PACK_NAME_MAX, "%s", trigger);
        }
    }
    cJSON_Delete(root);
    for (int i = 0; i < b->file_count; i++) {
        if (!b->files[i].music) {
            effect_load(b, &b->files[i]);
        }
    }
    return b;
}

static void music_close(void)
{
    if (mix.music) {
        fclose(mix.music);
    }
    mix.music = NULL;
    mix.music_bank = NULL;
    mix.music_file = NULL;
}

void sound_bank_free(sound_bank_t *b)
{
    if (!b) {
        return;
    }
    hal_audio_lock();
    for (int i = 0; i < VOICES; i++) {
        if (mix.voices[i].bank == b) {
            mix.voices[i].pcm = NULL;
        }
    }
    if (mix.music_bank == b) {
        music_close();
        state.music_trigger[0] = 0;
    }
    hal_audio_unlock();
    if (state.pet == b) {
        state.pet = NULL;
    }
    if (state.scene == b) {
        state.scene = NULL;
    }
    for (int i = 0; i < b->file_count; i++) {
        free(b->files[i].data);
    }
    free(b);
}

void sound_set_banks(sound_bank_t *pet, sound_bank_t *scene)
{
    state.pet = pet;
    state.scene = scene;
}

static sound_file_t *lookup(const char *trigger, const sound_bank_t **bank)
{
    const sound_bank_t *order[] = {state.pet, state.scene};
    for (int i = 0; i < 2; i++) {
        for (int t = 0; order[i] && t < order[i]->trigger_count; t++) {
            if (strcmp(order[i]->triggers[t].trigger, trigger) == 0) {
                *bank = order[i];
                return order[i]->triggers[t].file;
            }
        }
    }
    return NULL;
}

bool sound_play(const char *trigger)
{
    const sound_bank_t *bank;
    const sound_file_t *f = trigger ? lookup(trigger, &bank) : NULL;
    if (!f || f->music || !f->pcm || !state.volume) {
        return f != NULL;
    }
    hal_audio_lock();
    /* A free voice, or else the one closest to its end. */
    voice_t *v = &mix.voices[0];
    for (int i = 0; i < VOICES; i++) {
        voice_t *c = &mix.voices[i];
        if (!c->pcm) {
            v = c;
            break;
        }
        if (c->frames - c->pos < v->frames - v->pos) {
            v = c;
        }
    }
    *v = (voice_t){bank, f->pcm, f->frames, 0};
    hal_audio_unlock();
    return true;
}

void sound_music(const char *trigger)
{
    const sound_bank_t *bank = NULL;
    const sound_file_t *f = trigger && state.music_on ? lookup(trigger, &bank) : NULL;
    if (f && !f->music) {
        f = NULL;
    }
    hal_audio_lock();
    const bool same = f && mix.music && mix.music_file == f && mix.music_bank == bank;
    hal_audio_unlock();
    if (same) {
        return;
    }
    snprintf(state.music_trigger, sizeof state.music_trigger, "%s", trigger ? trigger : "");
    char path[PACK_PATH_MAX + PACK_NAME_MAX + 16];
    uint8_t head[256];
    size_t data = 0, got = 0;
    uint32_t size = 0;
    FILE *file = f && file_path(bank, f, path, sizeof path) ? fopen(path, "rb") : NULL;
    if (file && ((got = fread(head, 1, sizeof head, file)) == 0 || !wav_parse(head, got, &data, &size) ||
                 fseek(file, (long)data, SEEK_SET) != 0)) {
        LV_LOG_WARN("sound: %s is not 16-bit mono %u Hz", path, SOUND_RATE);
        fclose(file);
        file = NULL;
    }
    hal_audio_lock();
    music_close();
    if (file) {
        mix.music = file;
        mix.music_bank = bank;
        mix.music_file = f;
        mix.music_start = (long)data;
        mix.music_frames = size / 2;
        mix.music_pos = 0;
    }
    hal_audio_unlock();
}

void sound_set_volume(int percent)
{
    state.volume = LV_CLAMP(0, percent, 100);
    hal_audio_volume(state.volume);
}

int sound_volume(void)
{
    return state.volume;
}

void sound_set_music_on(bool on)
{
    state.music_on = on;
    char trigger[PACK_NAME_MAX];
    snprintf(trigger, sizeof trigger, "%s", state.music_trigger);
    sound_music(on && trigger[0] ? trigger : NULL);
    snprintf(state.music_trigger, sizeof state.music_trigger, "%s", trigger);
}

bool sound_music_on(void)
{
    return state.music_on;
}

void sound_init(void)
{
    hal_audio_start(SOUND_RATE);
    hal_audio_volume(state.volume);
}

/** Reads the next music samples into mix.stream, looping at the end. */
static size_t music_read(size_t frames)
{
    size_t got = 0;
    while (mix.music && got < frames) {
        if (mix.music_pos >= mix.music_frames) {
            mix.music_pos = 0;
            fseek(mix.music, mix.music_start, SEEK_SET);
        }
        const size_t want = LV_MIN(frames - got, mix.music_frames - mix.music_pos);
        const size_t n = fread(mix.stream + got, 2, want, mix.music);
        if (!n) {
            music_close();
            break;
        }
        got += n;
        mix.music_pos += (uint32_t)n;
    }
    return got;
}

void sound_mix(int16_t *out, size_t frames)
{
    while (frames) {
        const size_t n = LV_MIN(frames, (size_t)MIX_CHUNK);
        int32_t acc[MIX_CHUNK] = {0};
        hal_audio_lock();
        const size_t music = music_read(n);
        for (size_t i = 0; i < music; i++) {
            acc[i] = mix.stream[i] * MUSIC_GAIN / 256;
        }
        for (int v = 0; v < VOICES; v++) {
            voice_t *voice = &mix.voices[v];
            for (size_t i = 0; voice->pcm && i < n; i++) {
                acc[i] += voice->pcm[voice->pos++];
                if (voice->pos >= voice->frames) {
                    voice->pcm = NULL;
                }
            }
        }
        hal_audio_unlock();
        for (size_t i = 0; i < n; i++) {
            out[i] = (int16_t)LV_CLAMP(-32768, acc[i], 32767);
        }
        out += n;
        frames -= n;
    }
}
