#pragma once

/* Inputs core cannot read through LVGL: the BOOT and PWR buttons, and shaking from the IMU. */

#include <stdbool.h>

/** Starts reading them. Call after app_create. A missing chip is logged and skipped. */
void board_input_start(void);

/** The latest sideways tilt in g, see hal_tilt. False without an IMU. */
bool board_input_tilt(float *x);

/** Logs the raw accelerometer for 20 s, to find which way the axes point. */
void board_input_log_imu(void);
