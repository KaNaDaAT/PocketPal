#include "png_write.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STORED_BLOCK_MAX 65535u

static uint32_t crc_table[256];

static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) {
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        crc_table[n] = c;
    }
}

static uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n)
{
    while (n--) {
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    }
    return crc;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static bool chunk_write(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
    uint8_t head[8];
    uint8_t tail[4];
    put_be32(head, len);
    memcpy(head + 4, type, 4);
    put_be32(tail, crc_update(crc_update(0xFFFFFFFFu, head + 4, 4), data, len) ^ 0xFFFFFFFFu);
    return fwrite(head, 1, 8, f) == 8 && fwrite(data, 1, len, f) == len && fwrite(tail, 1, 4, f) == 4;
}

/** Wraps raw bytes in a zlib stream of stored (uncompressed) deflate blocks. */
static uint8_t *zlib_store(const uint8_t *raw, size_t raw_len, size_t *out_len)
{
    const size_t blocks = (raw_len + STORED_BLOCK_MAX - 1) / STORED_BLOCK_MAX;
    uint8_t *z = malloc(2 + raw_len + blocks * 5 + 4);
    if (!z) {
        return NULL;
    }
    uint8_t *p = z;
    *p++ = 0x78;
    *p++ = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t off = 0; off < raw_len;) {
        const size_t n = raw_len - off < STORED_BLOCK_MAX ? raw_len - off : STORED_BLOCK_MAX;
        *p++ = off + n == raw_len;
        *p++ = (uint8_t)n;
        *p++ = (uint8_t)(n >> 8);
        *p++ = (uint8_t)~n;
        *p++ = (uint8_t)(~n >> 8);
        memcpy(p, raw + off, n);
        p += n;
        for (size_t i = 0; i < n; i++) {
            a = (a + raw[off + i]) % 65521;
            b = (b + a) % 65521;
        }
        off += n;
    }
    put_be32(p, (b << 16) | a);
    *out_len = (size_t)(p + 4 - z);
    return z;
}

bool png_write(const char *path, const uint8_t *bgr, uint32_t w, uint32_t h, uint32_t stride, bool round)
{
    static bool crc_ready;
    if (!crc_ready) {
        crc_init();
        crc_ready = true;
    }

    const size_t line = 1 + (size_t)w * 3;
    uint8_t *raw = malloc(line * h);
    if (!raw) {
        return false;
    }
    const float r = (w < h ? w : h) / 2.0f;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *src = bgr + (size_t)y * stride;
        uint8_t *dst = raw + y * line;
        *dst++ = 0;
        for (uint32_t x = 0; x < w; x++, src += 3, dst += 3) {
            const float dx = x + 0.5f - w / 2.0f;
            const float dy = y + 0.5f - h / 2.0f;
            const bool inside = !round || dx * dx + dy * dy <= r * r;
            dst[0] = inside ? src[2] : 0;
            dst[1] = inside ? src[1] : 0;
            dst[2] = inside ? src[0] : 0;
        }
    }

    size_t z_len = 0;
    uint8_t *z = zlib_store(raw, line * h, &z_len);
    free(raw);
    if (!z) {
        return false;
    }

    uint8_t ihdr[13] = {0};
    put_be32(ihdr, w);
    put_be32(ihdr + 4, h);
    ihdr[8] = 8;
    ihdr[9] = 2;

    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(signature, 1, 8, f) == 8 && chunk_write(f, "IHDR", ihdr, sizeof ihdr) &&
              chunk_write(f, "IDAT", z, (uint32_t)z_len) && chunk_write(f, "IEND", NULL, 0);
    if (f) {
        ok = fclose(f) == 0 && ok;
    }
    free(z);
    return ok;
}
