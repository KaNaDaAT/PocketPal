#pragma once

/** Saves go to <storage_dir>/save_<key>.bin. */
void hal_sim_init(const char *storage_dir);

/** No sound, for scripted runs. Call before app_create. */
void hal_sim_mute(void);

/** Holds the board tilted by `x` g, as keys would, until set back to 0. For scripted runs. */
void hal_sim_set_tilt(float x);
