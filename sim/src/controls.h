#pragma once

#include "lvgl.h"

/**
 * Opens a second window next to `panel` with the board's two buttons, the sensors and the debug
 * actions, and returns its display. `panel` stays the default display, so the app keeps drawing on it.
 */
lv_display_t *controls_create(lv_display_t *panel);
