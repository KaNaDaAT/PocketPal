#pragma once

#include <stdbool.h>

/* Full-screen lists on the top layer, made for the round screen: big items in one column that
 * scroll, snap to the middle and fade toward the edges. */

typedef struct {
    const char *label;
    bool enabled;  /**< disabled items are grey and do nothing */
    bool selected; /**< highlighted, and scrolled to the middle when the list opens */
} menu_item_t;

/** Gets the picked index, or -1 when the list was closed by tapping outside it. */
typedef void (*menu_pick_cb_t)(int index);

/** Opens a list, replacing one that is already open. Labels are copied. */
void menu_list_open(const char *title, const menu_item_t *items, int count, menu_pick_cb_t on_pick);
void menu_close(void);
bool menu_is_open(void);

/** Called with true when a menu opens and false when it closes. */
void menu_set_hook(void (*hook)(bool open));
