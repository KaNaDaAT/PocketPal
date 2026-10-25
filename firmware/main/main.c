#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board_input.h"
#include "console.h"
#include "bsp/esp-bsp.h"
#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "pocketpal/app.h"

#define PACKS_ROOT "/sdcard/packs"
#define STAGING_ROOT "/sdcard/.pocketpal/staging"
#define ASSETS_LABEL "assets"
#define ASSETS_MOUNT "/assets"
#define PACK_ID_BUFFER_SIZE 256
#define PATH_BUFFER_SIZE 256
#define LVGL_STACK_BYTES (16 * 1024) /* pack loading and menus run in LVGL timers */

static const char *TAG = "pocketpal";

static char active_storage_root[128] = BSP_SD_MOUNT_POINT;
static char active_packs_root[256] = PACKS_ROOT;
static char active_staging_root[256] = STAGING_ROOT;

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static bool path_join(char *dst, size_t dst_size, const char *lhs, const char *rhs)
{
    if (dst_size == 0) {
        return false;
    }
    size_t lhs_len = strlen(lhs);
    size_t rhs_len = strlen(rhs);
    if (lhs_len + rhs_len + 2 > dst_size) {
        return false;
    }
    memcpy(dst, lhs, lhs_len);
    dst[lhs_len] = '/';
    memcpy(dst + lhs_len + 1, rhs, rhs_len + 1);
    return true;
}

/** Mounts the LittleFS assets partition, which `studio flash` fills over USB. An unformatted one is formatted. */
static bool assets_mount(void)
{
    const esp_vfs_littlefs_conf_t conf = {
        .base_path = ASSETS_MOUNT,
        .partition_label = ASSETS_LABEL,
        .format_if_mount_failed = true,
    };
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "assets partition: %s", esp_err_to_name(err));
        return false;
    }
    size_t total = 0, used = 0;
    esp_littlefs_info(ASSETS_LABEL, &total, &used);
    ESP_LOGI(TAG, "assets partition: %u of %u KB used", (unsigned)(used / 1024), (unsigned)(total / 1024));
    return true;
}

static bool has_packs(const char *root)
{
    char path[PATH_BUFFER_SIZE];
    DIR *dir = path_join(path, sizeof path, root, "packs") ? opendir(path) : NULL;
    if (dir) {
        closedir(dir);
    }
    return dir != NULL;
}

/** The SD card if one is in, unless it has no packs and the assets partition does. */
static void select_storage_root(void)
{
    const bool sd = bsp_sdcard_mount() == ESP_OK;
    const bool assets = assets_mount();
    const bool use_sd = sd && (!assets || has_packs(BSP_SD_MOUNT_POINT) || !has_packs(ASSETS_MOUNT));
    snprintf(active_storage_root, sizeof active_storage_root, "%s", use_sd || !assets ? BSP_SD_MOUNT_POINT : ASSETS_MOUNT);
    snprintf(active_packs_root, sizeof active_packs_root, "%s/packs", active_storage_root);
    snprintf(active_staging_root, sizeof active_staging_root, "%s/.pocketpal/staging", active_storage_root);
    ESP_LOGI(TAG, "packs from %s", active_packs_root);
}

static bool path_extend(char *dst, size_t dst_size, const char *base, const char *suffix)
{
    size_t base_len = strlen(base);
    size_t suffix_len = strlen(suffix);
    if (base_len + suffix_len + 1 > dst_size) {
        return false;
    }
    memcpy(dst, base, base_len);
    memcpy(dst + base_len, suffix, suffix_len + 1);
    return true;
}

static bool delete_tree(const char *path)
{
    DIR *dir = opendir(path);
    if (!dir) {
        return unlink(path) == 0 || errno == ENOENT;
    }
    struct dirent *entry;
    bool ok = true;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char child[PATH_BUFFER_SIZE];
        if (!path_join(child, sizeof child, path, entry->d_name)) {
            ok = false;
            break;
        }
        ok = delete_tree(child) && ok;
    }
    closedir(dir);
    return ok && rmdir(path) == 0;
}

static bool ensure_dir(const char *path)
{
    char tmp[PATH_BUFFER_SIZE];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (tmp[0] != '\0' && !file_exists(tmp)) {
                if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
                    return false;
                }
            }
            *p = '/';
        }
    }
    if (!file_exists(tmp)) {
        if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
            return false;
        }
    }
    return true;
}

