#include "pocketpal/pack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "lz4.h"
#include "pocketpal/hal.h"

#define FORMAT 1
#define MANIFEST_MAX (256 * 1024)
#define BIN_MAX (64 * 1024 * 1024)
#define BIN_VERSION 1
#define BIN_HEADER 16
#define BIN_FRAME 16
#define COLOR_RGB565A8 1
#define FLAG_LZ4 1
#define BYTES_PER_PIXEL 3
#define FRAMES_MAX 4096
#define SIZE_MAX_PX 2048
#define PATH_LEN 256

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/** Reads a whole file into a malloc'd, zero-terminated buffer. */
static uint8_t *file_read(const char *path, size_t max, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    uint8_t *buf = NULL;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
    }
    if (size >= 0 && (size_t)size <= max && fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)size + 1);
        if (buf && fread(buf, 1, (size_t)size, f) == (size_t)size) {
            buf[size] = 0;
            *len = (size_t)size;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

/** Names end up in file paths, so only the characters the tool allows get through. */
static bool name_copy(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    for (; src && src[n]; n++) {
        const char c = src[n];
        if (n + 1 >= cap || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
        dst[n] = c;
    }
    dst[n] = 0;
    return n > 0;
}

static const cJSON *field(const cJSON *obj, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}

static bool json_name(char *dst, size_t cap, const cJSON *item)
{
    return cJSON_IsString(item) && name_copy(dst, cap, item->valuestring);
}

static bool json_int(const cJSON *item, int32_t min, int32_t max, int32_t *out)
{
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max) {
        return false;
    }
    *out = (int32_t)item->valuedouble;
    return true;
}

/** Reads an array of exactly `count` integers. */
static bool json_ints(const cJSON *arr, int count, int32_t min, int32_t max, int32_t *out)
{
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != count) {
        return false;
    }
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, arr) {
        if (!json_int(item, min, max, &out[i++])) {
            return false;
        }
    }
    return true;
}

static const pack_anim_t *find(const pack_t *pack, const char *name)
{
    for (uint16_t i = 0; i < pack->anim_count; i++) {
        if (strcmp(pack->anims[i].name, name) == 0) {
            return &pack->anims[i];
        }
    }
    return NULL;
}

static const pack_anim_t *json_anim(const pack_t *pack, const cJSON *item)
{
    return cJSON_IsString(item) ? find(pack, item->valuestring) : NULL;
}

/** Checks the frame table of an animation file and decodes every frame into one bulk block. */
static bool frames_parse(pack_anim_t *a, const uint8_t *buf, size_t len)
{
    if (len < BIN_HEADER + (size_t)a->frame_count * BIN_FRAME || memcmp(buf, "PPAN", 4) != 0 ||
        rd16(buf + 4) != BIN_VERSION || rd16(buf + 6) != a->frame_count || rd16(buf + 8) != a->w ||
        rd16(buf + 10) != a->h || buf[12] != COLOR_RGB565A8) {
        return false;
    }
    const bool lz4 = buf[13] & FLAG_LZ4;

    size_t total = 0;
    for (uint16_t i = 0; i < a->frame_count; i++) {
        const uint8_t *e = buf + BIN_HEADER + (size_t)i * BIN_FRAME;
        const uint32_t x = rd16(e), y = rd16(e + 2), w = rd16(e + 4), h = rd16(e + 6);
        const uint32_t off = rd32(e + 8), size = rd32(e + 12);
        const size_t pixels = (size_t)w * h * BYTES_PER_PIXEL;
        if (x + w > a->w || y + h > a->h || off > len || size > len - off || (!lz4 && size != pixels)) {
            return false;
        }
        total += pixels;
    }
    if (total) {
        a->pixels = hal_bulk_alloc(total);
        if (!a->pixels) {
            LV_LOG_WARN("pack: no memory for %s (%u bytes)", a->name, (unsigned)total);
            return false;
        }
    }

    uint8_t *dst = a->pixels;
    for (uint16_t i = 0; i < a->frame_count; i++) {
        const uint8_t *e = buf + BIN_HEADER + (size_t)i * BIN_FRAME;
        const uint16_t w = rd16(e + 4), h = rd16(e + 6);
        const uint32_t off = rd32(e + 8), size = rd32(e + 12);
        const size_t pixels = (size_t)w * h * BYTES_PER_PIXEL;
        if (lz4) {
            if (!lz4_decode(buf + off, size, dst, pixels)) {
                return false;
            }
        } else if (pixels) {
            memcpy(dst, buf + off, pixels);
        }
        pack_frame_t *f = &a->frames[i];
        f->x = (int16_t)rd16(e);
        f->y = (int16_t)rd16(e + 2);
        f->img.header.magic = LV_IMAGE_HEADER_MAGIC;
        f->img.header.cf = LV_COLOR_FORMAT_RGB565A8;
        f->img.header.w = w;
        f->img.header.h = h;
        f->img.header.stride = w * 2;
        f->img.data_size = (uint32_t)pixels;
        f->img.data = dst;
        dst += pixels;
    }
    return true;
}

