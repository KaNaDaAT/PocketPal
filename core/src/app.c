#include "pocketpal/app.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl.h"
#include "menu.h"
#include "pocketpal/hal.h"
#include "pocketpal/pack.h"
#include "pocketpal/pet.h"
#include "pocketpal/player.h"
#include "pocketpal/ppk.h"
#include "pocketpal/scene.h"
#include "pocketpal/sound.h"
#include "hop.h"
#include "runner.h"

#define PACKS_MAX 32
#define PATH_LEN 256
#define FEET_Y 110
#define TEXT_COLOR 0x7A7A7A
#define LOGIC_MS 250
#define SAVE_EVERY_S 60
#define REACTION_LOOP_MS 3000
#define TAP_SLOP_PX 24
#define STROKE_STEP_PX 6
#define STROKE_REVERSALS 2
#define STROKE_TRAVEL_PX 120
#define STROKE_COOLDOWN_MS 1500
#define POKE_SPREE 5
#define POKE_SPREE_MS 4000
#define WALK_SPEED_PX_S 70.0f
#define SCAMPER_SPEED_PX_S 170.0f
#define WANDER_MIN_MS 6000
#define WANDER_MAX_MS 16000
#define WANDER_MIN_PX 60
#define WANDER_GLOOMY_PERCENT 30 /* a hungry or sad pet still wanders now and then */
#define SCAMPER_PERCENT 30
#define SCAMPER_MOOD 60.0f
#define SCAMPER_ENERGY 50.0f
#define WALK_MS 30
#define WALK_MARGIN_PX 50.0f
#define WALK_MIN_PX 8.0f
#define SAVE_KEY "pet"
#define SAVE_VERSION 3
#define BEST_VERSION 1
#define SOUND_KEY "sound"
#define SOUND_VERSION 1
#define VOLUME_STEP 10
#define ROOTS_MAX 2

typedef struct {
    uint32_t version;
    int64_t saved_at;
    pet_t pet;
    char pack[PACK_NAME_MAX];
    char scene[PACK_NAME_MAX];
    int32_t zoom;
} save_t;

typedef struct {
    uint32_t version;
    int32_t volume;
    bool music;
} sound_save_t;

/** A game's best score, saved under the game's key. */
typedef struct {
    uint32_t version;
    uint32_t best;
} best_save_t;

static const struct {
    const char *name;
    const char *save_key;
} GAMES[] = {
    [APP_GAME_RUNNER] = {"Jump & Run", "runner"},
    [APP_GAME_HOP] = {"Sky Hop", "hop"},
};

/* Default reactions, and what each input does to the needs no matter which animation a pack
 * plays for it. Keep the inputs in sync with tools/studio/studio/slots.py. */
static const struct {
    const char *input;
    const char *state;
    pet_action_t action;
} INPUTS[] = {
    {"tap", "poked", PET_POKE},
    {"double_tap", "happy", PET_POKE},
    {"stroke", "petted", PET_STROKE},
    {"swipe_up", NULL, PET_NONE},
    {"swipe_down", NULL, PET_NONE},
    {"swipe_left", NULL, PET_NONE},
    {"swipe_right", NULL, PET_NONE},
    {"button_hold", NULL, PET_NONE},
    {"shake", "dizzy", PET_SHAKE},
    {"loud_sound", "startled", PET_NOISE},
};

static const struct {
    const char *name;
    float hunger;
    float mood;
} FOODS[] = {
    {"Apple", -20.0f, 2.0f},
    {"Sandwich", -40.0f, 3.0f},
    {"Cake", -15.0f, 12.0f},
};

/* Keep in sync with tools/studio/studio/slots.py. */
static const char *const SLOTS[] = {
    "idle", "happy", "sad", "hungry", "tired", "eat", "sleep", "poked", "petted", "dizzy", "startled",
    "stroll", "scamper", "walk", "run", "dash", "jump", "fall", "hurt",
};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/** An installed pack: folder id and display name. */
typedef struct {
    char id[PACK_NAME_MAX];
    uint8_t root; /**< which storage folder it is in */
    char name[48];
} entry_t;

static struct {
    char roots[ROOTS_MAX][PATH_LEN]; /**< folders holding packs/, the first one wins */
    int root_count;
    sound_bank_t *pet_sounds;
    sound_bank_t *scene_sounds;
    pack_options_t pack_options;
    entry_t packs[PACKS_MAX];
    int pack_count;
    int pack_index;
    entry_t scenes[PACKS_MAX];
    int scene_count;
    int scene_index;
    entry_t runner_scenes[PACKS_MAX];
    int runner_scene_count;
    int slot_index;
    pack_t *pack;
    player_t *player;
    scene_t *scene;
    scene_view_t *scene_view;
    runner_t *runner;
    hop_t *hop;
    app_game_t game;
    scene_t *runner_scene; /**< loaded for the runner when the home scene is not a runner scene */
    bool game_over;
    bool new_best;
    uint32_t best[2];

    pet_t pet;
    float pet_x; /**< where the pet stands, in world pixels. At zoom 1 the world is the screen */
    float target_x;
    bool walking;
    float walk_speed;
    bool facing_left;
    int32_t zoom;
    float cam_x;
    float cam_y;
    int64_t clock_offset;
    int64_t last_tick;
    int64_t last_save;

    bool reacting;
    bool reaction_loops;
    uint32_t reaction_start;
    bool debug_hold;
    uint32_t pokes[POKE_SPREE - 1];
    int poke_next;
    uint32_t last_stroke;
    bool screen_off;

    struct {
        lv_point_t start;
        lv_point_t last;
        int dir;
        int reversals;
        int32_t travel;
        bool moved;
        bool stroked;
        bool on_pet;
        lv_point_t tap;
        bool tap_on_pet;
    } touch;