static bool ensure_parent_dir(const char *path)
{
    char tmp[PATH_BUFFER_SIZE];
    snprintf(tmp, sizeof tmp, "%s", path);
    char *slash = strrchr(tmp, '/');
    if (!slash || slash == tmp) {
        return true;
    }
    *slash = '\0';
    return ensure_dir(tmp);
}

static void url_decode(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    while (*in && n + 1 < cap) {
        if (*in == '%' && in[1] && in[2] && isxdigit((unsigned char)in[1]) && isxdigit((unsigned char)in[2])) {
            char hex[3] = {in[1], in[2], '\0'};
            char ch = (char)strtol(hex, NULL, 16);
            out[n++] = ch;
            in += 3;
            continue;
        }
        out[n++] = *in++;
    }
    out[n] = '\0';
}

static bool parse_pack_id(const char *uri, char *pack_id, size_t pack_cap)
{
    const char *prefix = "/api/packs/";
    const char *start = strstr(uri, prefix);
    if (!start) {
        return false;
    }
    start += strlen(prefix);
    const char *end = start;
    while (*end && *end != '/' && *end != '?' && *end != '#') {
        end++;
    }
    const size_t len = (size_t)(end - start);
    if (len == 0 || len >= pack_cap) {
        return false;
    }
    memcpy(pack_id, start, len);
    pack_id[len] = '\0';
    return true;
}

static bool parse_upload_path(const char *uri, char *pack_id, size_t pack_cap, char *rel_path, size_t rel_cap)
{
    const char *files = strstr(uri, "/files/");
    if (!files || !parse_pack_id(uri, pack_id, pack_cap)) {
        return false;
    }
    files += strlen("/files/");
    if (*files == '\0') {
        return false;
    }
    char decoded[PATH_BUFFER_SIZE];
    snprintf(decoded, sizeof decoded, "%s", files);
    url_decode(rel_path, rel_cap, decoded);
    return rel_path[0] != '\0' && strstr(rel_path, "..") == NULL;
}

static esp_err_t send_json(httpd_req_t *req, const char *payload)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, payload, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t pack_info_handler(httpd_req_t *req)
{
    static char json[1024];
    char *p = json;
    size_t left = sizeof json;
    int written = snprintf(p, left, "{\"version\":\"0.1.0\",\"storage\":\"%s\",\"packs\":[", active_storage_root);
    if (written < 0 || (size_t)written >= left) {
        return send_json(req, "{\"error\":\"internal error\"}");
    }
    p += written;
    left -= (size_t)written;

    DIR *dir = opendir(active_packs_root);
    if (!dir) {
        snprintf(p, left, "]}");
        return send_json(req, json);
    }

    bool first = true;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char pack_dir[PATH_BUFFER_SIZE];
        if (!path_join(pack_dir, sizeof pack_dir, active_packs_root, entry->d_name)) {
            continue;
        }
        pack_info_t info;
        if (!pack_peek(pack_dir, &info)) {
            continue;
        }
        if (!first) {
            if (snprintf(p, left, ",") >= (int)left) {
                break;
            }
            p += 1;
            left -= 1;
        }
        const int n = snprintf(p, left, "\"%s\"", entry->d_name);
        if (n < 0 || (size_t)n >= left) {
            break;
        }
        p += n;
        left -= (size_t)n;
        first = false;
    }
    closedir(dir);
    snprintf(p, left, "]}");
    return send_json(req, json);
}

static esp_err_t pack_list_handler(httpd_req_t *req)
{
    static char json[1024];
    char *p = json;
    size_t left = sizeof json;
    int written = snprintf(p, left, "[");
    if (written < 0 || (size_t)written >= left) {
        return send_json(req, "[]");
    }
    p += written;
    left -= (size_t)written;

    DIR *dir = opendir(active_packs_root);
    if (!dir) {
        snprintf(p, left, "]");
        return send_json(req, json);
    }

    bool first = true;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char pack_dir[PATH_BUFFER_SIZE];
        if (!path_join(pack_dir, sizeof pack_dir, active_packs_root, entry->d_name)) {
            continue;
        }
        pack_info_t info;
        if (!pack_peek(pack_dir, &info)) {
            continue;
        }
        if (!first) {
            if (snprintf(p, left, ",") >= (int)left) {
                break;
            }
            p += 1;
            left -= 1;
        }
        const int n = snprintf(p, left, "\"%s\"", entry->d_name);
        if (n < 0 || (size_t)n >= left) {
            break;
        }
        p += n;
        left -= (size_t)n;
        first = false;
    }
    closedir(dir);
    snprintf(p, left, "]");
    return send_json(req, json);
}

