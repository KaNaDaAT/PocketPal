#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pocketpal/pack.h"

/* Frame data starts on 4 byte boundaries, since LVGL reads the color plane as 16-bit words. */
#define FRAMES_ALIGN(n) (((n) + 3u) & ~(size_t)3u)

/**
 * The frames of one .bin file in RAM: decoded and ready to draw, or still LZ4 compressed.
 * block holds every frame. offsets and lengths locate each LZ4 block when compressed.
 */
typedef pack_frames_data_t frames_data_t;

/**
 * Loads `path` (docs/pack-format.md, compiled device format) and fills x, y and the image header
 * of `count` frames of full size w x h. With keep_compressed, LZ4 frames stay compressed and
 * img.data stays NULL until frames_decode. A file without LZ4 always loads decoded.
 */
bool frames_load(const char *path, uint16_t count, uint16_t w, uint16_t h, bool keep_compressed,
                 pack_frame_t *frames, frames_data_t *data);

void frames_free(frames_data_t *data, pack_frame_t *frames, uint16_t count);

/** Decodes compressed frame `i` into `dst`, which holds at least w * h * 3 bytes of that frame. */
bool frames_decode(const frames_data_t *data, const pack_frame_t *frames, uint16_t i, uint8_t *dst);

/**
 * Nearest neighbor upscale of an RGB565A8 image by `s` into `dst` (w * h * s * s * 3 bytes),
 * mirrored left to right with `mirror`, and `out` describing the result. s 1 just copies. Pixel
 * art is scaled this way instead of by LVGL, whose transform computes the scaled area from the
 * last pixel and so drops s - 1 columns and rows at the edges.
 */
void frames_upscale(const lv_image_dsc_t *src, int32_t s, bool mirror, uint8_t *dst, lv_image_dsc_t *out);

/** Creates an image object for frames drawn at an integer `scale` from their top left corner. */
lv_obj_t *frames_image_create(lv_obj_t *parent, int32_t scale, bool nearest);

/** Shows `src` in an image from frames_image_create, sized to the scaled image. */
void frames_image_show(lv_obj_t *img, const lv_image_dsc_t *src, int32_t scale);

/** Reads a whole file into a malloc'd, zero-terminated buffer. NULL if missing or larger than max. */
uint8_t *frames_read_file(const char *path, size_t max, size_t *len);