    lv_obj_t *backdrop;
    lv_obj_t *stage;
    lv_obj_t *message;
    lv_obj_t *status;
    lv_obj_t *blackout;
    lv_obj_t *sync;      /**< the sync screen, while it is open */
    lv_obj_t *sync_note;
    bool sync_on;        /**< the platform started Wi-Fi for it */
    lv_obj_t *about;     /**< the About screen, while it is open */
    char version[32];
    lv_timer_t *tap_timer;
    lv_timer_t *walk_timer;
    lv_timer_t *wander_timer;
} app;

static bool in_game(void)
{
    return app.runner || app.hop;
}

static int wrap(int i, int n)
{
    return ((i % n) + n) % n;
}

static int64_t now_s(void)
{
    return (int64_t)time(NULL) + app.clock_offset;
}

static int entry_cmp(const void *a, const void *b)
{
    return strcmp(((const entry_t *)a)->id, ((const entry_t *)b)->id);
}

static int find_entry(const entry_t *entries, int count, const char *id);

/** Adds a pack to a list, unless one with that id came from an earlier storage folder. */
static void entry_add(entry_t *entries, int *count, const char *id, size_t len, const char *name, int root)
{
    if (*count == PACKS_MAX || find_entry(entries, *count, id) >= 0) {
        return;
    }
    entry_t *e = &entries[(*count)++];
    memcpy(e->id, id, len + 1);
    snprintf(e->name, sizeof e->name, "%s", name[0] ? name : id);
    e->root = (uint8_t)root;
}

static bool entry_path(const entry_t *e, char *path, size_t cap)
{
    return snprintf(path, cap, "%s/packs/%s", app.roots[e->root], e->id) < (int)cap;
}

/** Lists the packs/<id> folders with a manifest in every storage folder, sorted by id. */
static void packs_scan(void)
{
    app.pack_count = 0;
    app.scene_count = 0;
    app.runner_scene_count = 0;
    for (int root = 0; root < app.root_count; root++) {
        char dir_path[PATH_LEN];
        char staging[PATH_LEN];
        DIR *dir = NULL;
        if (snprintf(dir_path, sizeof dir_path, "%s/packs", app.roots[root]) >= (int)sizeof dir_path ||
            snprintf(staging, sizeof staging, "%s/" PPK_STAGING, app.roots[root]) >= (int)sizeof staging) {
            continue;
        }
        ppk_install_all(dir_path, staging);
        if (!(dir = opendir(dir_path))) {
            continue;
        }
        struct dirent *e;
        while ((e = readdir(dir))) {
            char pack_dir[PATH_LEN];
            pack_info_t info;
            const size_t len = strlen(e->d_name);
            if (e->d_name[0] == '.' || len >= PACK_NAME_MAX ||
                snprintf(pack_dir, sizeof pack_dir, "%s/%s", dir_path, e->d_name) >= (int)sizeof pack_dir ||
                !pack_peek(pack_dir, &info)) {
                continue;
            }
            if (strcmp(info.type, "character") == 0) {
                entry_add(app.packs, &app.pack_count, e->d_name, len, info.name, root);
            } else if (strcmp(info.type, "scene") == 0) {
                if (info.home) {
                    entry_add(app.scenes, &app.scene_count, e->d_name, len, info.name, root);
                }
                if (info.runner) {
                    entry_add(app.runner_scenes, &app.runner_scene_count, e->d_name, len, info.name, root);
                }
            }
        }
        closedir(dir);
    }
    qsort(app.packs, app.pack_count, sizeof app.packs[0], entry_cmp);
    qsort(app.scenes, app.scene_count, sizeof app.scenes[0], entry_cmp);
    qsort(app.runner_scenes, app.runner_scene_count, sizeof app.runner_scenes[0], entry_cmp);
}

