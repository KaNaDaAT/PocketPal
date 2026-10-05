#include "pocketpal/app.h"

#include <dirent.h>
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
#include "pocketpal/scene.h"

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
#define SAVE_KEY "pet"
#define SAVE_VERSION 2

typedef struct {
    uint32_t version;
    int64_t saved_at;
    pet_t pet;
    char pack[PACK_NAME_MAX];
    char scene[PACK_NAME_MAX];
} save_t;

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
    {"button", NULL, PET_NONE},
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
    "walk", "run", "dash", "jump", "fall", "hurt",
};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/** An installed pack: folder id and display name. */
typedef struct {
    char id[PACK_NAME_MAX];
    char name[48];
} entry_t;

static struct {
    char storage[PATH_LEN];
    pack_options_t pack_options;
    entry_t packs[PACKS_MAX];
    int pack_count;
    int pack_index;
    entry_t scenes[PACKS_MAX];
    int scene_count;
    int scene_index;
    int slot_index;
    pack_t *pack;
    player_t *player;
    scene_t *scene;
    scene_view_t *scene_view;

    pet_t pet;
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
    } touch;

    lv_obj_t *backdrop;
    lv_obj_t *stage;
    lv_obj_t *message;
    lv_obj_t *status;
    lv_obj_t *blackout;
    lv_timer_t *tap_timer;
} app;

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

static void entry_set(entry_t *e, const char *id, size_t len, const char *name)
{
    memcpy(e->id, id, len + 1);
    snprintf(e->name, sizeof e->name, "%s", name[0] ? name : id);
}

/** Lists the packs/<id> folders with a manifest, sorted by id, as characters and home scenes. */
static void packs_scan(void)
{
    char dir_path[PATH_LEN];
    app.pack_count = 0;
    app.scene_count = 0;
    DIR *dir = NULL;
    if (snprintf(dir_path, sizeof dir_path, "%s/packs", app.storage) >= (int)sizeof dir_path ||
        !(dir = opendir(dir_path))) {
        return;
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
        if (strcmp(info.type, "character") == 0 && app.pack_count < PACKS_MAX) {
            entry_set(&app.packs[app.pack_count++], e->d_name, len, info.name);
        } else if (strcmp(info.type, "scene") == 0 && info.home && app.scene_count < PACKS_MAX) {
            entry_set(&app.scenes[app.scene_count++], e->d_name, len, info.name);
        }
    }
    closedir(dir);
    qsort(app.packs, app.pack_count, sizeof app.packs[0], entry_cmp);
    qsort(app.scenes, app.scene_count, sizeof app.scenes[0], entry_cmp);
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
    lv_label_set_text_fmt(app.status, "%s   %s   %s\nhunger %d   energy %d   mood %d\n%s %s   %d / %d KB",
                          p ? p->id : "-", app.scene ? scene_id(app.scene) : "no scene",
                          app.player ? player_get_state(app.player) : "-", (int)app.pet.hunger, (int)app.pet.energy,
                          (int)app.pet.mood, p && p->keep_all ? "all" : "on demand",
                          p && p->compressed ? "compressed" : "decoded", p ? (int)(p->used / 1024) : 0,
                          p ? (int)(p->budget / 1024) : 0);
}

static void save(void)
{
    save_t s = {.version = SAVE_VERSION, .saved_at = now_s(), .pet = app.pet};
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
    const int64_t now = now_s();
    if (now > s.saved_at) {
        pet_advance(&app.pet, now, now - s.saved_at);
    }
    memcpy(pack_id, s.pack, PACK_NAME_MAX);
    pack_id[PACK_NAME_MAX - 1] = 0;
    memcpy(scene, s.scene, PACK_NAME_MAX);
    scene[PACK_NAME_MAX - 1] = 0;
}

/** Where the pet's feet go: the scene's ground line, or a bit below the middle. */
static void player_place(void)
{
    if (!app.player) {
        return;
    }
    lv_display_t *disp = lv_display_get_default();
    const int32_t ground = app.scene ? scene_ground_y(app.scene) : -1;
    player_set_pos(app.player, lv_display_get_horizontal_resolution(disp) / 2,
                   ground >= 0 ? ground : lv_display_get_vertical_resolution(disp) / 2 + FEET_Y);
}

/** Shows scene `index` behind the pet, or none for -1. */
static void scene_open(int index)
{
    scene_view_delete(app.scene_view);
    app.scene_view = NULL;
    scene_free(app.scene);
    app.scene = NULL;
    app.scene_index = -1;
    char path[PATH_LEN];
    if (index >= 0 && index < app.scene_count &&
        snprintf(path, sizeof path, "%s/packs/%s", app.storage, app.scenes[index].id) < (int)sizeof path) {
        app.scene = scene_load(path);
    }
    if (app.scene) {
        app.scene_index = index;
        app.scene_view = scene_view_create(app.backdrop, app.scene);
        scene_view_set_night(app.scene_view, pet_is_night(now_s()));
    }
    player_place();
    status_update();
}