static bool frames_load(pack_anim_t *a, const char *dir)
{
    char path[PATH_LEN];
    if (snprintf(path, sizeof path, "%s/anim/%s.bin", dir, a->name) >= (int)sizeof path) {
        return false;
    }
    size_t len = 0;
    uint8_t *buf = file_read(path, BIN_MAX, &len);
    const bool ok = buf && frames_parse(a, buf, len);
    free(buf);
    if (!ok) {
        LV_LOG_WARN("pack: cannot load %s", path);
    }
    return ok;
}

static bool random_parse(const pack_t *pack, pack_anim_t *a, const cJSON *random)
{
    int32_t every[2];
    const cJSON *picks = field(random, "pick");
    if (!json_ints(field(random, "every_ms"), 2, 1, 3600000, every) || every[0] > every[1] ||
        !cJSON_IsArray(picks) || cJSON_GetArraySize(picks) < 1) {
        return false;
    }
    a->random_min_ms = (uint32_t)every[0];
    a->random_max_ms = (uint32_t)every[1];
    a->pick_count = (uint16_t)cJSON_GetArraySize(picks);
    a->picks = calloc(a->pick_count, sizeof *a->picks);
    if (!a->picks) {
        return false;
    }
    int i = 0;
    const cJSON *pick;
    cJSON_ArrayForEach(pick, picks) {
        pack_pick_t *p = &a->picks[i++];
        int32_t weight;
        if (!cJSON_IsArray(pick) || cJSON_GetArraySize(pick) != 2 ||
            !(p->anim = json_anim(pack, cJSON_GetArrayItem(pick, 0))) ||
            !json_int(cJSON_GetArrayItem(pick, 1), 1, 1000, &weight)) {
            return false;
        }
        p->weight = (uint16_t)weight;
    }
    return true;
}

static bool events_parse(pack_anim_t *a, const cJSON *events)
{
    if (!cJSON_IsArray(events)) {
        return false;
    }
    a->event_count = (uint16_t)cJSON_GetArraySize(events);
    a->events = calloc(a->event_count ? a->event_count : 1, sizeof *a->events);
    if (!a->events) {
        return false;
    }
    int i = 0;
    const cJSON *ev;
    cJSON_ArrayForEach(ev, events) {
        pack_event_t *e = &a->events[i++];
        int32_t frame;
        if (!cJSON_IsArray(ev) || cJSON_GetArraySize(ev) != 2 ||
            !json_int(cJSON_GetArrayItem(ev, 0), 0, a->frame_count - 1, &frame) ||
            !json_name(e->name, sizeof e->name, cJSON_GetArrayItem(ev, 1))) {
            return false;
        }
        e->frame = (uint16_t)frame;
    }
    return true;
}

static bool anim_parse(const pack_t *pack, pack_anim_t *a, const cJSON *e, const char *dir)
{
    int32_t count, size[2], anchor[2], hitbox[4];
    const cJSON *durations = field(e, "durations_ms");
    if (!json_int(field(e, "frames"), 1, FRAMES_MAX, &count) ||
        !json_ints(field(e, "size"), 2, 1, SIZE_MAX_PX, size) ||
        !json_ints(field(e, "anchor"), 2, INT16_MIN, INT16_MAX, anchor) ||
        !json_ints(field(e, "hitbox"), 4, INT16_MIN, INT16_MAX, hitbox) ||
        !cJSON_IsArray(durations) || cJSON_GetArraySize(durations) != count) {
        return false;
    }
    a->frame_count = (uint16_t)count;
    a->w = (uint16_t)size[0];
    a->h = (uint16_t)size[1];
    a->anchor_x = (int16_t)anchor[0];
    a->anchor_y = (int16_t)anchor[1];
    for (int i = 0; i < 4; i++) {
        a->hitbox[i] = (int16_t)hitbox[i];
    }
    a->loop = cJSON_IsTrue(field(e, "loop"));
    a->interruptible = !cJSON_IsFalse(field(e, "interruptible"));
    a->frames = calloc(a->frame_count, sizeof *a->frames);
    if (!a->frames) {
        return false;
    }

    int i = 0;
    const cJSON *d;
    cJSON_ArrayForEach(d, durations) {
        int32_t ms;
        if (!json_int(d, 1, 60000, &ms)) {
            return false;
        }
        a->frames[i++].duration_ms = (uint16_t)ms;
    }

    const cJSON *next = field(e, "next");
    const cJSON *random = field(e, "random");
    const cJSON *events = field(e, "events");
    if ((next && !(a->next = json_anim(pack, next))) || (random && !random_parse(pack, a, random)) ||
        (events && !events_parse(a, events))) {
        return false;
    }
    return frames_load(a, dir);
}

static bool aliases_parse(pack_t *pack, const cJSON *aliases)
{
    if (!cJSON_IsObject(aliases)) {
        return false;
    }
    const int count = cJSON_GetArraySize(aliases);
    pack->aliases = calloc(count ? count : 1, sizeof *pack->aliases);
    if (!pack->aliases) {
        return false;
    }
    pack->alias_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, aliases) {
        pack_alias_t *a = &pack->aliases[i++];
        if (!name_copy(a->slot, sizeof a->slot, item->string) || !(a->anim = json_anim(pack, item))) {
            return false;
        }
    }
    return true;
}

