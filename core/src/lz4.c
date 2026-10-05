#include "lz4.h"

#include <string.h>

#define MIN_MATCH 4

/** Reads the extra length bytes that follow a 15 in a token nibble. */
static bool read_length(const uint8_t **ip, const uint8_t *end, size_t *len)
{
    uint8_t b;
    do {
        if (*ip >= end) {
            return false;
        }
        b = *(*ip)++;
        *len += b;
    } while (b == 255);
    return true;
}

bool lz4_decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len)
{
    const uint8_t *ip = src;
    const uint8_t *const iend = src + src_len;
    uint8_t *op = dst;
    uint8_t *const oend = dst + dst_len;

    while (ip < iend) {
        const uint8_t token = *ip++;
        size_t lit = token >> 4;
        if (lit == 15 && !read_length(&ip, iend, &lit)) {
            return false;
        }
        if ((size_t)(iend - ip) < lit || (size_t)(oend - op) < lit) {
            return false;
        }
        memcpy(op, ip, lit);
        ip += lit;
        op += lit;
        if (ip == iend) {
            break;
        }

        if (iend - ip < 2) {
            return false;
        }
        const size_t offset = (size_t)ip[0] | (size_t)ip[1] << 8;
        ip += 2;
        if (offset == 0 || offset > (size_t)(op - dst)) {
            return false;
        }
        size_t len = token & 15;
        if (len == 15 && !read_length(&ip, iend, &len)) {
            return false;
        }
        len += MIN_MATCH;
        if ((size_t)(oend - op) < len) {
            return false;
        }
        const uint8_t *match = op - offset;
        if (offset >= len) {
            memcpy(op, match, len);
            op += len;
        } else {
            while (len--) {
                *op++ = *match++;
            }
        }
    }
    return op == oend;
}
