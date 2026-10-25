#pragma once

/* Inputs core cannot read through LVGL: the BOOT and PWR buttons, and shaking from the IMU. */

/** Starts reading them. Call after app_create. A missing chip is logged and skipped. */
void board_input_start(void);
