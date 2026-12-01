/* Sync mode: a Wi-Fi hotspot with the device page and the HTTP API while the sync screen is open. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bsp/esp-bsp.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_vfs_fat.h"
#include "esp_wifi.h"
#include "files.h"
#include "lvgl.h"
#include "pocketpal/app.h"
#include "pocketpal/hal.h"
#include "pocketpal/pack.h"
#include "pocketpal/ppk.h"

#define ASSETS_LABEL "assets"
#define ADDRESS "http://192.168.4.1"
#define PATH_CAP 256
#define CHUNK 4096
#define RECV_RETRIES 5
#define SPARE_BYTES (64 * 1024)
/* Closing the sync screen stops the server from the LVGL task, which waits for a running handler. */
#define LOCK_MS 5000
#define DMA_CAPS (MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)

static const char *TAG = "sync";

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

static httpd_handle_t server;
static bool wifi_ready;
static char note[96];

static esp_err_t send_obj(httpd_req_t *req, cJSON *obj)
{
    char *text = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    httpd_resp_set_type(req, "application/json");
    const esp_err_t err = httpd_resp_sendstr(req, text ? text : "{}");
    cJSON_free(text);
    return err;
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *message)
{
    httpd_resp_set_status(req, status);
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "error", message);
    return send_obj(req, obj);
}

static bool space(const storage_t *s, uint64_t *total, uint64_t *free_bytes)
{
    if (strcmp(s->kind, "sd") == 0) {
        return esp_vfs_fat_info(s->root, total, free_bytes) == ESP_OK;
    }
    size_t t = 0, used = 0;
    if (esp_littlefs_info(ASSETS_LABEL, &t, &used) != ESP_OK) {
        return false;
    }
    *total = t;
    *free_bytes = t - used;
    return true;
}

/** Runs in the LVGL task, so pack loading gets its stack. */
static void reload_cb(void *user)
{
    LV_UNUSED(user);
    app_reload();
    app_sync_note(note);
}

/** Shows `text` on the sync screen after reloading the packs. Call with the display lock held. */
static void reload_later(const char *text)
{
    snprintf(note, sizeof note, "%s", text);
    lv_async_call(reload_cb, NULL);
}

static esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start - 1);
}

static esp_err_t info_get(httpd_req_t *req)
{
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "version", esp_app_get_description()->version);
    cJSON *list = cJSON_AddArrayToObject(obj, "storage");
    storage_t st[2];
    const int count = storage_list(st);
    for (int i = 0; i < count; i++) {
        uint64_t total = 0, free_bytes = 0;
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "kind", st[i].kind);
        if (space(&st[i], &total, &free_bytes)) {
            cJSON_AddNumberToObject(item, "total", (double)total);
            cJSON_AddNumberToObject(item, "free", (double)free_bytes);
        }
        cJSON_AddItemToArray(list, item);
    }
    return send_obj(req, obj);
}

static esp_err_t packs_get(httpd_req_t *req)
{
    cJSON *list = cJSON_CreateArray();
    storage_t st[2];
    const int count = storage_list(st);
    for (int i = 0; i < count; i++) {
        char dir_path[PATH_CAP];
        snprintf(dir_path, sizeof dir_path, "%s/packs", st[i].root);
        DIR *dir = opendir(dir_path);
        if (!dir) {
            continue;
        }
        struct dirent *e;
        while ((e = readdir(dir))) {
            char pack_dir[PATH_CAP];
            pack_info_t info;
            if (e->d_name[0] == '.' || strlen(e->d_name) >= PACK_NAME_MAX ||
                snprintf(pack_dir, sizeof pack_dir, "%s/%s", dir_path, e->d_name) >= (int)sizeof pack_dir ||
                !pack_peek(pack_dir, &info)) {
                continue;
            }
            bool shadowed = false; /* a pack on the card wins over the same id in the flash */
            const cJSON *seen;
            cJSON_ArrayForEach(seen, list) {
                shadowed |= strcmp(cJSON_GetObjectItem(seen, "id")->valuestring, e->d_name) == 0;
            }
            if (shadowed) {
                continue;
            }
            cJSON *item = cJSON_CreateObject();
            cJSON_AddStringToObject(item, "id", e->d_name);
            cJSON_AddStringToObject(item, "name", info.name);
            cJSON_AddStringToObject(item, "type", info.type);
            cJSON_AddStringToObject(item, "storage", st[i].kind);
            cJSON_AddItemToArray(list, item);
        }
        closedir(dir);
    }
    return send_obj(req, list);
}

