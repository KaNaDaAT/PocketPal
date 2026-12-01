#include "pocketpal/ppk.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cJSON.h"
#include "lvgl.h"
#include "manifest.h"
#include "pocketpal/pack.h"

#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#else
#define make_dir(path) mkdir(path, 0777)
#endif

#define PATH_CAP PACK_PATH_MAX
#define NAME_CAP 128
#define CHUNK 4096
#define LOCAL_HEADER 0x04034b50u
#define CENTRAL_HEADER 0x02014b50u
#define END_RECORD 0x06054b50u

static uint32_t crc_table[256];

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    if (!crc_table[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            crc_table[i] = c;
        }
    }
    crc = ~crc;
    while (len--) {
        crc = crc_table[(crc ^ *data++) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

static void fail(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || !cap) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    vsnprintf(err, cap, fmt, args);
    va_end(args);
}

static bool is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static bool remove_tree(const char *path)
{
    if (!is_dir(path)) {
        return remove(path) == 0 || errno == ENOENT;
    }
    DIR *dir = opendir(path);
    if (!dir) {
        return false;
    }
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
            continue;
        }
        char child[PATH_CAP];
        ok = snprintf(child, sizeof child, "%s/%s", path, e->d_name) < (int)sizeof child && remove_tree(child) && ok;
    }
    closedir(dir);
    return ok && rmdir(path) == 0;
}

/** Creates `path` and its parents, or the parents only when `parents_only`. */
static bool make_dirs(const char *path, bool parents_only)
{
    char tmp[PATH_CAP];
    if (snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) {
        return false;
    }
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (!is_dir(tmp) && make_dir(tmp) != 0 && errno != EEXIST) {
                return false;
            }
            *p = '/';
        }
    }
    return parents_only || is_dir(tmp) || make_dir(tmp) == 0 || errno == EEXIST;
}

/** Relative paths only, made of the characters pack files use, with no empty, "." or ".." parts. */
static bool name_ok(const char *name)
{
    if (!*name || *name == '/') {
        return false;
    }
    for (const char *p = name; *p; p++) {
        const char c = *p;
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                           c == '-' || c == '.' || c == '/';
        if (!plain || (c == '/' && p[1] == '/')) {
            return false;
        }
    }
    for (const char *part = name; part;) {
        const char *slash = strchr(part, '/');
        const size_t len = slash ? (size_t)(slash - part) : strlen(part);
        if ((len == 1 && part[0] == '.') || (len == 2 && part[0] == '.' && part[1] == '.')) {
            return false;
        }
        part = slash ? slash + 1 : NULL;
    }
    return true;
}

static bool id_ok(const char *id)
{
    const size_t len = strlen(id);
    if (len == 0 || len >= PACK_NAME_MAX) {
        return false;
    }
    for (const char *p = id; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) {
            return false;
        }
    }
    return true;
}

static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | le16(p + 2) << 16;
}

/** Copies `size` bytes from `in` to a new file at `path` and checks them against `crc`. */
static bool extract(FILE *in, const char *path, uint32_t size, uint32_t crc, uint8_t *buf)
{
    FILE *out = fopen(path, "wb");
    if (!out) {
        return false;
    }
    uint32_t got = 0;
    bool ok = true;
    while (ok && size) {
        const size_t n = size < CHUNK ? size : CHUNK;
        ok = fread(buf, 1, n, in) == n && fwrite(buf, 1, n, out) == n;
        got = crc32_update(got, buf, n);
        size -= (uint32_t)n;
    }
    ok = fclose(out) == 0 && ok;
    return ok && got == crc;
}

/** Unpacks every entry of the archive into `dir`. */
static bool unpack(FILE *in, const char *dir, char *err, size_t err_cap)
{
    uint8_t *buf = malloc(CHUNK);
    if (!buf) {
        fail(err, err_cap, "out of memory");
        return false;
    }
    bool ok = true;
    int files = 0;
    for (;;) {
        uint8_t h[30];
        if (fread(h, 1, 4, in) != 4) {
            ok = files > 0;
            if (!ok) {
                fail(err, err_cap, "not a .ppk file");
            }
            break;
        }
        const uint32_t sig = le32(h);
        if (sig == CENTRAL_HEADER || sig == END_RECORD) {
            break;
        }
        if (sig != LOCAL_HEADER || fread(h + 4, 1, 26, in) != 26) {
            fail(err, err_cap, "not a .ppk file");
            ok = false;
            break;
        }
        const uint32_t flags = le16(h + 6), method = le16(h + 8), crc = le32(h + 14);
        const uint32_t packed = le32(h + 18), size = le32(h + 22);
        const uint32_t name_len = le16(h + 26), extra_len = le16(h + 28);
        char name[NAME_CAP];
        if (name_len == 0 || name_len >= sizeof name || fread(name, 1, name_len, in) != name_len) {
            fail(err, err_cap, "bad file name in archive");
            ok = false;
            break;
        }
        name[name_len] = '\0';
        if (method != 0 || (flags & 0x9) || packed != size || size == 0xFFFFFFFFu) {
            fail(err, err_cap, "%s is compressed, the .ppk must store files as they are", name);
            ok = false;
            break;
        }
        if (fseek(in, (long)extra_len, SEEK_CUR) != 0) {
            fail(err, err_cap, "archive is cut short");
            ok = false;
            break;
        }
        const bool folder = name[name_len - 1] == '/';
        if (folder) {
            name[name_len - 1] = '\0';
        }
        char path[PATH_CAP];
        if (!name_ok(name) || snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) {
            fail(err, err_cap, "unsafe file name %s", name);
            ok = false;
            break;
        }
        if (folder) {
            ok = size == 0 && make_dirs(path, false);
        } else {
            ok = make_dirs(path, true) && extract(in, path, size, crc, buf);
            files++;
        }
        if (!ok) {
            fail(err, err_cap, "%s is damaged or the card is full", name);
            break;
        }
    }
    free(buf);
    return ok;
}

