#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Implemented by each platform: firmware/main and sim/src. */

/** Allocates bulk data such as animation frames. On the board this comes from PSRAM. */
void *hal_bulk_alloc(size_t size);
void hal_bulk_free(void *ptr);

#ifdef __cplusplus
}
#endif
