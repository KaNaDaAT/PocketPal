/* LVGL settings for the simulator. Anything not set here uses the LVGL default.
 * Keep the shared settings in sync with the LVGL entries in firmware/sdkconfig.defaults. */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565

#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_24 1

#define LV_USE_QRCODE 1

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* Simulator only */
#define LV_USE_SDL 1
#define LV_USE_SNAPSHOT 1

#endif
