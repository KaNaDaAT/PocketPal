#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Implemented by each platform: firmware/main and sim/src. */

/** Allocates bulk data such as animation frames. On the board this comes from PSRAM. */
void *hal_bulk_alloc(size_t size);
void hal_bulk_free(void *ptr);

/** Stores a small blob under `key` (NVS on the board, a file in the simulator). */
bool hal_save(const char *key, const void *data, size_t len);

/** Reads a blob stored with hal_save. Returns its length, or 0 if there is none or it does not fit. */
size_t hal_load(const char *key, void *data, size_t cap);

/** Turns the panel on or off. The UI keeps running either way. */
void hal_screen_set(bool on);

/** Sideways tilt in g, positive when the right edge of the screen is lower. False without a sensor. */
bool hal_tilt(float *x);

/**
 * Starts audio output, 16-bit mono at `rate` Hz. From then on the platform calls sound_mix from its
 * own audio thread. False without audio, and then sound_mix is never called.
 */
bool hal_audio_start(uint32_t rate);

/** Guards what sound_mix reads against the UI thread. A no-op without audio. */
void hal_audio_lock(void);
void hal_audio_unlock(void);

/** Output volume, 0 to 100. */
void hal_audio_volume(int percent);

typedef struct {
    char network[33];  /**< Wi-Fi name to join */
    char password[65];
    char address[48];  /**< what to open in a browser, for example http://192.168.4.1 */
} hal_sync_t;

/**
 * Opens a Wi-Fi hotspot with the upload page and fills `info`. Called when the sync screen opens.
 * False when the platform has no Wi-Fi. Packs that arrive meanwhile are installed by the platform,
 * which then calls app_reload and app_sync_note.
 */
bool hal_sync_start(hal_sync_t *info);
void hal_sync_stop(void);

#ifdef __cplusplus
}
#endif
