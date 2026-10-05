#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * Writes an uncompressed 8-bit RGB PNG. Pixels are packed BGR rows (LVGL RGB888) with the given
 * stride. With `round`, pixels outside the inscribed circle are black, like the panel shows them.
 */
bool png_write(const char *path, const uint8_t *bgr, uint32_t w, uint32_t h, uint32_t stride, bool round);