/** Shows the looping state that fits the needs, unless a reaction or debug state plays. */
static void base_update(void)
{
    if (!app.player || app.reacting || app.debug_hold) {
        return;
    }
    const char *base = pet_base_state(&app.pet);
    if (strcmp(player_get_state(app.player), base) != 0) {
        player_set_state(app.player, base);
        status_update();
    }
}

static void react(const char *state)
{
    if (!app.player || !state || app.debug_hold) {
        return;
    }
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
    app.reacting = false;
    if (!app.pack_count) {
        lv_label_set_text(app.message, "No packs installed");
        lv_obj_set_hidden(app.message, false);
        status_update();
        return;
    }

    app.pack_index = wrap(index, app.pack_count);
    char path[PATH_LEN];
    if (snprintf(path, sizeof path, "%s/packs/%s", app.storage, app.packs[app.pack_index].id) < (int)sizeof path) {
        app.pack = pack_load(path, &app.pack_options);
    }
    if (!app.pack) {
        lv_label_set_text_fmt(app.message, "Cannot load %s", app.packs[app.pack_index].name);
        lv_obj_set_hidden(app.message, false);
        status_update();
        return;
    }
    lv_obj_set_hidden(app.message, true);
    app.player = player_create(app.stage, app.pack);
    player_set_callbacks(app.player, on_done, NULL, NULL);
    player_place();
    base_update();
    status_update();
}

/* The menu: a main list, and one list per entry, each ending in Back. */

static void menu_main(void);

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
    if (i == 1) {
        menu_main();
    }
}

static void menu_play(void)
{
    /* The runner arrives in M3. */
    const menu_item_t items[] = {{"Jump & Run (soon)", false, false}, {"Back", true, false}};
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

static void main_picked(int i)
{
    switch (i) {
    case 0: menu_feed(); break;
    case 1: menu_play(); break;
    case 2: menu_pets(); break;
    case 3: menu_scenes(); break;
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
    };
    menu_list_open("Menu", items, COUNT(items), main_picked);
}

static void screen_set(bool on)
{
    app.screen_off = !on;
    lv_obj_set_hidden(app.blackout, on);
    if (!on) {
        menu_close();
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
    trigger("tap");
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
    if (app.touch.reversals >= STROKE_REVERSALS && app.touch.travel >= STROKE_TRAVEL_PX) {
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
        break;
    case LV_EVENT_PRESSING:
        lv_indev_get_point(indev, &p);
        stroke_track(p);
        break;
    case LV_EVENT_SINGLE_CLICKED:
        if (!app.touch.moved) {
            lv_timer_reset(app.tap_timer);
            lv_timer_resume(app.tap_timer);
        }
        break;
    case LV_EVENT_DOUBLE_CLICKED:
        lv_timer_pause(app.tap_timer);
        if (!app.touch.moved) {
            trigger("double_tap");
        }
        break;
    case LV_EVENT_LONG_PRESSED:
        if (!app.touch.moved) {
            lv_timer_pause(app.tap_timer);
            menu_main();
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
    snprintf(app.storage, sizeof app.storage, "%s", config->storage_dir);
    app.pack_options = config->pack_options;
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

    app.tap_timer = lv_timer_create(tap_timer_cb, LV_INDEV_DEF_DOUBLE_CLICK_TIME, NULL);
    lv_timer_pause(app.tap_timer);

    char saved_pack[PACK_NAME_MAX];
    char saved_scene[PACK_NAME_MAX];
    restore(saved_pack, saved_scene);
    app.last_tick = now_s();
    app.last_save = app.last_tick;

    packs_scan();
    const int pack = find_entry(app.packs, app.pack_count, config->pack_id ? config->pack_id : saved_pack);
    pack_open(pack < 0 ? 0 : pack);
    scene_open(find_entry(app.scenes, app.scene_count, config->scene_id ? config->scene_id : saved_scene));
    lv_timer_create(logic_cb, LOGIC_MS, NULL);
}

void app_input(app_input_t input)
{
    static const char *const NAMES[] = {
        [APP_INPUT_BUTTON] = "button",
        [APP_INPUT_BUTTON_HOLD] = "button_hold",
        [APP_INPUT_SHAKE] = "shake",
        [APP_INPUT_LOUD_SOUND] = "loud_sound",
    };
    if (input == APP_INPUT_POWER) {
        screen_set(app.screen_off);
        return;
    }
    if (app.screen_off && (input == APP_INPUT_BUTTON || input == APP_INPUT_BUTTON_HOLD)) {
        screen_set(true);
        return;
    }
    trigger(NAMES[input]);
}

void app_debug_set_state(const char *state)
{
    app.debug_hold = state != NULL;
    app.reacting = false;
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
    pack_open(app.pack_index + delta);
    save();
}

void app_next_scene(void)
{
    scene_open(app.scene_index + 1 < app.scene_count ? app.scene_index + 1 : -1);
    save();
}

void app_debug_advance(int64_t seconds)
{
    app.clock_offset += seconds;
    logic_cb(NULL);
}
