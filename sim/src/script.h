#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * Timed input for testing without a mouse. A spec is MS:ACTION[:ARGS], for example 500:tap:233,300.
 * Actions: tap, double, long and stroke take X,Y (default the center), swipe takes
 * up, down, left or right, key takes one character such as b, or left, right, up or down, and
 * tilt holds the board tilted, for example 500:tilt:0.3, until 900:tilt:0.
 * A trailing @board sends the input to the Board window, for example 500:tap:60,40@board.
 * While a script runs, the real mouse is ignored.
 */
bool script_add(const char *spec);

/** Pushes the SDL events that are due `elapsed_ms` after start. */
void script_run(uint32_t elapsed_ms, uint32_t panel_window, uint32_t board_window);
