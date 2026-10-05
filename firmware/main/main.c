#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "pocketpal/app.h"

static const char *TAG = "pocketpal";

void app_main(void)
{
    if (!bsp_display_start()) {
        ESP_LOGE(TAG, "display start failed");
        return;
    }
    if (bsp_display_lock(-1) != ESP_OK) {
        ESP_LOGE(TAG, "display lock failed");
        return;
    }
    /* The SD card gets mounted in M4. Until then the app shows that no packs are installed. */
    app_create(&(app_config_t){.storage_dir = BSP_SD_MOUNT_POINT, .pack_id = NULL, .debug = false});
    bsp_display_unlock();
}