static int find_entry(const entry_t *entries, int count, const char *id)
{
    for (int i = 0; id && i < count; i++) {
        if (strcmp(entries[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static void status_update(void)
{
    if (!app.status) {
        return;
    }
    const pack_t *p = app.pack;
    lv_label_set_text_fmt(app.status, "%s   %s   %s\nhunger %d   energy %d   mood %d\n%s %s   %d / %d KB   zoom %d",
                          p ? p->id : "-", app.scene ? scene_id(app.scene) : "no scene",
                          app.player ? player_get_state(app.player) : "-", (int)app.pet.hunger, (int)app.pet.energy,
                          (int)app.pet.mood, p && p->keep_all ? "all" : "on demand",
                          p && p->compressed ? "compressed" : "decoded", p ? (int)(p->used / 1024) : 0,
                          p ? (int)(p->budget / 1024) : 0, (int)app.zoom);
}

static void save(void)
{
    save_t s = {.version = SAVE_VERSION, .saved_at = now_s(), .pet = app.pet, .zoom = app.zoom};
    if (app.pack) {
        memcpy(s.pack, app.pack->id, sizeof s.pack);
    }
    if (app.scene) {
        snprintf(s.scene, sizeof s.scene, "%s", scene_id(app.scene));
    }
    hal_save(SAVE_KEY, &s, sizeof s);
    app.last_save = s.saved_at;
}

/** Loads the pet and catches up on the time that passed. Returns the saved pack and scene ids, or "". */
static void restore(char pack_id[PACK_NAME_MAX], char scene[PACK_NAME_MAX])
{
    save_t s;
    pet_init(&app.pet);
    pack_id[0] = 0;
    scene[0] = 0;
    if (hal_load(SAVE_KEY, &s, sizeof s) != sizeof s || s.version != SAVE_VERSION) {
        return;
    }
    app.pet = s.pet;
    app.zoom = LV_CLAMP(1, s.zoom, PACK_ZOOM_MAX);
    const int64_t now = now_s();
    if (now > s.saved_at) {
        pet_advance(&app.pet, now, now - s.saved_at);
    }
    memcpy(pack_id, s.pack, PACK_NAME_MAX);
    pack_id[PACK_NAME_MAX - 1] = 0;
    memcpy(scene, s.scene, PACK_NAME_MAX);
    scene[PACK_NAME_MAX - 1] = 0;
}

static int32_t screen_w(void)
{
    return lv_display_get_horizontal_resolution(lv_display_get_default());
}

static int32_t screen_h(void)
{
    return lv_display_get_vertical_resolution(lv_display_get_default());
}

/** The ground line in world pixels: the scene's, or a bit below the middle. */
static float feet_y(void)
{
    const int32_t ground = app.scene ? scene_ground_y(app.scene) : -1;
    return (float)(ground >= 0 ? ground : screen_h() / 2 + FEET_Y);
}

/** Where the pet may walk: the circle's width at the ground line, minus a margin on both sides. */
static float walk_clamp(float x)
{
    const float r = screen_w() / 2.0f;
    const float dy = feet_y() - screen_h() / 2.0f;
    const float half = LV_MAX(0.0f, (dy * dy < r * r ? sqrtf(r * r - dy * dy) : 0.0f) - WALK_MARGIN_PX);
    return LV_CLAMP(r - half, x, r + half);
}

/** Points the camera at the pet (zoom 2) or the whole world (zoom 1), then places scene and pet. */
static void view_update(void)
{
    const float cx = screen_w() / 2.0f;
    const float cy = screen_h() / 2.0f;
    app.cam_x = cx;
    app.cam_y = cy;
    if (app.zoom > 1) {
        const float half_w = cx / app.zoom;
        const float half_h = cy / app.zoom;
        app.cam_x = LV_CLAMP(half_w, app.pet_x, screen_w() - half_w);
        app.cam_y = LV_CLAMP(half_h, feet_y() - (float)FEET_Y / app.zoom, screen_h() - half_h);
    }
    scene_view_set_camera(app.scene_view, app.cam_x, app.cam_y, app.zoom);
    if (app.player) {
        player_set_view(app.player, app.zoom, app.facing_left != app.pack->faces_left);
        player_set_pos(app.player, (int32_t)lroundf((app.pet_x - app.cam_x) * app.zoom + cx),
                       (int32_t)lroundf((feet_y() - app.cam_y) * app.zoom + cy));
    }
}

static float screen_to_world_x(int32_t x)
{
    return (x - screen_w() / 2.0f) / app.zoom + app.cam_x;
}

/** Shows scene `index` behind the pet, or none for -1. */
static void scene_open(int index)
{
    scene_view_delete(app.scene_view);
    app.scene_view = NULL;
    scene_free(app.scene);
    app.scene = NULL;
    sound_bank_free(app.scene_sounds);
    app.scene_sounds = NULL;
    app.scene_index = -1;
    char path[PATH_LEN];
    if (index >= 0 && index < app.scene_count && entry_path(&app.scenes[index], path, sizeof path)) {
        app.scene = scene_load(path);
        app.scene_sounds = app.scene ? sound_bank_load(path) : NULL;
    }
    sound_set_banks(app.pet_sounds, app.scene_sounds);
    if (app.scene) {
        app.scene_index = index;
        app.scene_view = scene_view_create(app.backdrop, app.scene);
        scene_view_set_night(app.scene_view, pet_is_night(now_s()));
    }
    app.pet_x = walk_clamp(app.pet_x);
    app.target_x = walk_clamp(app.target_x);
    view_update();
    status_update();
}

/** Shows the looping state that fits the needs, unless a reaction or debug state plays. */
static void base_update(void)
{
    if (!app.player || app.reacting || app.debug_hold || app.walking) {
        return;
    }
    const char *base = pet_base_state(&app.pet);
    if (strcmp(player_get_state(app.player), base) != 0) {
        player_set_state(app.player, base);
        status_update();
    }
}

static void walk_stop(void)
{
    app.walking = false;
    lv_timer_pause(app.walk_timer);
}

static void walk_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    const float step = app.walk_speed * WALK_MS / 1000.0f;
    const float d = app.target_x - app.pet_x;
    if (fabsf(d) <= step) {
        app.pet_x = app.target_x;
        walk_stop();
        base_update();
    } else {
        app.pet_x += d > 0 ? step : -step;
    }
    view_update();
}

/** Strolls (or scampers, with `run`) to world x. Asleep, or while a debug state shows, the pet stays put. */
static void walk_to(float x, bool run)
{
    if (!app.player || app.pet.asleep || app.debug_hold) {
        return;
    }
    app.target_x = walk_clamp(x);
    if (fabsf(app.target_x - app.pet_x) < WALK_MIN_PX) {
        return;
    }
    app.facing_left = app.target_x < app.pet_x;
    app.reacting = false;
    app.walking = true;
    app.walk_speed = run ? SCAMPER_SPEED_PX_S : WALK_SPEED_PX_S;
    player_set_state(app.player, run ? "scamper" : "stroll");
    lv_timer_resume(app.walk_timer);
    view_update();
    status_update();
}

/** Animations and their frame events play the pack's sound of the same name, if it has one. */
static void on_event(player_t *player, const char *event, void *user)
{
    LV_UNUSED(player);
    LV_UNUSED(user);
    sound_play(event);
}

/** True if the pack has its own frames for `slot`, not a fallback to `instead`. */
static bool pack_has(const char *slot, const char *instead)
{
    return pack_resolve(app.pack, slot) != pack_resolve(app.pack, instead);
}

/**
 * Now and then the pet walks somewhere on its own. A cheerful, rested pet sometimes scampers, and
 * a hungry or sad one wanders less. Tired and sleeping pets stay put.
 */
static void wander_cb(lv_timer_t *t)
{
    lv_timer_set_period(t, lv_rand(WANDER_MIN_MS, WANDER_MAX_MS));
    if (!app.player || in_game() || app.walking || app.reacting || app.debug_hold || app.screen_off ||
        menu_is_open() || !pack_has("stroll", "idle")) {
        return;
    }
    const char *base = pet_base_state(&app.pet);
    const bool cheerful = strcmp(base, "idle") == 0;
    const bool gloomy = strcmp(base, "hungry") == 0 || strcmp(base, "sad") == 0;
    if (!cheerful && !(gloomy && lv_rand(0, 99) < WANDER_GLOOMY_PERCENT)) {
        return;
    }
    const float left = walk_clamp(0.0f);
    const float right = walk_clamp((float)screen_w());
    float x = left + (float)lv_rand(0, (uint32_t)(right - left));
    if (fabsf(x - app.pet_x) < WANDER_MIN_PX) {
        x = app.pet_x + (x < app.pet_x ? -WANDER_MIN_PX : WANDER_MIN_PX);
    }
    const bool run = cheerful && app.pet.mood >= SCAMPER_MOOD && app.pet.energy >= SCAMPER_ENERGY &&
                     lv_rand(0, 99) < SCAMPER_PERCENT && pack_has("scamper", "stroll");
    walk_to(x, run);
}

static void react(const char *state)
{
    if (!app.player || !state || app.debug_hold) {
        return;
    }
    walk_stop();
    app.reacting = true;
    app.reaction_loops = pack_resolve(app.pack, state)->loop;
    app.reaction_start = lv_tick_get();
    player_set_state(app.player, state);
    status_update();
}

static void on_done(player_t *player, const char *state, void *user)
{
    LV_UNUSED(player);
    LV_UNUSED(state);
    LV_UNUSED(user);
    app.reacting = false;
    base_update();
}

/** True on the tap that completes POKE_SPREE taps within POKE_SPREE_MS. */
static bool poke_spree(void)
{
    const uint32_t now = lv_tick_get();
    const uint32_t oldest = app.pokes[app.poke_next];
    app.pokes[app.poke_next] = now;
    app.poke_next = (app.poke_next + 1) % (POKE_SPREE - 1);
    if (oldest && now - oldest <= POKE_SPREE_MS) {
        memset(app.pokes, 0, sizeof app.pokes);
        return true;
    }
    return false;
}

static void trigger(const char *input)
{
    if (!app.player || menu_is_open()) {
        return;
    }
    int i = 0;
    while (i < COUNT(INPUTS) && strcmp(INPUTS[i].input, input) != 0) {
        i++;
    }
    if (i == COUNT(INPUTS)) {
        return;
    }
    const int64_t now = now_s();
    if (app.pet.asleep) {
        /* Stroking a sleeping pet is fine. Anything else wakes it. */
        if (strcmp(input, "stroke") != 0) {
            pet_act(&app.pet, PET_WAKE, now);
            base_update();
        }
        return;
    }

    const char *state = INPUTS[i].state;
    const char *custom;
    if (pack_reaction(app.pack, input, &custom)) {
        state = custom;
    }
    pet_act(&app.pet, INPUTS[i].action, now);
    if (strcmp(input, "tap") == 0 && poke_spree()) {
        pet_act(&app.pet, PET_SHAKE, now);
        state = "dizzy";
    }
    react(state);
    status_update();
}

static void pack_open(int index)
{
    player_delete(app.player);
    app.player = NULL;
    pack_free(app.pack);
    app.pack = NULL;
    sound_bank_free(app.pet_sounds);
    app.pet_sounds = NULL;
    sound_set_banks(NULL, app.scene_sounds);
    app.reacting = false;
    if (!app.pack_count) {
        lv_label_set_text(app.message, "No packs installed");
        lv_obj_set_hidden(app.message, false);
        status_update();
        return;
    }

    app.pack_index = wrap(index, app.pack_count);
    char path[PATH_LEN];
    if (entry_path(&app.packs[app.pack_index], path, sizeof path)) {
        app.pack = pack_load(path, &app.pack_options);
        app.pet_sounds = app.pack ? sound_bank_load(path) : NULL;
        sound_set_banks(app.pet_sounds, app.scene_sounds);
    }
    if (!app.pack) {
        lv_label_set_text_fmt(app.message, "Cannot load %s", app.packs[app.pack_index].name);
        lv_obj_set_hidden(app.message, false);
        status_update();
        return;
    }
    lv_obj_set_hidden(app.message, true);
    app.player = player_create(app.stage, app.pack);
    player_set_callbacks(app.player, on_done, on_event, NULL);
    walk_stop();
    view_update();
    base_update();
    status_update();
}

/* The menu: a main list, and one list per entry, each ending in Back. */

static void menu_main(void);
static void sync_open(void);
static void about_open(void);
static lv_obj_t *label_create(lv_obj_t *parent, const lv_font_t *font);
static lv_obj_t *fill_create(lv_obj_t *parent);

/** Fills `items` with `count` labels from `entries` and a Back item. Returns the item count. */
static int entry_items(menu_item_t *items, const entry_t *entries, int count, int selected)
{
    for (int i = 0; i < count; i++) {
        items[i] = (menu_item_t){entries[i].name, true, i == selected};
    }
    items[count] = (menu_item_t){"Back", true, false};
    return count + 1;
}

static void feed_picked(int i)
{
    if (i < 0 || i >= COUNT(FOODS)) {
        if (i == COUNT(FOODS)) {
            menu_main();
        }
        return;
    }
    pet_act(&app.pet, PET_WAKE, now_s());
    react(pet_feed(&app.pet, FOODS[i].hunger, FOODS[i].mood) ? "eat" : "sad");
    save();
}

static void menu_feed(void)
{
    menu_item_t items[COUNT(FOODS) + 1];
    for (int i = 0; i < COUNT(FOODS); i++) {
        items[i] = (menu_item_t){FOODS[i].name, true, false};
    }
    items[COUNT(FOODS)] = (menu_item_t){"Back", true, false};
    menu_list_open("Feed", items, COUNT(items), feed_picked);
}

static void play_picked(int i)
{
    if (i >= 0 && i < COUNT(GAMES)) {
        app_play((app_game_t)i);
    } else if (i == COUNT(GAMES)) {
        menu_main();
    }
}

static void menu_play(void)
{
    menu_item_t items[COUNT(GAMES) + 1];
    for (int i = 0; i < COUNT(GAMES); i++) {
        items[i] = (menu_item_t){GAMES[i].name, app.pack != NULL, false};
    }
    items[COUNT(GAMES)] = (menu_item_t){"Back", true, false};
    menu_list_open("Play", items, COUNT(items), play_picked);
}

static void pets_picked(int i)
{
    if (i >= 0 && i < app.pack_count) {
        if (i != app.pack_index || !app.pack) {
            pack_open(i);
            save();
        }
    } else if (i == app.pack_count) {
        menu_main();
    }
}

static void menu_pets(void)
{
    menu_item_t items[PACKS_MAX + 1];
    menu_list_open("Pets", items, entry_items(items, app.packs, app.pack_count, app.pack_index), pets_picked);
}

static void scenes_picked(int i)
{
    if (i >= 0 && i <= app.scene_count) {
        scene_open(i - 1);
        save();
    } else if (i == app.scene_count + 1) {
        menu_main();
    }
}

static void menu_scenes(void)
{
    menu_item_t items[PACKS_MAX + 2];
    items[0] = (menu_item_t){"None", true, app.scene_index < 0};
    const int count = entry_items(items + 1, app.scenes, app.scene_count, app.scene_index) + 1;
    menu_list_open("Scenes", items, count, scenes_picked);
}

static void sound_save(void)
{
    const sound_save_t s = {SOUND_VERSION, sound_volume(), sound_music_on()};
    hal_save(SOUND_KEY, &s, sizeof s);
}

static void music_update(void);
static void menu_sound(void);

static void sound_picked(int i)
{
    switch (i) {
    case 0: sound_set_volume(sound_volume() + VOLUME_STEP); break;
    case 1: sound_set_volume(sound_volume() - VOLUME_STEP); break;
    case 2:
        sound_set_music_on(!sound_music_on());
        music_update();
        break;
    case 3: menu_main(); return;
    default: return;
    }
    sound_save();
    menu_sound();
}

static void menu_sound(void)
{
    char title[24];
    snprintf(title, sizeof title, "Volume %d%%", sound_volume());
    const menu_item_t items[] = {
        {"Louder", sound_volume() < 100, false},
        {"Quieter", sound_volume() > 0, false},
        {sound_music_on() ? "Music off" : "Music on", true, false},
        {"Back", true, false},
    };
    menu_list_open(title, items, COUNT(items), sound_picked);
}

static void main_picked(int i)
{
    switch (i) {
    case 0: menu_feed(); break;
    case 1: menu_play(); break;
    case 2: menu_pets(); break;
    case 3: menu_scenes(); break;
    case 4: app_set_zoom(app.zoom == 1 ? 2 : 1); break;
    case 5: menu_sound(); break;
    case 6: sync_open(); break;
    case 7: about_open(); break;
    default: break;
    }
}

static void menu_main(void)
{
    const menu_item_t items[] = {
        {"Feed", app.player != NULL, false},
        {"Play", true, false},
        {"Pets", app.pack_count > 0, false},
        {"Scenes", true, false},
        {app.zoom == 1 ? "Zoom in" : "Zoom out", app.player != NULL, false},
        {"Sound", true, false},
        {"Sync", true, false},
        {"About", true, false},
    };
    menu_list_open("Menu", items, COUNT(items), main_picked);
}

/* Sync: the platform opens a Wi-Fi hotspot with an upload page while this screen is open. */

static void sync_pause(bool paused)
{
    if (app.player) {
        player_set_paused(app.player, paused);
    }
    scene_view_set_paused(app.scene_view, paused);
}

static void sync_close(void)
{
    if (app.sync_on) {
        hal_sync_stop();
    }
    lv_obj_delete(app.sync);
    app.sync = NULL;
    app.sync_note = NULL;
    app.sync_on = false;
    sync_pause(false);
    music_update();
}

static void sync_open(void)
{
    menu_close();
    app.sync = fill_create(lv_layer_top());
    lv_obj_set_style_bg_color(app.sync, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(app.sync, LV_OPA_COVER, 0);
    lv_obj_set_clickable(app.sync, true); /* keeps touches away from the pet */
    lv_obj_t *text = label_create(app.sync, &lv_font_montserrat_24);
    app.sync_note = label_create(app.sync, &lv_font_montserrat_14);
    lv_obj_align(app.sync_note, LV_ALIGN_BOTTOM_MID, 0, -70);
    lv_label_set_text(app.sync_note, "");
    hal_sync_t info = {0};
    app.sync_on = hal_sync_start(&info);
    if (app.sync_on) {
        lv_label_set_text_fmt(text, "Join Wi-Fi\n%s\nPassword %s\n\nThen open\n%s\n\nBOOT to stop", info.network,
                              info.password, info.address);
    } else {
        lv_label_set_text(text, "No Wi-Fi on this device\n\nBOOT to go back");
    }
    lv_obj_center(text);
    lv_obj_move_foreground(app.blackout);
    sync_pause(true);
    music_update();
}

/* About: the firmware version and a QR code that leads to the latest release. */

#define RELEASES_URL "https://github.com/KaNaDaAT/PocketPal/releases/latest"
#define QR_PX 190
#define QR_QUIET_PX 10 /* the white margin scanners need around the code */

static void about_close(void)
{
    lv_obj_delete(app.about);
    app.about = NULL;
}

static void about_clicked_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    about_close();
}

static void about_open(void)
{
    menu_close();
    app.about = fill_create(lv_layer_top());
    lv_obj_set_style_bg_color(app.about, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(app.about, LV_OPA_COVER, 0);
    lv_obj_set_clickable(app.about, true);
    lv_obj_add_event_cb(app.about, about_clicked_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = label_create(app.about, &lv_font_montserrat_24);
    lv_label_set_text_fmt(title, "PocketPal\n%s", app.version[0] ? app.version : "");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 42);

    lv_obj_t *qr = lv_qrcode_create(app.about);
    lv_qrcode_set_size(qr, QR_PX);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_obj_set_style_border_color(qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(qr, QR_QUIET_PX, 0);
    lv_qrcode_update(qr, RELEASES_URL, strlen(RELEASES_URL));
    lv_obj_align(qr, LV_ALIGN_CENTER, 0, 14);

    lv_obj_t *hint = label_create(app.about, &lv_font_montserrat_14);
    lv_label_set_text(hint, "Scan for the latest release\nTap to close");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -46);
    lv_obj_move_foreground(app.blackout);
}

void app_sync(void)
{
    if (!app.sync && !in_game()) {
        sync_open();
    }
}

void app_sync_note(const char *text)
{
    if (app.sync_note) {
        lv_label_set_text(app.sync_note, text);
    }
}

/* The games cover the home screen, which gives up its player and scene view meanwhile. */

static void game_set_paused(bool paused)
{
    if (app.runner) {
        runner_set_paused(app.runner, paused);
    }
    if (app.hop) {
        hop_set_paused(app.hop, paused);
    }
}

static void game_result(uint32_t *score, uint32_t *seconds)
{
    if (app.runner) {
        const runner_result_t r = runner_result(app.runner);
        *score = r.score;
        *seconds = r.seconds;
    } else {
        const hop_result_t r = hop_result(app.hop);
        *score = r.score;
        *seconds = r.seconds;
    }
}

/** Brings the home pet and scene back after a game. */
static void home_show(void)
{
    app.player = player_create(app.stage, app.pack);
    player_set_callbacks(app.player, on_done, on_event, NULL);
    if (app.scene) {
        app.scene_view = scene_view_create(app.backdrop, app.scene);
        scene_view_set_night(app.scene_view, pet_is_night(now_s()));
    }
    view_update();
    base_update();
    status_update();
}

/** The home scene if the runner may use it, else the first runner scene, else none. */
static const scene_t *runner_scene_pick(void)
{
    if (app.scene && find_entry(app.runner_scenes, app.runner_scene_count, scene_id(app.scene)) >= 0) {
        return app.scene;
    }
    char path[PATH_LEN];
    if (app.runner_scene_count && entry_path(&app.runner_scenes[0], path, sizeof path)) {
        app.runner_scene = scene_load(path);
    }
    return app.runner_scene;
}

/** Counts a finished or abandoned game toward the needs and the game's best score. */
static void game_count(void)
{
    uint32_t score, seconds;
    game_result(&score, &seconds);
    pet_play(&app.pet, seconds);
    app.new_best = score > app.best[app.game];
    if (app.new_best) {
        app.best[app.game] = score;
        const best_save_t s = {BEST_VERSION, score};
        hal_save(GAMES[app.game].save_key, &s, sizeof s);
    }
    save();
}

static void game_exit(void)
{
    menu_close();
    runner_delete(app.runner);
    app.runner = NULL;
    hop_delete(app.hop);
    app.hop = NULL;
    scene_free(app.runner_scene);
    app.runner_scene = NULL;
    home_show();
}

static void over_picked(int i)
{
    if (i == 0) {
        app.game_over = false;
        if (app.runner) {
            runner_restart(app.runner);
        } else {
            hop_restart(app.hop);
        }
    } else {
        game_exit();
    }
}

static void over_menu(void)
{
    char title[48];
    uint32_t score, seconds;
    game_result(&score, &seconds);
    snprintf(title, sizeof title, app.new_best ? "New best %u" : "Score %u", (unsigned)score);
    const menu_item_t items[] = {{"Again", true, false}, {"Home", true, false}};
    menu_list_open(title, items, COUNT(items), over_picked);
}

static void game_over(void)
{
    app.game_over = true;
    game_count();
    over_menu();
}

static void runner_over_cb(runner_t *runner)
{
    LV_UNUSED(runner);
    game_over();
}

static void hop_over_cb(hop_t *hop)
{
    LV_UNUSED(hop);
    game_over();
}

static void pause_picked(int i)
{
    if (i == 1) {
        game_count();
        game_exit();
    } else {
        game_set_paused(false);
    }
}

static void pause_menu(void)
{
    game_set_paused(true);
    const menu_item_t items[] = {{"Resume", true, false}, {"Quit", true, false}};
    menu_list_open("Paused", items, COUNT(items), pause_picked);
}

void app_play(app_game_t game)
{
    if (in_game() || !app.pack || (int)game < 0 || (int)game >= COUNT(GAMES)) {
        return;
    }
    menu_close();
    if (!pet_can_play(&app.pet)) {
        react("tired");
        return;
    }
    pet_act(&app.pet, PET_WAKE, now_s());
    walk_stop();
    app.reacting = false;
    player_delete(app.player);
    app.player = NULL;
    scene_view_delete(app.scene_view);
    app.scene_view = NULL;
    app.game = game;
    app.game_over = false;
    const bool night = pet_is_night(now_s());
    if (game == APP_GAME_RUNNER) {
        app.runner = runner_create(lv_screen_active(), app.pack, runner_scene_pick(), night, runner_over_cb);
    } else {
        app.hop = hop_create(lv_screen_active(), app.pack, night, hop_over_cb);
    }
    if (!in_game()) {
        scene_free(app.runner_scene);
        app.runner_scene = NULL;
        home_show();
    }
}

/** Freezes the home pet and scene while a menu covers them, so the menu stays quick to draw. */
static void menu_hook(bool open)
{
    if (open) {
        sound_play("menu");
    }
    if (open && app.walking) {
        walk_stop();
        base_update();
    }
    if (app.player) {
        player_set_paused(app.player, open);
    }
    scene_view_set_paused(app.scene_view, open);
}

static void screen_set(bool on)
{
    app.screen_off = !on;
    lv_obj_set_hidden(app.blackout, on);
    if (!on) {
        menu_close();
        if (in_game()) {
            game_set_paused(true);
        }
    } else if (in_game()) {
        if (app.game_over) {
            over_menu();
        } else {
            pause_menu();
        }
    }
    hal_screen_set(on);
}

static void blackout_clicked_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    screen_set(true);
}

static void tap_timer_cb(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (app.touch.tap_on_pet) {
        trigger("tap");
    } else {
        walk_to(screen_to_world_x(app.touch.tap.x), false);
    }
}

/** Back and forth movement while pressed counts as stroking. */
static void stroke_track(lv_point_t p)
{
    if (LV_ABS(p.x - app.touch.start.x) + LV_ABS(p.y - app.touch.start.y) > TAP_SLOP_PX) {
        app.touch.moved = true;
    }
    const int32_t dx = p.x - app.touch.last.x;
    if (LV_ABS(dx) < STROKE_STEP_PX) {
        return;
    }
    const int dir = dx > 0 ? 1 : -1;
    if (app.touch.dir && dir != app.touch.dir) {
        app.touch.reversals++;
    }
    app.touch.dir = dir;
    app.touch.travel += LV_ABS(dx);
    app.touch.last = p;
    if (app.touch.on_pet && app.touch.reversals >= STROKE_REVERSALS && app.touch.travel >= STROKE_TRAVEL_PX) {
        app.touch.stroked = true;
        app.touch.reversals = 0;
        app.touch.travel = 0;
        if (!app.last_stroke || lv_tick_elaps(app.last_stroke) >= STROKE_COOLDOWN_MS) {
            app.last_stroke = lv_tick_get();
            trigger("stroke");
        }
    }
}

static void swipe(lv_dir_t dir)
{
    switch (dir) {
    case LV_DIR_TOP: trigger("swipe_up"); break;
    case LV_DIR_BOTTOM: trigger("swipe_down"); break;
    case LV_DIR_LEFT: trigger("swipe_left"); break;
    case LV_DIR_RIGHT: trigger("swipe_right"); break;
    default: break;
    }
}

static void touch_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p;
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        lv_indev_get_point(indev, &p);
        memset(&app.touch, 0, sizeof app.touch);
        app.touch.start = p;
        app.touch.last = p;
        app.touch.on_pet = app.player && player_hit(app.player, p.x, p.y);
        break;
    case LV_EVENT_PRESSING:
        lv_indev_get_point(indev, &p);
        stroke_track(p);
        break;
    case LV_EVENT_SINGLE_CLICKED:
        if (!app.touch.moved) {
            app.touch.tap = app.touch.start;
            app.touch.tap_on_pet = app.touch.on_pet;
            lv_timer_reset(app.tap_timer);
            lv_timer_resume(app.tap_timer);
        }
        break;
    case LV_EVENT_DOUBLE_CLICKED:
        /* At 2x a big pet can fill the screen, so any double tap zooms back out. */
        lv_timer_pause(app.tap_timer);
        if (app.touch.moved) {
            break;
        }
        if (app.zoom > 1) {
            app_set_zoom(1);
        } else if (app.touch.on_pet) {
            trigger("double_tap");
        } else {
            app_set_zoom(2);
        }
        break;
    case LV_EVENT_GESTURE:
        if (!app.touch.stroked) {
            swipe(lv_indev_get_gesture_dir(indev));
        }
        break;
    default:
        break;
    }
}

/** Home music while the pet is awake, game music in a game, none with the screen off. */
static void music_update(void)
{
    if (app.screen_off || app.sync) { /* music streams from pack files, which sync may replace */
        sound_music(NULL);
    } else if (in_game()) {
        sound_music("music_game");
    } else {
        sound_music(app.pet.asleep ? NULL : "music");
    }
}

static void logic_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    const int64_t now = now_s();
    if (now > app.last_tick) {
        pet_advance(&app.pet, now, now - app.last_tick);
        status_update();
    }
    app.last_tick = now;
    if (app.reacting && app.reaction_loops && lv_tick_elaps(app.reaction_start) >= REACTION_LOOP_MS) {
        app.reacting = false;
    }
    base_update();
    scene_view_set_night(app.scene_view, pet_is_night(now));
    if (now - app.last_save >= SAVE_EVERY_S) {
        save();
    }
    music_update();
}

static lv_obj_t *label_create(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(TEXT_COLOR), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

static lv_obj_t *fill_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, LV_PCT(100), LV_PCT(100));
    lv_obj_set_scrollable(obj, false);
    return obj;
}

