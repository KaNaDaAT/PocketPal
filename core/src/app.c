#include "pocketpal/app.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "pocketpal/pack.h"
#include "pocketpal/player.h"

#define PACKS_MAX 32
#define PATH_LEN 256
#define FEET_Y 110
#define TEXT_COLOR 0x7A7A7A

/* Keep in sync with tools/studio/studio/slots.py. */
static const char *const SLOTS[] = {
    "idle", "happy", "sad", "hungry", "tired", "eat", "sleep", "poked", "petted", "dizzy", "startled",
    "walk", "run", "dash", "jump", "fall", "hurt",
};
#define SLOT_COUNT ((int)(sizeof SLOTS / sizeof SLOTS[0]))

static struct {
    char storage[PATH_LEN];
    char packs[PACKS_MAX][PACK_NAME_MAX];
    int pack_count;
    int pack_index;
    int slot_index;
    pack_t *pack;
    player_t *player;
    lv_obj_t *stage;
    lv_obj_t *message;
    lv_obj_t *status;
} app;

static int wrap(int i, int n)
{
    return ((i % n) + n) % n;
}

static int name_cmp(const void *a, const void *b)
{
    return strcmp(a, b);
}

/** Lists the packs/<id> folders that hold a manifest, sorted by id. */
static void packs_scan(void)
{
    char dir_path[PATH_LEN];
    app.pack_count = 0;
    DIR *dir = NULL;
    if (snprintf(dir_path, sizeof dir_path, "%s/packs", app.storage) >= (int)sizeof dir_path ||
        !(dir = opendir(dir_path))) {
        return;
    }
    struct dirent *e;
    while ((e = readdir(dir)) && app.pack_count < PACKS_MAX) {
        char manifest[PATH_LEN];
        if (e->d_name[0] == '.' || strlen(e->d_name) >= PACK_NAME_MAX ||
            snprintf(manifest, sizeof manifest, "%s/%s/manifest.json", dir_path, e->d_name) >= (int)sizeof manifest) {
            continue;
        }
        FILE *f = fopen(manifest, "rb");
        if (f) {
            fclose(f);
            memcpy(app.packs[app.pack_count++], e->d_name, strlen(e->d_name) + 1);
        }
    }
    closedir(dir);
    qsort(app.packs, app.pack_count, sizeof app.packs[0], name_cmp);
}

static void status_update(void)
{
    if (app.status) {
        lv_label_set_text_fmt(app.status, "%s   %s", app.pack ? app.pack->id : "-",
                              app.player ? player_get_state(app.player) : "-");
    }
}

static void message_show(const char *text)
{
    lv_label_set_text(app.message, text);
    lv_obj_set_hidden(app.message, false);
}

/** One-shot reactions return to idle once they end. */
static void on_done(player_t *player, const char *state, void *user)
{
    LV_UNUSED(user);
    if (strcmp(state, "idle") != 0) {
        player_set_state(player, "idle");
        status_update();
    }
}

static void pack_open(int index)
{
    player_delete(app.player);
    app.player = NULL;
    pack_free(app.pack);
    app.pack = NULL;
    if (!app.pack_count) {
        message_show("No packs installed");
        status_update();
        return;
    }

    app.pack_index = wrap(index, app.pack_count);
    char path[PATH_LEN];
    if (snprintf(path, sizeof path, "%s/packs/%s", app.storage, app.packs[app.pack_index]) < (int)sizeof path) {
        app.pack = pack_load(path);
    }
    if (!app.pack) {
        lv_label_set_text_fmt(app.message, "Cannot load %s", app.packs[app.pack_index]);
        lv_obj_set_hidden(app.message, false);
        status_update();
        return;
    }
    lv_obj_set_hidden(app.message, true);
    app.player = player_create(app.stage, app.pack);
    player_set_callbacks(app.player, on_done, NULL, NULL);
    lv_display_t *disp = lv_display_get_default();
    player_set_pos(app.player, lv_display_get_horizontal_resolution(disp) / 2,
                   lv_display_get_vertical_resolution(disp) / 2 + FEET_Y);
    status_update();
}

static void screen_clicked_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    app_debug_set_state("poked");
}

static lv_obj_t *label_create(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(TEXT_COLOR), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

void app_create(const app_config_t *config)
{
    snprintf(app.storage, sizeof app.storage, "%s", config->storage_dir);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);
    lv_obj_add_event_cb(scr, screen_clicked_cb, LV_EVENT_CLICKED, NULL);

    app.stage = lv_obj_create(scr);
    lv_obj_remove_style_all(app.stage);
    lv_obj_set_size(app.stage, LV_PCT(100), LV_PCT(100));
    lv_obj_set_clickable(app.stage, false);
    lv_obj_set_scrollable(app.stage, false);

    app.message = label_create(scr, &lv_font_montserrat_24);
    lv_obj_center(app.message);
    lv_obj_set_hidden(app.message, true);
    if (config->debug) {
        app.status = label_create(scr, &lv_font_montserrat_14);
        lv_obj_align(app.status, LV_ALIGN_BOTTOM_MID, 0, -60);
    }

    packs_scan();
    int index = 0;
    for (int i = 0; config->pack_id && i < app.pack_count; i++) {
        if (strcmp(app.packs[i], config->pack_id) == 0) {
            index = i;
        }
    }
    pack_open(index);
}

void app_debug_set_state(const char *state)
{
    if (app.player) {
        player_set_state(app.player, state);
        status_update();
    }
}

void app_debug_step_state(int delta)
{
    app.slot_index = wrap(app.slot_index + delta, SLOT_COUNT);
    app_debug_set_state(SLOTS[app.slot_index]);
}

void app_debug_step_pack(int delta)
{
    pack_open(app.pack_index + delta);
}
