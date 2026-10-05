#include <stdlib.h>

#include "pocketpal/hal.h"

void *hal_bulk_alloc(size_t size)
{
    return malloc(size);
}

void hal_bulk_free(void *ptr)
{
    free(ptr);
}
