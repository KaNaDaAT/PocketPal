#pragma once

#include <stdbool.h>
#include <stddef.h>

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

#ifdef __cplusplus
}
#endif
