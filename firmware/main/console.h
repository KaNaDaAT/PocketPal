#pragma once

#include "lvgl.h"

/* Debug commands over the USB serial port, one per line, for example "zoom 2" or "draw".
 * An unknown command logs the list. */

void console_start(lv_display_t *display);
