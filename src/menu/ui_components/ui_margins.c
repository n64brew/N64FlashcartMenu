#include "ui_margins.h"

#include "constants.h"

int ui_margin_left = UI_MARGIN_HORIZONTAL_DEFAULT;
int ui_margin_right = UI_MARGIN_HORIZONTAL_DEFAULT;
int ui_margin_top = UI_MARGIN_VERTICAL_DEFAULT;
int ui_margin_bottom = UI_MARGIN_VERTICAL_DEFAULT;

static int clamp_margin (int value) {
    if (value < 0) {
        return 0;
    }
    if (value > UI_MARGIN_MAX) {
        return UI_MARGIN_MAX;
    }
    return value;
}

void ui_margins_apply (int left, int right, int top, int bottom) {
    ui_margin_left = clamp_margin(left);
    ui_margin_right = clamp_margin(right);
    ui_margin_top = clamp_margin(top);
    ui_margin_bottom = clamp_margin(bottom);
}

int ui_layout_actions_separator_y (void) {
    return VISIBLE_AREA_Y1 - UI_LAYOUT_ACTIONS_BAR_HEIGHT;
}

int ui_list_content_y0 (void) {
    return VISIBLE_AREA_Y0 + TAB_HEIGHT + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL;
}

int ui_list_content_height (void) {
    int height = ui_layout_actions_separator_y() - ui_list_content_y0() - TEXT_MARGIN_VERTICAL;

    if (height < 0) {
        return 0;
    }

    return height;
}

int ui_list_visible_entries (void) {
    int height = ui_list_content_height();
    int entries = height / UI_LIST_LINE_HEIGHT;

    if (entries < 1) {
        return 1;
    }

    if (entries > UI_LIST_ENTRIES_MAX) {
        return UI_LIST_ENTRIES_MAX;
    }

    return entries;
}

int ui_history_visible_items (void) {
    int items = ui_list_content_height() / UI_HISTORY_ITEM_HEIGHT;

    if (items < 1) {
        return 1;
    }

    return items;
}

int ui_viewport_start (int selected, int start, int visible, int count) {
    if (count <= 0 || visible <= 0) {
        return 0;
    }

    if (visible > count) {
        visible = count;
    }

    if (selected < 0) {
        selected = 0;
    } else if (selected >= count) {
        selected = count - 1;
    }

    if (start < 0) {
        start = 0;
    }

    if (selected < start) {
        start = selected;
    } else if (selected >= start + visible) {
        start = selected - visible + 1;
    }

    if (start > count - visible) {
        start = count - visible;
    }

    if (start < 0) {
        start = 0;
    }

    return start;
}
