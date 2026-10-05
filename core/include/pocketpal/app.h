#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/** Builds the UI on the active screen. Call once, with the LVGL lock held. */
void app_create(void);

#ifdef __cplusplus
}
#endif
