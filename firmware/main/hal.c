#include "esp_heap_caps.h"
#include "pocketpal/hal.h"

void *hal_bulk_alloc(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void hal_bulk_free(void *ptr)
{
    heap_caps_free(ptr);
}
