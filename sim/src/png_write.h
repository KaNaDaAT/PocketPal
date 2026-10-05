#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * Writes an uncompressed 8-bit RGB PNG. Pixels are packed BGR rows (LVGL RGB888) with the given
 * stride. Pixels outside the inscribed circle are written black, like the round panel shows them.
 */
bool png_write_round(const char *path, const uint8_t *bgr, uint32_t w, uint32_t h, uint32_t stride);
