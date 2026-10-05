#include "hal_sim.h"

#include <stdio.h>
#include <stdlib.h>

#include "pocketpal/hal.h"

static char save_dir[512];

void hal_sim_init(const char *storage_dir)
{
    snprintf(save_dir, sizeof save_dir, "%s", storage_dir);
}

void *hal_bulk_alloc(size_t size)
{
    return malloc(size);
}

void hal_bulk_free(void *ptr)
{
    free(ptr);
}

static bool save_path(char *path, size_t cap, const char *key)
{
    return snprintf(path, cap, "%s/save_%s.bin", save_dir, key) < (int)cap;
}

bool hal_save(const char *key, const void *data, size_t len)
{
    char path[600];
    FILE *f = save_path(path, sizeof path, key) ? fopen(path, "wb") : NULL;
    if (!f) {
        return false;
    }
    const bool ok = fwrite(data, 1, len, f) == len;
    return fclose(f) == 0 && ok;
}

size_t hal_load(const char *key, void *data, size_t cap)
{
    char path[600];
    FILE *f = save_path(path, sizeof path, key) ? fopen(path, "rb") : NULL;
    if (!f) {
        return 0;
    }
    const size_t len = fread(data, 1, cap, f);
    const bool fits = fgetc(f) == EOF;
    fclose(f);
    return fits ? len : 0;
}

void hal_screen_set(bool on)
{
    (void)on;
}
