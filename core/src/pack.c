#include "pocketpal/pack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frames.h"
#include "manifest.h"
#include "pocketpal/hal.h"

#define FORMAT 1
#define FRAMES_MAX 4096
#define SIZE_MAX_PX 2048
#define BYTES_PER_PIXEL 3

static pack_anim_t *find(const pack_t *pack, const char *name)
{
    for (uint16_t i = 0; i < pack->anim_count; i++) {
        if (strcmp(pack->anims[i].name, name) == 0) {
            return &pack->anims[i];
        }
    }
    return NULL;
}

static pack_anim_t *json_anim(const pack_t *pack, const cJSON *item)
{
    return cJSON_IsString(item) ? find(pack, item->valuestring) : NULL;
}

static bool random_parse(const pack_t *pack, pack_anim_t *a, const cJSON *random)
{
    int32_t every[2];
    const cJSON *picks = manifest_field(random, "pick");
    if (!manifest_ints(manifest_field(random, "every_ms"), 2, 1, 3600000, every) || every[0] > every[1] ||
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
            !manifest_int(cJSON_GetArrayItem(pick, 1), 1, 1000, &weight)) {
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
            !manifest_int(cJSON_GetArrayItem(ev, 0), 0, a->frame_count - 1, &frame) ||
            !manifest_name(e->name, sizeof e->name, cJSON_GetArrayItem(ev, 1))) {
            return false;
        }
        e->frame = (uint16_t)frame;
    }
    return true;
}

static bool anim_parse(const pack_t *pack, pack_anim_t *a, const cJSON *e)
{
    int32_t count, size[2], anchor[2], hitbox[4], ram, stored;
    const cJSON *durations = manifest_field(e, "durations_ms");
    if (!manifest_int(manifest_field(e, "frames"), 1, FRAMES_MAX, &count) ||
        !manifest_ints(manifest_field(e, "size"), 2, 1, SIZE_MAX_PX, size) ||
        !manifest_ints(manifest_field(e, "anchor"), 2, INT16_MIN, INT16_MAX, anchor) ||
        !manifest_ints(manifest_field(e, "hitbox"), 4, INT16_MIN, INT16_MAX, hitbox) ||
        !manifest_int(manifest_field(e, "ram_bytes"), 0, INT32_MAX, &ram) || !manifest_int(manifest_field(e, "stored_bytes"), 0, INT32_MAX, &stored) ||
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
    a->ram_bytes = (uint32_t)ram;
    a->stored_bytes = (uint32_t)stored;
    a->loop = cJSON_IsTrue(manifest_field(e, "loop"));
    a->interruptible = !cJSON_IsFalse(manifest_field(e, "interruptible"));
    const cJSON *group;
    cJSON_ArrayForEach(group, manifest_field(e, "groups")) {
        a->runner |= cJSON_IsString(group) && strcmp(group->valuestring, "runner") == 0;
    }
    a->frames = calloc(a->frame_count, sizeof *a->frames);
    if (!a->frames) {
        return false;
    }

    int i = 0;
    const cJSON *d;
    cJSON_ArrayForEach(d, durations) {
        int32_t ms;
        if (!manifest_int(d, 1, 60000, &ms)) {
            return false;
        }
        a->frames[i++].duration_ms = (uint16_t)ms;
    }

    const cJSON *next = manifest_field(e, "next");
    const cJSON *random = manifest_field(e, "random");
    const cJSON *events = manifest_field(e, "events");
    return !(next && !(a->next = json_anim(pack, next))) && !(random && !random_parse(pack, a, random)) &&
           !(events && !events_parse(a, events));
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
        if (!manifest_name_copy(a->slot, sizeof a->slot, item->string) || !(a->anim = json_anim(pack, item))) {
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
        if (!manifest_name(t->from, sizeof t->from, manifest_field(item, "from")) ||
            !manifest_name(t->to, sizeof t->to, manifest_field(item, "to")) || !(t->via = json_anim(pack, manifest_field(item, "via")))) {
            return false;
        }
    }
    return true;
}

/** Optional, so manifests from before reactions existed still load. */
static bool reactions_parse(pack_t *pack, const cJSON *reactions)
{
    if (!reactions) {
        return true;
    }
    if (!cJSON_IsObject(reactions)) {
        return false;
    }
    const int count = cJSON_GetArraySize(reactions);
    pack->reactions = calloc(count ? count : 1, sizeof *pack->reactions);
    if (!pack->reactions) {
        return false;
    }
    pack->reaction_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, reactions) {
        pack_reaction_t *r = &pack->reactions[i++];
        if (!manifest_name_copy(r->input, sizeof r->input, item->string) ||
            !(cJSON_IsNull(item) || manifest_name(r->state, sizeof r->state, item))) {
            return false;
        }
    }
    return true;
}

