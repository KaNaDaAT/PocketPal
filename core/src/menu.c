#include "menu.h"

#include <stdint.h>

#include "lvgl.h"

#define LIST_W 300
#define LIST_H 320 /* four items stand still, more become a wheel */
#define ITEM_W 260
#define ITEM_H 56 /* a comfortable finger target */
#define GAP 10
#define FADE_PX 160
#define FADE_OPA 120
#define ACCENT 0x7FD1AE

static lv_obj_t *menu;
static menu_pick_cb_t pick_cb;
static void (*open_hook)(bool open);

static void picked(int index)
{
    const menu_pick_cb_t cb = pick_cb;
    menu_close();
    cb(index);
}

static void item_clicked_cb(lv_event_t *e)
{
    picked((int)(intptr_t)lv_event_get_user_data(e));
}

static void backdrop_clicked_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    picked(-1);
}

/** Fades items by their distance from the middle of the list, like a wheel. */
static void list_scroll_cb(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_current_target_obj(e);
    lv_area_t box;
    lv_obj_get_coords(list, &box);
    const int32_t mid = (box.y1 + box.y2) / 2;
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); i++) {
        lv_obj_t *item = lv_obj_get_child(list, (int32_t)i);
        lv_area_t a;
        lv_obj_get_coords(item, &a);
        const int32_t d = LV_MIN(LV_ABS((a.y1 + a.y2) / 2 - mid), FADE_PX);
        lv_obj_set_style_opa(item, (lv_opa_t)(LV_OPA_COVER - d * FADE_OPA / FADE_PX), 0);
    }
}

static lv_obj_t *item_create(lv_obj_t *list, const menu_item_t *item, int index)
{
    lv_obj_t *btn = lv_button_create(list);
    lv_obj_set_size(btn, ITEM_W, ITEM_H);
    lv_obj_set_style_radius(btn, ITEM_H / 2, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(item->selected ? ACCENT : 0x2A2A2A), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x444444), LV_STATE_PRESSED);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, item->label);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(label, ITEM_W - 32);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_24, 0);
    const uint32_t text = !item->enabled ? 0x5A5A5A : item->selected ? 0x101010 : 0xEEEEEE;
    lv_obj_set_style_text_color(label, lv_color_hex(text), 0);
    lv_obj_center(label);
    if (item->enabled) {
        lv_obj_add_event_cb(btn, item_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    } else {
        lv_obj_set_clickable(btn, false);
    }
    return btn;
}

void menu_list_open(const char *title, const menu_item_t *items, int count, menu_pick_cb_t on_pick)
{
    menu_close();
    if (open_hook) {
        open_hook(true);
    }
    pick_cb = on_pick;
    menu = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(menu);
    lv_obj_set_size(menu, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(menu, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(menu, LV_OPA_90, 0);
    lv_obj_set_scrollable(menu, false);
    lv_obj_add_event_cb(menu, backdrop_clicked_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *head = lv_label_create(menu);
    lv_label_set_text(head, title);
    lv_obj_set_style_text_font(head, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(head, lv_color_hex(0x8A8A8A), 0);
    lv_obj_align(head, LV_ALIGN_TOP_MID, 0, 52);

    lv_obj_t *list = lv_obj_create(menu);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LIST_W, LIST_H);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, 24);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, GAP, 0);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    /* A short list stands still in the middle. A longer one becomes a wheel. */
    const int32_t content = count * ITEM_H + (count - 1) * GAP;
    const bool wheel = content > LIST_H;
    if (wheel) {
        lv_obj_set_style_pad_ver(list, (LIST_H - ITEM_H) / 2, 0);
        lv_obj_set_scroll_dir(list, LV_DIR_VER);
        lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_CENTER);
        lv_obj_add_event_cb(list, list_scroll_cb, LV_EVENT_SCROLL, NULL);
    } else {
        lv_obj_set_style_pad_ver(list, (LIST_H - content) / 2, 0);
        lv_obj_set_scrollable(list, false);
    }

    int focus = 0;
    for (int i = 0; i < count; i++) {
        item_create(list, &items[i], i);
        if (items[i].selected) {
            focus = i;
        }
    }
    if (wheel) {
        /* The focused item in the middle, but no empty space above the first item or below the last. */
        const int32_t pad = (LIST_H - ITEM_H) / 2;
        const int32_t y = LV_MAX(pad, LV_MIN(focus * (ITEM_H + GAP), content - (LIST_H + ITEM_H) / 2));
        lv_obj_update_layout(list);
        lv_obj_scroll_to_y(list, y, LV_ANIM_OFF);
        lv_obj_send_event(list, LV_EVENT_SCROLL, NULL);
    }
}

void menu_close(void)
{
    if (menu) {
        lv_obj_delete_async(menu);
        menu = NULL;
        if (open_hook) {
            open_hook(false);
        }
    }
}

void menu_set_hook(void (*hook)(bool open))
{
    open_hook = hook;
}

bool menu_is_open(void)
{
    return menu != NULL;
}
