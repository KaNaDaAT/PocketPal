#include "board_input.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "pocketpal/hal.h"

#define NVS_NAMESPACE "pocketpal"

void *hal_bulk_alloc(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void hal_bulk_free(void *ptr)
{
    heap_caps_free(ptr);
}

bool hal_save(const char *key, const void *data, size_t len)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) {
        return false;
    }
    const bool ok = nvs_set_blob(nvs, key, data, len) == ESP_OK && nvs_commit(nvs) == ESP_OK;
    nvs_close(nvs);
    return ok;
}

size_t hal_load(const char *key, void *data, size_t cap)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return 0;
    }
    size_t len = cap;
    const bool ok = nvs_get_blob(nvs, key, data, &len) == ESP_OK;
    nvs_close(nvs);
    return ok ? len : 0;
}

void hal_screen_set(bool on)
{
    bsp_display_brightness_set(on ? 100 : 0);
}

bool hal_tilt(float *x)
{
    return board_input_tilt(x);
}