static bool manifest_parse(pack_t *pack, const cJSON *root)
{
    int32_t format, scale;
    const cJSON *type = manifest_field(root, "type");
    const cJSON *name = manifest_field(root, "name");
    const cJSON *filter = manifest_field(root, "filter");
    const cJSON *anims = manifest_field(root, "animations");
    if (!manifest_int(manifest_field(root, "format"), FORMAT, FORMAT, &format) || !cJSON_IsString(type) ||
        strcmp(type->valuestring, "character") != 0 || !manifest_name(pack->id, sizeof pack->id, manifest_field(root, "id")) ||
        !cJSON_IsString(name) || !manifest_int(manifest_field(root, "scale"), 1, 8, &scale) || !cJSON_IsString(filter) ||
        !cJSON_IsObject(anims)) {
        return false;
    }
    snprintf(pack->name, sizeof pack->name, "%s", name->valuestring);
    pack->scale = (uint8_t)scale;
    pack->nearest = strcmp(filter->valuestring, "nearest") == 0;
    const cJSON *faces = manifest_field(root, "faces");
    pack->faces_left = cJSON_IsString(faces) && strcmp(faces->valuestring, "left") == 0;

    const int count = cJSON_GetArraySize(anims);
    if (count < 1 || count > UINT16_MAX || !(pack->anims = calloc(count, sizeof *pack->anims))) {
        return false;
    }
    pack->anim_count = (uint16_t)count;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, anims) {
        if (!manifest_name_copy(pack->anims[i++].name, PACK_NAME_MAX, item->string)) {
            return false;
        }
    }
    i = 0;
    cJSON_ArrayForEach(item, anims) {
        if (!anim_parse(pack, &pack->anims[i++], item)) {
            return false;
        }
    }
    pack->idle = find(pack, "idle");
    return pack->idle && aliases_parse(pack, manifest_field(root, "aliases")) &&
           transitions_parse(pack, manifest_field(root, "transitions")) && reactions_parse(pack, manifest_field(root, "reactions"));
}