static esp_err_t pack_upload_handler(httpd_req_t *req)
{
    char pack_id[PACK_ID_BUFFER_SIZE];
    char rel_path[PATH_BUFFER_SIZE];
    if (!parse_upload_path(req->uri, pack_id, sizeof pack_id, rel_path, sizeof rel_path)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"bad upload path\"}");
    }

    char staging_dir[PATH_BUFFER_SIZE];
    if (!path_join(staging_dir, sizeof staging_dir, active_staging_root, pack_id)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"staging path too long\"}");
    }
    if (!ensure_dir(staging_dir)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot create staging dir\"}");
    }

    char target_path[PATH_BUFFER_SIZE];
    if (!path_join(target_path, sizeof target_path, staging_dir, rel_path)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"target path too long\"}");
    }
    if (!ensure_parent_dir(target_path)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot create file dir\"}");
    }

    FILE *file = fopen(target_path, "wb");
    if (!file) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot open upload target\"}");
    }

    char buffer[512];
    int received = 0;
    while ((received = httpd_req_recv(req, buffer, sizeof buffer)) > 0) {
        if (fwrite(buffer, 1, (size_t)received, file) != (size_t)received) {
            fclose(file);
            httpd_resp_set_status(req, "500 Internal Server Error");
            return send_json(req, "{\"error\":\"upload write failed\"}");
        }
    }
    fclose(file);

    if (received < 0) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"upload read failed\"}");
    }

    return send_json(req, "{\"ok\":true}");
}

static esp_err_t pack_commit_handler(httpd_req_t *req)
{
    char pack_id[PACK_ID_BUFFER_SIZE];
    if (!parse_pack_id(req->uri, pack_id, sizeof pack_id)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"bad pack id\"}");
    }

    char staging_dir[PATH_BUFFER_SIZE];
    if (!path_join(staging_dir, sizeof staging_dir, active_staging_root, pack_id)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"staging path too long\"}");
    }
    if (!file_exists(staging_dir)) {
        httpd_resp_set_status(req, "404 Not Found");
        return send_json(req, "{\"error\":\"no staged pack\"}");
    }

    char manifest_path[PATH_BUFFER_SIZE];
    if (!path_extend(manifest_path, sizeof manifest_path, staging_dir, "/manifest.json")) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"manifest path too long\"}");
    }
    if (!file_exists(manifest_path)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"staged pack is missing manifest.json\"}");
    }

    char *text = NULL;
    size_t len = 0;
    FILE *manifest = fopen(manifest_path, "rb");
    if (!manifest) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot read manifest\"}");
    }
    fseek(manifest, 0, SEEK_END);
    len = (size_t)ftell(manifest);
    rewind(manifest);
    text = malloc(len + 1);
    if (!text) {
        fclose(manifest);
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"out of memory\"}");
    }
    if (fread(text, 1, len, manifest) != len) {
        free(text);
        fclose(manifest);
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot load manifest\"}");
    }
    text[len] = '\0';
    fclose(manifest);

    cJSON *root = cJSON_Parse(text);
    free(text);
    if (!root) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"manifest is not valid JSON\"}");
    }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    const bool ok_type = cJSON_IsString(type) && (strcmp(type->valuestring, "character") == 0 || strcmp(type->valuestring, "scene") == 0);
    const bool ok_id = cJSON_IsString(id) && strcmp(id->valuestring, pack_id) == 0;
    cJSON_Delete(root);
    if (!ok_type || !ok_id) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"manifest does not describe this pack\"}");
    }

    char live_dir[PATH_BUFFER_SIZE];
    if (!path_join(live_dir, sizeof live_dir, active_packs_root, pack_id)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"live path too long\"}");
    }
    if (file_exists(live_dir) && !delete_tree(live_dir)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot replace existing pack\"}");
    }
    if (rename(staging_dir, live_dir) != 0) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot install pack\"}");
    }

    pack_info_t info;
    if (!pack_peek(live_dir, &info)) {
        delete_tree(live_dir);
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"installed pack is invalid\"}");
    }

    pack_t *pack = pack_load(live_dir, NULL);
    if (!pack) {
        delete_tree(live_dir);
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"pack failed to load\"}");
    }
    pack_free(pack);

    return send_json(req, "{\"ok\":true}");
}