/** Receives the request body into a file. */
static bool receive(httpd_req_t *req, const char *path)
{
    char *buf = malloc(CHUNK);
    FILE *f = buf && ensure_parent_dir(path) ? fopen(path, "wb") : NULL;
    bool ok = f != NULL;
    size_t left = req->content_len;
    int retries = 0;
    while (ok && left) {
        const int n = httpd_req_recv(req, buf, left < CHUNK ? left : CHUNK);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++retries <= RECV_RETRIES) {
            continue;
        }
        ok = n > 0 && fwrite(buf, 1, (size_t)n, f) == (size_t)n;
        left -= ok ? (size_t)n : 0;
    }
    if (f) {
        ok = fclose(f) == 0 && ok;
    }
    free(buf);
    return ok;
}

static esp_err_t install_post(httpd_req_t *req)
{
    storage_t st[2];
    if (storage_list(st) == 0) {
        return send_error(req, "500 Internal Server Error", "no storage mounted");
    }
    if (req->content_len == 0) {
        return send_error(req, "400 Bad Request", "send the .ppk file as the request body");
    }
    uint64_t total = 0, free_bytes = 0;
    if (space(&st[0], &total, &free_bytes) && free_bytes < (uint64_t)req->content_len * 2 + SPARE_BYTES) {
        return send_error(req, "507 Insufficient Storage", "not enough free space for this pack");
    }
    char upload[PATH_CAP], packs[PATH_CAP], staging[PATH_CAP];
    snprintf(upload, sizeof upload, "%s/.pocketpal/upload.ppk", st[0].root);
    snprintf(packs, sizeof packs, "%s/packs", st[0].root);
    snprintf(staging, sizeof staging, "%s/" PPK_STAGING, st[0].root);
    if (!receive(req, upload)) {
        unlink(upload);
        return send_error(req, "500 Internal Server Error", "upload broke off or the storage is full");
    }

    char id[PACK_NAME_MAX], err[96];
    if (bsp_display_lock(LOCK_MS) != ESP_OK) {
        unlink(upload);
        return send_error(req, "503 Service Unavailable", "the board is busy, try again");
    }
    const bool ok = ppk_install(upload, packs, staging, id, sizeof id, err, sizeof err);
    unlink(upload);
    pack_info_t info = {0};
    char live[PATH_CAP];
    if (ok && snprintf(live, sizeof live, "%s/%s", packs, id) < (int)sizeof live) {
        pack_peek(live, &info);
    }
    char text[96];
    snprintf(text, sizeof text, ok ? "Got %s" : "Upload failed", info.name[0] ? info.name : id);
    reload_later(text);
    bsp_display_unlock();
    if (!ok) {
        ESP_LOGW(TAG, "install failed: %s", err);
        return send_error(req, "400 Bad Request", err);
    }
    ESP_LOGI(TAG, "installed %s", id);
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddBoolToObject(obj, "ok", true);
    cJSON_AddStringToObject(obj, "id", id);
    return send_obj(req, obj);
}