void app_create(const app_config_t *config)
{
    const char *roots[] = {config->storage_dir, config->storage_dir2};
    for (int i = 0; i < ROOTS_MAX; i++) {
        if (roots[i] && roots[i][0]) {
            snprintf(app.roots[app.root_count++], PATH_LEN, "%s", roots[i]);
        }
    }
    app.pack_options = config->pack_options;
    snprintf(app.version, sizeof app.version, "%s", config->version ? config->version : "");
    if (!app.pack_options.budget) {
        app.pack_options.budget = PACK_DEFAULT_BUDGET;
    }
    app.scene_index = -1;

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);
    lv_obj_set_gesture_bubble(scr, false); /* or LVGL hands swipes past the screen to no one */
    lv_obj_add_event_cb(scr, touch_cb, LV_EVENT_ALL, NULL);

    app.backdrop = fill_create(scr);
    lv_obj_set_clickable(app.backdrop, false);
    app.stage = fill_create(scr);
    lv_obj_set_clickable(app.stage, false);
    app.message = label_create(scr, &lv_font_montserrat_24);
    lv_obj_center(app.message);
    lv_obj_set_hidden(app.message, true);
    if (config->debug) {
        app.status = label_create(scr, &lv_font_montserrat_14);
        lv_obj_align(app.status, LV_ALIGN_BOTTOM_MID, 0, -50);
    }
    app.blackout = fill_create(lv_layer_top());
    lv_obj_set_style_bg_color(app.blackout, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(app.blackout, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(app.blackout, blackout_clicked_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_hidden(app.blackout, true);

    menu_set_hook(menu_hook);
    app.tap_timer = lv_timer_create(tap_timer_cb, LV_INDEV_DEF_DOUBLE_CLICK_TIME, NULL);
    lv_timer_pause(app.tap_timer);
    app.walk_timer = lv_timer_create(walk_cb, WALK_MS, NULL);
    lv_timer_pause(app.walk_timer);
    app.wander_timer = lv_timer_create(wander_cb, lv_rand(WANDER_MIN_MS, WANDER_MAX_MS), NULL);
    app.zoom = 1;
    app.pet_x = app.target_x = screen_w() / 2.0f;

    char saved_pack[PACK_NAME_MAX];
    char saved_scene[PACK_NAME_MAX];
    restore(saved_pack, saved_scene);
    sound_save_t sound;
    if (hal_load(SOUND_KEY, &sound, sizeof sound) == sizeof sound && sound.version == SOUND_VERSION) {
        sound_set_volume(sound.volume);
        sound_set_music_on(sound.music);
    }
    sound_init();
    for (int i = 0; i < COUNT(GAMES); i++) {
        best_save_t best;
        if (hal_load(GAMES[i].save_key, &best, sizeof best) == sizeof best && best.version == BEST_VERSION) {
            app.best[i] = best.best;
        }
    }
    app.last_tick = now_s();
    app.last_save = app.last_tick;

    packs_scan();
    const int pack = find_entry(app.packs, app.pack_count, config->pack_id ? config->pack_id : saved_pack);
    pack_open(pack < 0 ? 0 : pack);
    scene_open(find_entry(app.scenes, app.scene_count, config->scene_id ? config->scene_id : saved_scene));
    lv_timer_create(logic_cb, LOGIC_MS, NULL);
    music_update();
}

void app_reload(void)
{
    if (in_game()) {
        return;
    }
    menu_close();
    char pack[PACK_NAME_MAX] = "";
    char scene[PACK_NAME_MAX] = "";
    if (app.pack) {
        snprintf(pack, sizeof pack, "%s", app.pack->id);
    }
    if (app.scene) {
        snprintf(scene, sizeof scene, "%s", scene_id(app.scene));
    }
    scene_open(-1);
    packs_scan();
    const int index = find_entry(app.packs, app.pack_count, pack);
    pack_open(index < 0 ? 0 : index);
    scene_open(find_entry(app.scenes, app.scene_count, scene));
    music_update();
    if (app.sync) {
        sync_pause(true);
    }
}

void app_input(app_input_t input)
{
    static const char *const NAMES[] = {
        [APP_INPUT_BUTTON_HOLD] = "button_hold",
        [APP_INPUT_SHAKE] = "shake",
        [APP_INPUT_LOUD_SOUND] = "loud_sound",
    };
    if (input == APP_INPUT_POWER) {
        screen_set(app.screen_off);
        return;
    }
    if (app.screen_off && (input == APP_INPUT_BUTTON || input == APP_INPUT_BUTTON_HOLD || input == APP_INPUT_BUTTON_DOUBLE)) {
        screen_set(true);
        return;
    }
    if (app.sync) {
        if (input == APP_INPUT_BUTTON || input == APP_INPUT_BUTTON_DOUBLE) {
            sync_close();
        }
        return;
    }
    if (app.about) {
        if (input == APP_INPUT_BUTTON || input == APP_INPUT_BUTTON_DOUBLE) {
            about_close();
        }
        return;
    }
    if (input == APP_INPUT_BUTTON_DOUBLE) {
        if (!in_game()) {
            menu_close();
            app_set_zoom(app.zoom == 1 ? 2 : 1);
        }
        return;
    }
    if (input == APP_INPUT_BUTTON && in_game()) {
        if (!menu_is_open()) {
            pause_menu();
        } else if (app.game_over) {
            game_exit();
        } else {
            menu_close();
            game_set_paused(false);
        }
        return;
    }
    if (input == APP_INPUT_BUTTON) {
        if (menu_is_open()) {
            menu_close();
        } else {
            menu_main();
        }
        return;
    }
    trigger(NAMES[input]);
}

void app_debug_set_state(const char *state)
{
    if (in_game()) {
        return;
    }
    app.debug_hold = state != NULL;
    app.reacting = false;
    walk_stop();
    if (state && app.player) {
        player_set_state(app.player, state);
    }
    base_update();
    status_update();
}

void app_debug_step_state(int delta)
{
    app.slot_index = wrap(app.slot_index + delta, COUNT(SLOTS));
    app_debug_set_state(SLOTS[app.slot_index]);
}

void app_debug_step_pack(int delta)
{
    if (in_game()) {
        return;
    }
    pack_open(app.pack_index + delta);
    save();
}

void app_next_scene(void)
{
    if (in_game()) {
        return;
    }
    scene_open(app.scene_index + 1 < app.scene_count ? app.scene_index + 1 : -1);
    save();
}

void app_debug_advance(int64_t seconds)
{
    app.clock_offset += seconds;
    logic_cb(NULL);
}

void app_set_zoom(int32_t zoom)
{
    zoom = LV_CLAMP(1, zoom, PACK_ZOOM_MAX);
    if (zoom != app.zoom) {
        LV_LOG_USER("zoom %d", (int)zoom);
        app.zoom = zoom;
        view_update();
        status_update();
        save();
    }
}