/** Picks keep and form from the device options, the pack's own hint and the sizes. */
static void mode_pick(pack_t *pack, const pack_options_t *opt, const cJSON *root)
{
    size_t ram = 0, stored = 0;
    for (uint16_t i = 0; i < pack->anim_count; i++) {
        const pack_anim_t *a = &pack->anims[i];
        ram += a->ram_bytes;
        stored += a->stored_bytes;
        const size_t frame = (size_t)a->w * a->h * BYTES_PER_PIXEL;
        if (frame > pack->max_frame_bytes) {
            pack->max_frame_bytes = frame;
        }
    }
    pack_keep_t keep = opt->keep;
    if (keep == PACK_KEEP_AUTO) {
        const cJSON *hint = manifest_field(root, "load");
        if (cJSON_IsString(hint) && strcmp(hint->valuestring, "all") == 0) {
            keep = PACK_KEEP_ALL;
        } else if (cJSON_IsString(hint) && strcmp(hint->valuestring, "on_demand") == 0) {
            keep = PACK_KEEP_ON_DEMAND;
        }
    }
    const pack_form_t form = opt->form;
    pack->budget = opt->budget;
    switch (keep) {
    case PACK_KEEP_ALL:
        pack->keep_all = true;
        pack->compressed = form == PACK_FORM_COMPRESSED || (form == PACK_FORM_AUTO && ram > opt->budget);
        break;
    case PACK_KEEP_ON_DEMAND:
        pack->keep_all = false;
        pack->compressed = form != PACK_FORM_DECODED;
        break;
    case PACK_KEEP_AUTO:
        if (form != PACK_FORM_COMPRESSED && ram <= opt->budget) {
            pack->keep_all = true;
            pack->compressed = false;
        } else if (form != PACK_FORM_DECODED && stored <= opt->budget) {
            pack->keep_all = true;
            pack->compressed = true;
        } else {
            pack->keep_all = false;
            pack->compressed = form != PACK_FORM_DECODED;
        }
        break;
    }
    pack->upscale = pack->scale > 1 && pack->nearest;
    const size_t s = (pack->upscale ? (size_t)pack->scale : 1) * PACK_ZOOM_MAX;
    pack->scratch_bytes = pack->max_frame_bytes * s * s;
    LV_LOG_USER("pack %s: %s, %s, %u KB decoded, %u KB stored, budget %u KB", pack->id,
                pack->keep_all ? "all" : "on demand", pack->compressed ? "compressed" : "decoded",
                (unsigned)(ram / 1024), (unsigned)(stored / 1024), (unsigned)(opt->budget / 1024));
}

static bool anim_load(pack_t *pack, pack_anim_t *a)
{
    char path[PACK_PATH_MAX + PACK_NAME_MAX + 16];
    snprintf(path, sizeof path, "%s/anim/%s.bin", pack->dir, a->name);
    if (!frames_load(path, a->frame_count, a->w, a->h, pack->compressed, a->frames, &a->data)) {
        return false;
    }
    a->loaded = true;
    pack->used += a->data.bytes;
    return true;
}

static void anim_unload(pack_t *pack, pack_anim_t *a)
{
    pack->used -= a->data.bytes;
    frames_free(&a->data, a->frames, a->frame_count);
    a->loaded = false;
}

/** Drops the least recently used animations until `need` more bytes fit in the budget. */
static void evict(pack_t *pack, size_t need)
{
    while (pack->used + need > pack->budget) {
        pack_anim_t *victim = NULL;
        for (uint16_t i = 0; i < pack->anim_count; i++) {
            pack_anim_t *a = &pack->anims[i];
            if (a->loaded && !a->pins && !a->resident &&
                (!victim || lv_tick_elaps(a->last_used) > lv_tick_elaps(victim->last_used))) {
                victim = a;
            }
        }
        if (!victim) {
            return;
        }
        anim_unload(pack, victim);
    }
}

bool pack_peek(const char *dir, pack_info_t *info)
{
    memset(info, 0, sizeof *info);
    cJSON *root = manifest_read(dir);
    const cJSON *type = manifest_field(root, "type");
    const cJSON *name = manifest_field(root, "name");
    const bool ok = cJSON_IsString(type) && snprintf(info->type, sizeof info->type, "%s", type->valuestring) <
                                                (int)sizeof info->type;
    if (cJSON_IsString(name)) {
        snprintf(info->name, sizeof info->name, "%s", name->valuestring);
    }
    const cJSON *use;
    cJSON_ArrayForEach(use, manifest_field(root, "use")) {
        if (cJSON_IsString(use)) {
            info->home |= strcmp(use->valuestring, "home") == 0;
            info->runner |= strcmp(use->valuestring, "runner") == 0;
        }
    }
    cJSON_Delete(root);
    return ok;
}

