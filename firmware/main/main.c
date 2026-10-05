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
    app_create();
    bsp_display_unlock();
}