static esp_err_t pack_delete(httpd_req_t *req)
{
    const char *id = req->uri + strlen("/api/packs/");
    const size_t len = strcspn(id, "?#");
    bool valid = len > 0 && len < PACK_NAME_MAX;
    for (size_t i = 0; valid && i < len; i++) {
        valid = (id[i] >= 'a' && id[i] <= 'z') || (id[i] >= '0' && id[i] <= '9') || id[i] == '_';
    }
    if (!valid) {
        return send_error(req, "400 Bad Request", "bad pack id");
    }
    char pack_id[PACK_NAME_MAX];
    snprintf(pack_id, sizeof pack_id, "%.*s", (int)len, id);
    storage_t st[2];
    const int count = storage_list(st);
    bool found = false, ok = true;
    if (bsp_display_lock(LOCK_MS) != ESP_OK) {
        return send_error(req, "503 Service Unavailable", "the board is busy, try again");
    }
    for (int i = 0; i < count; i++) {
        char dir[PATH_CAP];
        snprintf(dir, sizeof dir, "%s/packs/%s", st[i].root, pack_id);
        if (file_exists(dir)) {
            found = true;
            ok = delete_tree(dir) && ok;
        }
    }
    if (found) {
        char text[96];
        snprintf(text, sizeof text, "Removed %s", pack_id);
        reload_later(text);
    }
    bsp_display_unlock();
    if (!found) {
        return send_error(req, "404 Not Found", "no such pack");
    }
    if (!ok) {
        return send_error(req, "500 Internal Server Error", "cannot remove the pack");
    }
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddBoolToObject(obj, "ok", true);
    return send_obj(req, obj);
}

static bool server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.recv_wait_timeout = 10;
    config.lru_purge_enable = true;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server did not start");
        server = NULL;
        return false;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_get},
        {.uri = "/api/info", .method = HTTP_GET, .handler = info_get},
        {.uri = "/api/packs", .method = HTTP_GET, .handler = packs_get},
        {.uri = "/api/install", .method = HTTP_POST, .handler = install_post},
        {.uri = "/api/packs/*", .method = HTTP_DELETE, .handler = pack_delete},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) {
        httpd_register_uri_handler(server, &uris[i]);
    }
    return true;
}

static bool wifi_init(void)
{
    if (wifi_ready) {
        return true;
    }
    esp_err_t err = esp_netif_init();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        err = esp_event_loop_create_default();
    }
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "network stack: %s", esp_err_to_name(err));
        return false;
    }
    esp_netif_create_default_wifi_ap();
    const wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err == ESP_OK) {
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_AP);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi: %s", esp_err_to_name(err));
        return false;
    }
    wifi_ready = true;
    return true;
}

/** Wi-Fi takes internal RAM, which the rest of the firmware also needs. */
static void log_dma(const char *when)
{
    ESP_LOGI(TAG, "internal DMA memory %s: %u KB free, largest block %u KB", when,
             (unsigned)(heap_caps_get_free_size(DMA_CAPS) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(DMA_CAPS) / 1024));
}

bool hal_sync_start(hal_sync_t *info)
{
    log_dma("before Wi-Fi");
    if (!wifi_init()) {
        return false;
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(info->network, sizeof info->network, "PocketPal-%02X%02X", mac[4], mac[5]);
    snprintf(info->password, sizeof info->password, "%08lu", (unsigned long)(esp_random() % 100000000u));
    snprintf(info->address, sizeof info->address, "%s", ADDRESS);

    wifi_config_t ap = {
        .ap = {
            .channel = 6,
            .max_connection = 2,
            .authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ap.ap.ssid_len = (uint8_t)strlen(info->network); /* both are short, see above */
    memcpy(ap.ap.ssid, info->network, ap.ap.ssid_len);
    memcpy(ap.ap.password, info->password, strlen(info->password));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (err == ESP_OK) {
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "hotspot: %s", esp_err_to_name(err));
        return false;
    }
    if (!server_start()) {
        esp_wifi_stop();
        return false;
    }
    ESP_LOGI(TAG, "hotspot %s is up, page at %s", info->network, ADDRESS);
    log_dma("with Wi-Fi");
    return true;
}

void hal_sync_stop(void)
{
    if (server) {
        httpd_stop(server);
        server = NULL;
    }
    esp_wifi_stop(); /* the driver stays initialized for the next sync */
    log_dma("after Wi-Fi");
    ESP_LOGI(TAG, "hotspot off");
}
