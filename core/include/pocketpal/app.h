#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "pocketpal/pack.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *storage_dir;     /**< holds packs/<id>/manifest.json, for example /sdcard */
    const char *storage_dir2;    /**< a second folder with packs/, or NULL. Packs in storage_dir win */
    const char *pack_id;         /**< NULL picks the saved pack, else the first installed one */
    const char *scene_id;        /**< NULL picks the saved scene, "" none */
    pack_options_t pack_options; /**< how character frames use RAM. A zero budget means the default */
    bool debug;                  /**< shows pack, state, needs and RAM on screen */
    const char *version;         /**< shown on the About screen, or NULL */
} app_config_t;

/** Inputs the platform reports. Touch is handled inside the app. */
typedef enum {
    APP_INPUT_BUTTON,      /**< BOOT button, short press. Always opens or closes the menu */
    APP_INPUT_BUTTON_HOLD, /**< BOOT button, held */
    APP_INPUT_SHAKE,
    APP_INPUT_LOUD_SOUND,
    APP_INPUT_POWER,       /**< PWR button, short press. Always turns the screen on or off */
    APP_INPUT_BUTTON_DOUBLE, /**< BOOT button, pressed twice. Always switches the zoom */
} app_input_t;

/** Builds the UI on the active screen. Call once, with the LVGL lock held. */
void app_create(const app_config_t *config);

/** Reports a button or sensor input. Call with the LVGL lock held. */
void app_input(app_input_t input);

/** Looks for packs again after some were installed, and reopens the current pet and scene. */
void app_reload(void);

/** Opens the sync screen, as Menu, Sync does. BOOT closes it. */
void app_sync(void);

/** Shows a line on the sync screen, such as the name of a pack that just arrived. Call with the LVGL lock held. */
void app_sync_note(const char *text);

/** Shows the next installed scene, after the last one none. */
void app_next_scene(void);

/** 1 shows the whole scene, 2 follows the pet twice as large. A double tap off the pet zooms in, any double tap at 2x out. */
void app_set_zoom(int32_t zoom);

typedef enum {
    APP_GAME_RUNNER, /**< Jump & Run */
    APP_GAME_HOP,    /**< Sky Hop, steered by tilting */
} app_game_t;

/** Starts a game, as Menu, Play does. BOOT pauses it. */
void app_play(app_game_t game);

/* Development helpers, used by the simulator. Call with the LVGL lock held. */

/** Shows a state until called with NULL, which hands control back to the pet logic. */
void app_debug_set_state(const char *state);
void app_debug_step_state(int delta);
void app_debug_step_pack(int delta);
/** Moves the pet's clock forward. */
void app_debug_advance(int64_t seconds);

#ifdef __cplusplus
}
#endif
