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
#include "files.h"
#include "bsp/esp-bsp.h"
#include "esp_app_desc.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "pocketpal/app.h"

#define PACKS_ROOT "/sdcard/packs"
#define STAGING_ROOT "/sdcard/.pocketpal/staging"
#define ASSETS_LABEL "assets"
#define ASSETS_MOUNT "/assets"
#define PATH_BUFFER_SIZE 256
#define LVGL_STACK_BYTES (16 * 1024) /* pack loading and menus run in LVGL timers */

static const char *TAG = "pocketpal";

static char active_storage_root[128] = BSP_SD_MOUNT_POINT;
static char active_packs_root[256] = PACKS_ROOT;
static char active_staging_root[256] = STAGING_ROOT;

bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

bool path_join(char *dst, size_t dst_size, const char *lhs, const char *rhs)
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

static bool sd_mounted;
static bool assets_mounted;

/** Packs come from the SD card and the assets partition, and new ones go to the card if there is one. */
static void select_storage_root(void)
{
    sd_mounted = bsp_sdcard_mount() == ESP_OK;
    assets_mounted = assets_mount();
    snprintf(active_storage_root, sizeof active_storage_root, "%s", sd_mounted || !assets_mounted ? BSP_SD_MOUNT_POINT : ASSETS_MOUNT);
    snprintf(active_packs_root, sizeof active_packs_root, "%s/packs", active_storage_root);
    snprintf(active_staging_root, sizeof active_staging_root, "%s/.pocketpal/staging", active_storage_root);
    ESP_LOGI(TAG, "packs from %s", active_packs_root);
}

int storage_list(storage_t out[2])
{
    int n = 0;
    if (sd_mounted) {
        out[n++] = (storage_t){BSP_SD_MOUNT_POINT, "sd"};
    }
    if (assets_mounted) {
        out[n++] = (storage_t){ASSETS_MOUNT, "flash"};
    }
    return n;
}

bool delete_tree(const char *path)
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

bool ensure_dir(const char *path)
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

bool ensure_parent_dir(const char *path)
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

static void init_app(void)
{
    app_config_t config = {
        .storage_dir = active_storage_root,
        .storage_dir2 = sd_mounted && assets_mounted ? ASSETS_MOUNT : NULL,
        .pack_options = {PACK_KEEP_AUTO, PACK_FORM_AUTO, PACK_DEFAULT_BUDGET},
        .version = esp_app_get_description()->version,
    };
    app_create(&config);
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
    /* The clock starts at 1970 until the RTC is read in M4. Core treats an unset clock as daytime. */
    init_app();
    console_start(screen);
    bsp_display_unlock();
    board_input_start();
}