static esp_err_t pack_delete_handler(httpd_req_t *req)
{
    char pack_id[64];
    if (!parse_pack_id(req->uri, pack_id, sizeof pack_id)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"error\":\"bad pack id\"}");
    }

    char pack_dir[PATH_BUFFER_SIZE];
    if (!path_join(pack_dir, sizeof pack_dir, active_packs_root, pack_id)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"pack path too long\"}");
    }
    if (!file_exists(pack_dir)) {
        httpd_resp_set_status(req, "404 Not Found");
        return send_json(req, "{\"error\":\"pack not found\"}");
    }
    if (!delete_tree(pack_dir)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return send_json(req, "{\"error\":\"cannot remove pack\"}");
    }
    return send_json(req, "{\"ok\":true}");
}

static void init_app(void)
{
    app_config_t config = {
        .storage_dir = active_storage_root,
        .pack_options = {PACK_KEEP_AUTO, PACK_FORM_AUTO, PACK_DEFAULT_BUDGET},
    };
    app_create(&config);
}

static esp_err_t settings_handler(httpd_req_t *req)
{
    return send_json(req, "{\"keep\":\"auto\",\"form\":\"auto\",\"budget_kb\":4096}");
}

static esp_err_t info_get_handler(httpd_req_t *req)
{
    return pack_info_handler(req);
}

static esp_err_t list_get_handler(httpd_req_t *req)
{
    return pack_list_handler(req);
}

static esp_err_t upload_put_handler(httpd_req_t *req)
{
    return pack_upload_handler(req);
}

static esp_err_t commit_post_handler(httpd_req_t *req)
{
    return pack_commit_handler(req);
}

static esp_err_t delete_pack_handler(httpd_req_t *req)
{
    return pack_delete_handler(req);
}

static esp_err_t settings_get_handler(httpd_req_t *req)
{
    return settings_handler(req);
}

static esp_err_t settings_put_handler(httpd_req_t *req)
{
    return settings_handler(req);
}

static void start_http_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.lru_purge_enable = true;
    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "failed to start HTTP server");
        return;
    }

    httpd_uri_t uris[] = {
        { .uri = "/api/info", .method = HTTP_GET, .handler = info_get_handler },
        { .uri = "/api/packs", .method = HTTP_GET, .handler = list_get_handler },
        { .uri = "/api/packs/*/files/*", .method = HTTP_PUT, .handler = upload_put_handler },
        { .uri = "/api/packs/*/commit", .method = HTTP_POST, .handler = commit_post_handler },
        { .uri = "/api/packs/*", .method = HTTP_DELETE, .handler = delete_pack_handler },
        { .uri = "/api/settings", .method = HTTP_GET, .handler = settings_get_handler },
        { .uri = "/api/settings", .method = HTTP_PUT, .handler = settings_put_handler },
    };

    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) {
        if (httpd_register_uri_handler(server, &uris[i]) != ESP_OK) {
            ESP_LOGE(TAG, "failed to register %s", uris[i].uri);
        }
    }
    ESP_LOGI(TAG, "HTTP server is running on port 80");
}

static void nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static bool net_stack_init(void)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(err));
        return false;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_event_loop_create_default failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

void app_main(void)
{
    nvs_init();
    bsp_display_cfg_t display = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        .rotation = ESP_LV_ADAPTER_ROTATE_0,
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
        .touch_flags = {.swap_xy = 0, .mirror_x = 1, .mirror_y = 1},
    };
    display.lv_adapter_cfg.task_stack_size = LVGL_STACK_BYTES;
    lv_display_t *screen = bsp_display_start_with_config(&display);
    if (!screen) {
        ESP_LOGE(TAG, "display start failed");
        return;
    }
    if (bsp_display_lock(-1) != ESP_OK) {
        ESP_LOGE(TAG, "display lock failed");
        return;
    }
    select_storage_root();
    if (!ensure_dir(active_packs_root)) {
        ESP_LOGW(TAG, "packs directory is not ready: %s", active_packs_root);
    }
    if (!ensure_dir(active_staging_root)) {
        ESP_LOGW(TAG, "staging directory is not ready: %s", active_staging_root);
    }
    if (net_stack_init()) {
        start_http_server();
    }
    /* The clock starts at 1970 until the RTC is read in M4. Core treats an unset clock as daytime. */
    init_app();
    console_start(screen);
    bsp_display_unlock();
    board_input_start();
}