pack_t *pack_load(const char *dir, const pack_options_t *options)
{
    const pack_options_t defaults = {PACK_KEEP_AUTO, PACK_FORM_AUTO, PACK_DEFAULT_BUDGET};
    const pack_options_t *opt = options ? options : &defaults;
    cJSON *root = manifest_read(dir);
    pack_t *pack = calloc(1, sizeof *pack);
    bool ok = root && pack && snprintf(pack->dir, sizeof pack->dir, "%s", dir) < (int)sizeof pack->dir &&
              manifest_parse(pack, root);
    if (ok) {
        mode_pick(pack, opt, root);
        if (pack->compressed) {
            ok = (pack->decode_tmp = hal_bulk_alloc(pack->max_frame_bytes)) != NULL;
        }
        pack->idle->resident = true;
        for (uint16_t i = 0; i < pack->idle->pick_count; i++) {
            pack->idle->picks[i].anim->resident = true;
        }
        for (uint16_t i = 0; ok && i < pack->anim_count; i++) {
            pack_anim_t *a = &pack->anims[i];
            if (pack->keep_all || a->resident) {
                ok = anim_load(pack, a);
            }
        }
    }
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
        frames_free(&a->data, NULL, 0);
        free(a->frames);
        free(a->picks);
        free(a->events);
    }
    free(pack->anims);
    free(pack->aliases);
    free(pack->transitions);
    free(pack->reactions);
    hal_bulk_free(pack->decode_tmp);
    free(pack);
}

pack_anim_t *pack_resolve(const pack_t *pack, const char *state)
{
    pack_anim_t *a = find(pack, state);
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

pack_anim_t *pack_transition(const pack_t *pack, const char *from, const char *playing, const char *to)
{
    pack_anim_t *best = NULL;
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

bool pack_reaction(const pack_t *pack, const char *input, const char **state)
{
    for (uint16_t i = 0; i < pack->reaction_count; i++) {
        if (strcmp(pack->reactions[i].input, input) == 0) {
            *state = pack->reactions[i].state[0] ? pack->reactions[i].state : NULL;
            return true;
        }
    }
    return false;
}

bool pack_acquire(pack_t *pack, pack_anim_t *anim)
{
    anim->last_used = lv_tick_get();
    if (!anim->loaded) {
        evict(pack, pack->compressed ? anim->stored_bytes : anim->ram_bytes);
        if (!anim_load(pack, anim)) {
            return false;
        }
        if (pack->used > pack->budget) {
            LV_LOG_WARN("pack %s: %u KB in RAM, over the %u KB budget", pack->id, (unsigned)(pack->used / 1024),
                        (unsigned)(pack->budget / 1024));
        }
    }
    anim->pins++;
    return true;
}

void pack_release(pack_t *pack, pack_anim_t *anim)
{
    LV_UNUSED(pack);
    if (anim && anim->pins) {
        anim->pins--;
        anim->last_used = lv_tick_get();
    }
}

const lv_image_dsc_t *pack_frame_image(const pack_t *pack, const pack_anim_t *anim, uint16_t i, int32_t zoom,
                                       bool mirror, uint8_t *scratch, lv_image_dsc_t *out)
{
    const pack_frame_t *f = &anim->frames[i];
    if (!anim->loaded || !f->img.header.w) {
        return NULL;
    }
    const int32_t s = (pack->upscale ? pack->scale : 1) * LV_CLAMP(1, zoom, PACK_ZOOM_MAX);
    const bool transform = s > 1 || mirror;
    if (!anim->data.compressed && !transform) {
        return &f->img;
    }
    if (!scratch) {
        return NULL;
    }
    lv_image_dsc_t src = f->img;
    if (anim->data.compressed) {
        src.data = transform ? pack->decode_tmp : scratch;
        if (!frames_decode(&anim->data, anim->frames, i, (uint8_t *)src.data)) {
            return NULL;
        }
    }
    if (transform) {
        frames_upscale(&src, s, mirror, scratch, out);
    } else {
        *out = src;
    }
    return out;
}
