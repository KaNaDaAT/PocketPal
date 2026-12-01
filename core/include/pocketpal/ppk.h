#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Where ppk_install unpacks, inside a storage folder. */
#define PPK_STAGING ".pocketpal/staging/ppk"

/* A .ppk file is one compiled pack in a zip archive, stored without compression. See
 * docs/pack-format.md. */

/**
 * Unpacks the .ppk at `path` into `packs_dir`/<id>, replacing an installed pack with the same id.
 * It unpacks into `staging_dir` first and only swaps the pack in once every file checks out, so a
 * broken file leaves the installed packs alone. `staging_dir` is created and removed as needed.
 * Writes the pack id to `id` and, on failure, a short reason to `err`. Either may be NULL.
 */
bool ppk_install(const char *path, const char *packs_dir, const char *staging_dir, char *id, size_t id_cap,
                 char *err, size_t err_cap);

/**
 * Installs every .ppk file in `packs_dir`. Installed files are deleted, and broken ones renamed to
 * <name>.ppk.bad so they are not tried again. Returns how many were installed.
 */
int ppk_install_all(const char *packs_dir, const char *staging_dir);

#ifdef __cplusplus
}
#endif
