#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "pocketpal/app.h"

static const char *TAG = "pocketpal";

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
    if (!bsp_display_start()) {
        ESP_LOGE(TAG, "display start failed");
        return;
    }
    if (bsp_display_lock(-1) != ESP_OK) {
        ESP_LOGE(TAG, "display lock failed");
        return;
    }
    /* The SD card gets mounted in M4. Until then the app shows that no packs are installed.
     * The clock also starts at 1970 until the RTC is read in M4, so the pet thinks it is night. */
    app_create(&(app_config_t){
        .storage_dir = BSP_SD_MOUNT_POINT,
        .pack_options = {PACK_KEEP_AUTO, PACK_FORM_AUTO, PACK_DEFAULT_BUDGET},
    });
    bsp_display_unlock();
}