bool ppk_install(const char *path, const char *packs_dir, const char *staging_dir, char *id, size_t id_cap,
                 char *err, size_t err_cap)
{
    if (id && id_cap) {
        id[0] = '\0';
    }
    FILE *in = fopen(path, "rb");
    if (!in) {
        fail(err, err_cap, "cannot open %s", path);
        return false;
    }
    if (exists(staging_dir) && !remove_tree(staging_dir)) {
        fclose(in);
        fail(err, err_cap, "cannot clear %s", staging_dir);
        return false;
    }
    if (!make_dirs(staging_dir, false)) {
        fclose(in);
        fail(err, err_cap, "cannot create %s", staging_dir);
        return false;
    }
    bool ok = unpack(in, staging_dir, err, err_cap);
    fclose(in);

    char pack_id[PACK_NAME_MAX] = "";
    if (ok) {
        cJSON *manifest = manifest_read(staging_dir);
        const cJSON *field = manifest_field(manifest, "id");
        ok = cJSON_IsString(field) && id_ok(field->valuestring);
        if (ok) {
            snprintf(pack_id, sizeof pack_id, "%s", field->valuestring);
        }
        cJSON_Delete(manifest);
        pack_info_t info;
        ok = ok && pack_peek(staging_dir, &info) &&
             (strcmp(info.type, "character") == 0 || strcmp(info.type, "scene") == 0);
        if (!ok) {
            fail(err, err_cap, "manifest.json is missing or does not describe a pack");
        }
    }
    char live[PATH_CAP];
    if (ok && snprintf(live, sizeof live, "%s/%s", packs_dir, pack_id) >= (int)sizeof live) {
        fail(err, err_cap, "path too long");
        ok = false;
    }
    if (ok && exists(live) && !remove_tree(live)) {
        fail(err, err_cap, "cannot replace the installed %s", pack_id);
        ok = false;
    }
    if (ok && (!make_dirs(packs_dir, false) || rename(staging_dir, live) != 0)) {
        fail(err, err_cap, "cannot move %s into place", pack_id);
        ok = false;
    }
    if (!ok) {
        remove_tree(staging_dir);
        return false;
    }
    if (id && id_cap) {
        snprintf(id, id_cap, "%s", pack_id);
    }
    return true;
}

int ppk_install_all(const char *packs_dir, const char *staging_dir)
{
    DIR *dir = opendir(packs_dir);
    if (!dir) {
        return 0;
    }
    char found[16][NAME_CAP];
    int count = 0;
    struct dirent *e;
    while ((e = readdir(dir)) && count < (int)(sizeof found / sizeof found[0])) {
        const size_t len = strlen(e->d_name);
        if (len > 4 && len < NAME_CAP && strcmp(e->d_name + len - 4, ".ppk") == 0) {
            memcpy(found[count++], e->d_name, len + 1);
        }
    }
    closedir(dir);

    int installed = 0;
    for (int i = 0; i < count; i++) {
        char path[PATH_CAP];
        if (snprintf(path, sizeof path, "%s/%s", packs_dir, found[i]) >= (int)sizeof path) {
            continue;
        }
        char id[PACK_NAME_MAX], err[96];
        if (ppk_install(path, packs_dir, staging_dir, id, sizeof id, err, sizeof err)) {
            remove(path);
            LV_LOG_USER("installed %s from %s", id, found[i]);
            installed++;
        } else {
            char bad[PATH_CAP];
            if (snprintf(bad, sizeof bad, "%s.bad", path) < (int)sizeof bad) {
                remove(bad);
                rename(path, bad);
            }
            LV_LOG_WARN("%s: %s", found[i], err);
        }
    }
    return installed;
}
