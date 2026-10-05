#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Decodes one raw LZ4 block. Fails on malformed input or when the output is not exactly dst_len bytes. */
bool lz4_decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);
