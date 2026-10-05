#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *storage_dir; /**< holds packs/<id>/manifest.json, for example /sdcard */
    const char *pack_id;     /**< NULL picks the first installed pack */
    bool debug;              /**< shows pack and state on screen */
} app_config_t;

/** Builds the UI on the active screen. Call once, with the LVGL lock held. */
void app_create(const app_config_t *config);

/* Development helpers, used by the simulator keys. Call with the LVGL lock held. */
void app_debug_set_state(const char *state);
void app_debug_step_state(int delta);
void app_debug_step_pack(int delta);

#ifdef __cplusplus
}
#endif
