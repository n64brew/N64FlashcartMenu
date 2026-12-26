/**
 * @file ui_margins.h
 * @brief Runtime display safe-area margins for UI layout.
 * @ingroup ui_components
 */

#ifndef UI_MARGINS_H__
#define UI_MARGINS_H__

/** @brief Default horizontal overscan margin (pixels). */
#define UI_MARGIN_HORIZONTAL_DEFAULT    (32)
/** @brief Default vertical overscan margin (pixels). */
#define UI_MARGIN_VERTICAL_DEFAULT        (24)
/** @brief Maximum configurable margin per edge (pixels). */
#define UI_MARGIN_MAX                     (96)

extern int ui_margin_left;
extern int ui_margin_right;
extern int ui_margin_top;
extern int ui_margin_bottom;

#define UI_LAYOUT_ACTIONS_BAR_HEIGHT    (56)
#define UI_LIST_LINE_HEIGHT             (18)
#define UI_LIST_ENTRIES_MAX             (24)
/** @brief Height of one History/Favorites entry (two text lines). */
#define UI_HISTORY_ITEM_HEIGHT          (38)

int ui_layout_actions_separator_y (void);
int ui_list_content_y0 (void);
int ui_list_content_height (void);
int ui_list_visible_entries (void);
int ui_history_visible_items (void);
int ui_viewport_start (int selected, int start, int visible, int count);

/** @brief Apply safe-area margins (each edge 0–@ref UI_MARGIN_MAX pixels). */
void ui_margins_apply (int left, int right, int top, int bottom);

#endif