static bool transitions_parse(pack_t *pack, const cJSON *transitions)
{
    if (!cJSON_IsArray(transitions)) {
        return false;
    }
    const int count = cJSON_GetArraySize(transitions);
    pack->transitions = calloc(count ? count : 1, sizeof *pack->transitions);
    if (!pack->transitions) {
        return false;
    }
    pack->transition_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, transitions) {
        pack_transition_t *t = &pack->transitions[i++];
        if (!json_name(t->from, sizeof t->from, field(item, "from")) ||
            !json_name(t->to, sizeof t->to, field(item, "to")) || !(t->via = json_anim(pack, field(item, "via")))) {
            return false;
        }
    }
    return true;
}

static bool manifest_parse(pack_t *pack, const cJSON *root, const char *dir)
{
    int32_t format, scale;
    const cJSON *type = field(root, "type");
    const cJSON *name = field(root, "name");
    const cJSON *filter = field(root, "filter");
    const cJSON *anims = field(root, "animations");
    if (!json_int(field(root, "format"), FORMAT, FORMAT, &format) || !cJSON_IsString(type) ||
        strcmp(type->valuestring, "character") != 0 || !json_name(pack->id, sizeof pack->id, field(root, "id")) ||
        !cJSON_IsString(name) || !json_int(field(root, "scale"), 1, 8, &scale) || !cJSON_IsString(filter) ||
        !cJSON_IsObject(anims)) {
        return false;
    }
    snprintf(pack->name, sizeof pack->name, "%s", name->valuestring);
    pack->scale = (uint8_t)scale;
    pack->nearest = strcmp(filter->valuestring, "nearest") == 0;

    const int count = cJSON_GetArraySize(anims);
    if (count < 1 || count > UINT16_MAX || !(pack->anims = calloc(count, sizeof *pack->anims))) {
        return false;
    }
    pack->anim_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, anims) {
        if (!name_copy(pack->anims[i++].name, PACK_NAME_MAX, item->string)) {
            return false;
        }
    }
    i = 0;
    cJSON_ArrayForEach(item, anims) {
        if (!anim_parse(pack, &pack->anims[i++], item, dir)) {
            return false;
        }
    }
    pack->idle = find(pack, "idle");
    return pack->idle && aliases_parse(pack, field(root, "aliases")) &&
           transitions_parse(pack, field(root, "transitions"));
}

pack_t *pack_load(const char *dir)
{
    char path[PATH_LEN];
    if (snprintf(path, sizeof path, "%s/manifest.json", dir) >= (int)sizeof path) {
        return NULL;
    }
    size_t len = 0;
    char *text = (char *)file_read(path, MANIFEST_MAX, &len);
    if (!text) {
        LV_LOG_WARN("pack: cannot read %s", path);
        return NULL;
    }
    cJSON *root = cJSON_ParseWithLength(text, len);
    free(text);
    pack_t *pack = calloc(1, sizeof *pack);
    const bool ok = root && pack && manifest_parse(pack, root, dir);
    cJSON_Delete(root);
    if (!ok) {
        LV_LOG_WARN("pack: %s is damaged or from a newer tool", dir);
        pack_free(pack);
        return NULL;
    }
    return pack;
}

/* Frames are variable image sources, which is only safe to free while the LVGL image cache is off
 * (LV_CACHE_DEF_SIZE 0, the default). */
void pack_free(pack_t *pack)
{
    if (!pack) {
        return;
    }
    for (uint16_t i = 0; i < pack->anim_count; i++) {
        pack_anim_t *a = &pack->anims[i];
        hal_bulk_free(a->pixels);
        free(a->frames);
        free(a->picks);
        free(a->events);
    }
    free(pack->anims);
    free(pack->aliases);
    free(pack->transitions);
    free(pack);
}

const pack_anim_t *pack_resolve(const pack_t *pack, const char *state)
{
    const pack_anim_t *a = find(pack, state);
    if (a) {
        return a;
    }
    for (uint16_t i = 0; i < pack->alias_count; i++) {
        if (strcmp(pack->aliases[i].slot, state) == 0) {
            return pack->aliases[i].anim;
        }
    }
    return pack->idle;
}

const pack_anim_t *pack_transition(const pack_t *pack, const char *from, const char *playing, const char *to)
{
    const pack_anim_t *best = NULL;
    int best_rank = 0;
    for (uint16_t i = 0; i < pack->transition_count; i++) {
        const pack_transition_t *t = &pack->transitions[i];
        const bool from_match = strcmp(t->from, from) == 0 || (playing && strcmp(t->from, playing) == 0);
        const bool from_any = strcmp(t->from, "any") == 0;
        const bool to_match = strcmp(t->to, to) == 0;
        const bool to_any = strcmp(t->to, "any") == 0;
        const int rank = from_match && to_match ? 3 : from_any && to_match ? 2 : from_match && to_any ? 1 : 0;
        if (rank > best_rank) {
            best = t->via;
            best_rank = rank;
        }
    }
    return best;
}
