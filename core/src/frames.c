#include "frames.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lz4.h"
#include "pocketpal/hal.h"

#define BIN_MAX (64 * 1024 * 1024)
#define BIN_VERSION 1
#define BIN_HEADER 16
#define BIN_FRAME 16
#define COLOR_RGB565A8 1
#define FLAG_LZ4 1
#define BYTES_PER_PIXEL 3

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

uint8_t *frames_read_file(const char *path, size_t max, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    uint8_t *buf = NULL;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
    }
    if (size >= 0 && (size_t)size <= max && fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)size + 1);
        if (buf && fread(buf, 1, (size_t)size, f) == (size_t)size) {
            buf[size] = 0;
            *len = (size_t)size;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

static void image_header(pack_frame_t *f, uint16_t w, uint16_t h)
{
    f->img.header.magic = LV_IMAGE_HEADER_MAGIC;
    f->img.header.cf = LV_COLOR_FORMAT_RGB565A8;
    f->img.header.w = w;
    f->img.header.h = h;
    f->img.header.stride = w * 2;
    f->img.data_size = (uint32_t)w * h * BYTES_PER_PIXEL;
    f->img.data = NULL;
}

/** Checks the header and frame table against the manifest. Returns the bytes the frames need in RAM. */
static bool table_check(const uint8_t *buf, size_t len, uint16_t count, uint16_t w, uint16_t h, bool compressed,
                        size_t *ram)
{
    if (len < BIN_HEADER + (size_t)count * BIN_FRAME || memcmp(buf, "PPAN", 4) != 0 ||
        rd16(buf + 4) != BIN_VERSION || rd16(buf + 6) != count || rd16(buf + 8) != w || rd16(buf + 10) != h ||
        buf[12] != COLOR_RGB565A8) {
        return false;
    }
    const bool lz4 = buf[13] & FLAG_LZ4;
    *ram = 0;
    for (uint16_t i = 0; i < count; i++) {
        const uint8_t *e = buf + BIN_HEADER + (size_t)i * BIN_FRAME;
        const uint32_t x = rd16(e), y = rd16(e + 2), fw = rd16(e + 4), fh = rd16(e + 6);
        const uint32_t off = rd32(e + 8), size = rd32(e + 12);
        const size_t pixels = (size_t)fw * fh * BYTES_PER_PIXEL;
        if (x + fw > w || y + fh > h || off > len || size > len - off || (!lz4 && size != pixels)) {
            return false;
        }
        *ram += compressed ? size : FRAMES_ALIGN(pixels);
    }
    return true;
}

bool frames_load(const char *path, uint16_t count, uint16_t w, uint16_t h, bool keep_compressed,
                 pack_frame_t *frames, frames_data_t *data)
{
    memset(data, 0, sizeof *data);
    size_t len = 0;
    uint8_t *buf = frames_read_file(path, BIN_MAX, &len);
    if (!buf) {
        LV_LOG_WARN("frames: cannot read %s", path);
        return false;
    }
    const bool lz4 = len > 13 && (buf[13] & FLAG_LZ4);
    data->compressed = keep_compressed && lz4;
    size_t ram = 0;
    bool ok = table_check(buf, len, count, w, h, data->compressed, &ram);
    if (ok && data->compressed) {
        data->offsets = malloc(count * sizeof *data->offsets);
        data->lengths = malloc(count * sizeof *data->lengths);
        ok = data->offsets && data->lengths;
    }
    if (ok && ram) {
        data->block = hal_bulk_alloc(ram);
        data->bytes = ram;
        if (!data->block) {
            LV_LOG_WARN("frames: no memory for %s (%u bytes)", path, (unsigned)ram);
            ok = false;
        }
    }

    uint8_t *dst = data->block;
    for (uint16_t i = 0; ok && i < count; i++) {
        const uint8_t *e = buf + BIN_HEADER + (size_t)i * BIN_FRAME;
        const uint16_t fw = rd16(e + 4), fh = rd16(e + 6);
        const uint32_t off = rd32(e + 8), size = rd32(e + 12);
        const size_t pixels = (size_t)fw * fh * BYTES_PER_PIXEL;
        pack_frame_t *f = &frames[i];
        f->x = (int16_t)rd16(e);
        f->y = (int16_t)rd16(e + 2);
        image_header(f, fw, fh);
        if (data->compressed) {
            data->offsets[i] = (uint32_t)(dst - data->block);
            data->lengths[i] = size;
            if (size) {
                memcpy(dst, buf + off, size);
            }
            dst += size;
            continue;
        }
        if (lz4) {
            ok = lz4_decode(buf + off, size, dst, pixels);
        } else if (pixels) {
            memcpy(dst, buf + off, pixels);
        }
        f->img.data = pixels ? dst : NULL;
        dst += FRAMES_ALIGN(pixels);
    }
    free(buf);
    if (!ok) {
        LV_LOG_WARN("frames: %s is damaged", path);
        frames_free(data, frames, count);
    }
    return ok;
}

void frames_free(frames_data_t *data, pack_frame_t *frames, uint16_t count)
{
    hal_bulk_free(data->block);
    free(data->offsets);
    free(data->lengths);
    memset(data, 0, sizeof *data);
    for (uint16_t i = 0; frames && i < count; i++) {
        frames[i].img.data = NULL;
    }
}

void frames_upscale(const lv_image_dsc_t *src, int32_t s, bool mirror, uint8_t *dst, lv_image_dsc_t *out)
{
    const uint32_t w = src->header.w, h = src->header.h, dw = w * s, dh = h * s;
    const uint16_t *color = (const uint16_t *)src->data;
    const uint8_t *alpha = src->data + (size_t)w * h * 2;
    uint16_t *dcolor = (uint16_t *)dst;
    uint8_t *dalpha = dst + (size_t)dw * dh * 2;
    for (uint32_t y = 0; y < h; y++) {
        uint16_t *crow = dcolor + (size_t)y * s * dw;
        uint8_t *arow = dalpha + (size_t)y * s * dw;
        for (uint32_t x = 0; x < w; x++) {
            const uint32_t sx = mirror ? w - 1 - x : x;
            for (int32_t k = 0; k < s; k++) {
                crow[x * s + k] = color[y * w + sx];
                arow[x * s + k] = alpha[y * w + sx];
            }
        }
        for (int32_t k = 1; k < s; k++) {
            memcpy(crow + (size_t)k * dw, crow, dw * 2);
            memcpy(arow + (size_t)k * dw, arow, dw);
        }
    }
    *out = *src;
    out->header.w = dw;
    out->header.h = dh;
    out->header.stride = dw * 2;
    out->data_size = dw * dh * BYTES_PER_PIXEL;
    out->data = dst;
}

lv_obj_t *frames_image_create(lv_obj_t *parent, int32_t scale, bool nearest)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_obj_set_clickable(img, false);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_image_set_pivot(img, 0, 0);
    lv_image_set_scale(img, LV_SCALE_NONE * scale);
    lv_image_set_antialias(img, !nearest);
    return img;
}

void frames_image_show(lv_obj_t *img, const lv_image_dsc_t *src, int32_t scale)
{
    lv_image_set_src(img, src);
    lv_obj_set_size(img, src->header.w * scale, src->header.h * scale);
}

bool frames_decode(const frames_data_t *data, const pack_frame_t *frames, uint16_t i, uint8_t *dst)
{
    const pack_frame_t *f = &frames[i];
    return lz4_decode(data->block + data->offsets[i], data->lengths[i], dst, f->img.data_size);
}
