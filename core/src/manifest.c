#include "manifest.h"

#include <stdio.h>
#include <stdlib.h>

#include "frames.h"
#include "lvgl.h"

#define MANIFEST_MAX (256 * 1024)

cJSON *manifest_read(const char *dir)
{
    char path[PACK_PATH_MAX + 16];
    if (snprintf(path, sizeof path, "%s/manifest.json", dir) >= (int)sizeof path) {
        return NULL;
    }
    size_t len = 0;
    char *text = (char *)frames_read_file(path, MANIFEST_MAX, &len);
    if (!text) {
        LV_LOG_WARN("manifest: cannot read %s", path);
        return NULL;
    }
    cJSON *root = cJSON_ParseWithLength(text, len);
    free(text);
    return root;
}

bool manifest_name_copy(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    for (; src && src[n]; n++) {
        const char c = src[n];
        if (n + 1 >= cap || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
        dst[n] = c;
    }
    dst[n] = 0;
    return n > 0;
}

const cJSON *manifest_field(const cJSON *obj, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}

bool manifest_name(char *dst, size_t cap, const cJSON *item)
{
    return cJSON_IsString(item) && manifest_name_copy(dst, cap, item->valuestring);
}

bool manifest_int(const cJSON *item, int32_t min, int32_t max, int32_t *out)
{
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max) {
        return false;
    }
    *out = (int32_t)item->valuedouble;
    return true;
}

bool manifest_number(const cJSON *item, float min, float max, float *out)
{
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max) {
        return false;
    }
    *out = (float)item->valuedouble;
    return true;
}

bool manifest_ints(const cJSON *arr, int count, int32_t min, int32_t max, int32_t *out)
{
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != count) {
        return false;
    }
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, arr) {
        if (!manifest_int(item, min, max, &out[i++])) {
            return false;
        }
    }
    return true;
}
