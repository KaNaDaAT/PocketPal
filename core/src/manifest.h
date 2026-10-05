#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"

/* Helpers for reading compiled manifests. Manifests can come from anywhere (Wi-Fi uploads), so
 * every reader checks types and ranges. */

/** Parses <dir>/manifest.json. NULL if it is missing or not JSON. */
cJSON *manifest_read(const char *dir);

/** Names end up in file paths, so only lowercase letters, digits and underscores get through. */
bool manifest_name_copy(char *dst, size_t cap, const char *src);

const cJSON *manifest_field(const cJSON *obj, const char *key);
bool manifest_name(char *dst, size_t cap, const cJSON *item);
bool manifest_int(const cJSON *item, int32_t min, int32_t max, int32_t *out);
bool manifest_number(const cJSON *item, float min, float max, float *out);
/** Reads an array of exactly `count` integers. */
bool manifest_ints(const cJSON *arr, int count, int32_t min, int32_t max, int32_t *out);
