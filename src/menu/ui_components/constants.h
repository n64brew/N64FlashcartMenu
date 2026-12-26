/**
 * @file constants.h
 * @brief UI component layout and color constants for the menu system.
 * @ingroup ui_components
 *
 * This header defines all layout, sizing, and color constants used by UI components.
 */

#ifndef COMPONENTS_CONSTANTS_H__
#define COMPONENTS_CONSTANTS_H__

#include "ui_margins.h"

/**
 * @def TAB_HEIGHT
 * @brief Height of the tabs in the main menu (pixels).
 */
#define TAB_HEIGHT                      (20)

/**
 * @def BORDER_THICKNESS
 * @brief Thickness of UI borders (pixels).
 */
#define BORDER_THICKNESS                (4)

/**
 * @def DISPLAY_WIDTH
 * @brief Width of the display (pixels).
 */
#define DISPLAY_WIDTH                   (640)
/**
 * @def DISPLAY_HEIGHT
 * @brief Height of the display (pixels).
 */
#define DISPLAY_HEIGHT                  (480)

/**
 * @def DISPLAY_CENTER_X
 * @brief Center X coordinate of the display.
 */
#define DISPLAY_CENTER_X                (DISPLAY_WIDTH / 2)
/**
 * @def DISPLAY_CENTER_Y
 * @brief Center Y coordinate of the display.
 */
#define DISPLAY_CENTER_Y                (DISPLAY_HEIGHT / 2)

/**
 * @def OVERSCAN_WIDTH
 * @brief Legacy alias: left overscan margin (pixels).
 */
#define OVERSCAN_WIDTH                  (ui_margin_left)
/**
 * @def OVERSCAN_HEIGHT
 * @brief Legacy alias: top overscan margin (pixels).
 */
#define OVERSCAN_HEIGHT                 (ui_margin_top)

/**
 * @def VISIBLE_AREA_X0
 * @brief Start X coordinate of the visible display area.
 */
#define VISIBLE_AREA_X0                 (ui_margin_left)
/**
 * @def VISIBLE_AREA_Y0
 * @brief Start Y coordinate of the visible display area.
 */
#define VISIBLE_AREA_Y0                 (ui_margin_top)
/**
 * @def VISIBLE_AREA_X1
 * @brief End X coordinate of the visible display area.
 */
#define VISIBLE_AREA_X1                 (DISPLAY_WIDTH - ui_margin_right)
/**
 * @def VISIBLE_AREA_Y1
 * @brief End Y coordinate of the visible display area.
 */
#define VISIBLE_AREA_Y1                 (DISPLAY_HEIGHT - ui_margin_bottom)

/**
 * @def VISIBLE_AREA_WIDTH
 * @brief Width of the visible display area (pixels).
 */
#define VISIBLE_AREA_WIDTH              (VISIBLE_AREA_X1 - VISIBLE_AREA_X0)
/**
 * @def VISIBLE_AREA_HEIGHT
 * @brief Height of the visible display area (pixels).
 */
#define VISIBLE_AREA_HEIGHT             (VISIBLE_AREA_Y1 - VISIBLE_AREA_Y0)

/**
 * @def VISIBLE_AREA_CENTER_X
 * @brief Horizontal center of the visible safe area.
 */
#define VISIBLE_AREA_CENTER_X           (VISIBLE_AREA_X0 + (VISIBLE_AREA_WIDTH / 2))
/**
 * @def VISIBLE_AREA_CENTER_Y
 * @brief Vertical center of the visible safe area.
 */
#define VISIBLE_AREA_CENTER_Y           (VISIBLE_AREA_Y0 + (VISIBLE_AREA_HEIGHT / 2))

/**
 * @def LAYOUT_ACTIONS_SEPARATOR_Y
 * @brief Y coordinate for the layout actions separator (above the action bar).
 */
#define LAYOUT_ACTIONS_SEPARATOR_Y      (ui_layout_actions_separator_y())

/**
 * @def LIST_CONTENT_HEIGHT
 * @brief Height of the main list/text content area (pixels).
 */
#define LIST_CONTENT_HEIGHT             (ui_list_content_height())

/**
 * @def SEEKBAR_HEIGHT
 * @brief Height of the seek bar (pixels).
 */
#define SEEKBAR_HEIGHT                  (24)
/**
 * @def SEEKBAR_INSET
 * @brief Horizontal inset of the seek bar inside the visible safe area.
 *
 * Default 32 px margins keep the original 524 px bar at x = 58.
 */
#define SEEKBAR_INSET                   (26)
/**
 * @def SEEKBAR_WIDTH
 * @brief Width of the seek bar (pixels).
 */
#define SEEKBAR_WIDTH                   (VISIBLE_AREA_WIDTH - (SEEKBAR_INSET * 2))
/**
 * @def SEEKBAR_X
 * @brief X coordinate of the seek bar.
 */
#define SEEKBAR_X                       (VISIBLE_AREA_X0 + SEEKBAR_INSET)
/**
 * @def SEEKBAR_Y
 * @brief Y coordinate of the seek bar.
 */
#define SEEKBAR_Y                       (VISIBLE_AREA_Y1 - SEEKBAR_HEIGHT - 80)

/**
 * @def LOADER_WIDTH
 * @brief Width of the loader bar (pixels).
 */
#define LOADER_WIDTH                    (320)
/**
 * @def LOADER_HEIGHT
 * @brief Height of the loader bar (pixels).
 */
#define LOADER_HEIGHT                   (24)
/**
 * @def LOADER_X
 * @brief X coordinate of the loader bar.
 */
#define LOADER_X                        (VISIBLE_AREA_CENTER_X - (LOADER_WIDTH / 2))
/**
 * @def LOADER_Y
 * @brief Y coordinate of the loader bar (accounts for message height).
 */
#define LOADER_Y                        (VISIBLE_AREA_CENTER_Y - (LOADER_HEIGHT / 2) - 8)

/**
 * @def MESSAGEBOX_MAX_WIDTH
 * @brief Maximum width of a message box (pixels).
 */
#define MESSAGEBOX_MAX_WIDTH            (360)
/**
 * @def MESSAGEBOX_MARGIN
 * @brief Margin around a message box (pixels).
 */
#define MESSAGEBOX_MARGIN               (32)

/**
 * @def TEXT_MARGIN_HORIZONTAL
 * @brief Horizontal margin for text (pixels).
 */
#define TEXT_MARGIN_HORIZONTAL          (10)
/**
 * @def TEXT_MARGIN_VERTICAL
 * @brief Vertical margin for text (pixels).
 */
#define TEXT_MARGIN_VERTICAL            (6)
/**
 * @def TEXT_OFFSET_VERTICAL
 * @brief Vertical offset for text (pixels).
 */
#define TEXT_OFFSET_VERTICAL            (1)
/**
 * @def TEXT_LINE_SPACING_ADJUST
 * @brief Adjustment for text line spacing (pixels).
 */
#define TEXT_LINE_SPACING_ADJUST        (0)

/**
 * @def BOXART_WIDTH
 * @brief Width of the boxart image (pixels).
 */
#define BOXART_WIDTH                    (158)
/**
 * @def BOXART_HEIGHT
 * @brief Height of the boxart image (pixels).
 */
#define BOXART_HEIGHT                   (112)

/**
 * @def BOXART_WIDTH_DD
 * @brief Width of the 64DD boxart image (pixels).
 */
#define BOXART_WIDTH_DD                 (129)
/**
 * @def BOXART_HEIGHT_DD
 * @brief Height of the 64DD boxart image (pixels).
 */
#define BOXART_HEIGHT_DD                (112)

/**
 * @def BOXART_WIDTH_MAX
 * @brief Maximum width of the boxart image (pixels).
 */
#define BOXART_WIDTH_MAX                (158)
/**
 * @def BOXART_HEIGHT_MAX
 * @brief Maximum height of the boxart image (pixels).
 */
#define BOXART_HEIGHT_MAX               (158)

/**
 * @def BOXART_X
 * @brief X coordinate for boxart image.
 */
#define BOXART_X                        (VISIBLE_AREA_X1 - BOXART_WIDTH - 24)
/**
 * @def BOXART_Y
 * @brief Y coordinate for boxart image.
 */
#define BOXART_Y                        (LAYOUT_ACTIONS_SEPARATOR_Y - BOXART_HEIGHT - 24)
/**
 * @def BOXART_X_JP
 * @brief X coordinate for Japanese boxart image.
 */
#define BOXART_X_JP                     (VISIBLE_AREA_X1 - BOXART_WIDTH_MAX + 21)
/**
 * @def BOXART_Y_JP
 * @brief Y coordinate for Japanese boxart image.
 */
#define BOXART_Y_JP                     (LAYOUT_ACTIONS_SEPARATOR_Y - BOXART_HEIGHT_MAX - 24)

/**
 * @def BOXART_X_DD
 * @brief X coordinate for 64DD boxart image.
 */
#define BOXART_X_DD                     (VISIBLE_AREA_X1 - BOXART_WIDTH_DD - 23)
/**
 * @def BOXART_Y_DD
 * @brief Y coordinate for 64DD boxart image.
 */
#define BOXART_Y_DD                     (LAYOUT_ACTIONS_SEPARATOR_Y - BOXART_HEIGHT_DD - 24)

/**
 * @def LIST_SCROLLBAR_WIDTH
 * @brief Width of the list scrollbar (pixels).
 */
#define LIST_SCROLLBAR_WIDTH            (12)
/**
 * @def LIST_SCROLLBAR_HEIGHT
 * @brief Height of the list scrollbar (pixels).
 */
#define LIST_SCROLLBAR_HEIGHT           (ui_layout_actions_separator_y() - LIST_SCROLLBAR_Y)
/**
 * @def LIST_SCROLLBAR_X
 * @brief X coordinate of the list scrollbar.
 */
#define LIST_SCROLLBAR_X                (VISIBLE_AREA_X1 - LIST_SCROLLBAR_WIDTH)
/**
 * @def LIST_SCROLLBAR_Y
 * @brief Y coordinate of the list scrollbar.
 */
#define LIST_SCROLLBAR_Y                (VISIBLE_AREA_Y0 + TAB_HEIGHT + BORDER_THICKNESS)

/**
 * @def CONTENT_SCROLLBAR_HEIGHT
 * @brief Height of the scrollbar for views with no tab bar (pixels), e.g. the text viewer.
 */
#define CONTENT_SCROLLBAR_HEIGHT        (LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0 - BORDER_THICKNESS)
/**
 * @def CONTENT_SCROLLBAR_Y
 * @brief Y coordinate of the scrollbar for views with no tab bar, e.g. the text viewer.
 */
#define CONTENT_SCROLLBAR_Y             (VISIBLE_AREA_Y0 + BORDER_THICKNESS)

/**
 * @def LIST_ENTRIES_MAX
 * @brief Maximum file-list rows when margins are minimal (stack allocation cap).
 */
#define LIST_ENTRIES_MAX                (UI_LIST_ENTRIES_MAX)
/**
 * @def LIST_ENTRIES
 * @brief Visible file-list rows for the current safe-area margins.
 */
#define LIST_ENTRIES                    (ui_list_visible_entries())
/**
 * @def FILE_LIST_NAME_WIDTH
 * @brief Width for file name column in the browser list (pixels).
 */
#define FILE_LIST_NAME_WIDTH            (VISIBLE_AREA_WIDTH - LIST_SCROLLBAR_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2))
/**
 * @def FILE_LIST_MAX_WIDTH
 * @brief Name column width reserved when a size column is shown (pixels).
 *
 * Default margins keep this at 480 so the current layout is unchanged until
 * the user edits the safe area.
 */
#define FILE_LIST_MAX_WIDTH             (VISIBLE_AREA_WIDTH - 96)
/**
 * @def FILE_LIST_HIGHLIGHT_WIDTH
 * @brief Width of the file list highlight (pixels).
 */
#define FILE_LIST_HIGHLIGHT_WIDTH       (VISIBLE_AREA_X1 - VISIBLE_AREA_X0 - LIST_SCROLLBAR_WIDTH)
/**
 * @def FILE_LIST_HIGHLIGHT_X
 * @brief X coordinate of the file list highlight.
 */
#define FILE_LIST_HIGHLIGHT_X           (VISIBLE_AREA_X0)

/**
 * @def INFO_TAB_WIDTH
 * @brief Width of Credits / Flashcart / System info tabs, scaled from the default 162 px.
 */
#define INFO_TAB_WIDTH                  ((VISIBLE_AREA_WIDTH * 162) / 576)
/**
 * @def CONTROLLER_TAB_WIDTH
 * @brief Width of Controller Pak tabs, scaled from the default 132 px.
 */
#define CONTROLLER_TAB_WIDTH            ((VISIBLE_AREA_WIDTH * 132) / 576)

/**
 * @def BACKGROUND_EMPTY_COLOR
 * @brief Color used when no background image is present (RGBA8888).
 */
#define BACKGROUND_EMPTY_COLOR          RGBA32(0x00, 0x00, 0x00, 0xFF)
/**
 * @def BACKGROUND_OVERLAY_COLOR
 * @brief Overlay color for the background (RGBA8888, semi-transparent).
 */
#define BACKGROUND_OVERLAY_COLOR        RGBA32(0x00, 0x00, 0x00, 0xA0)

/**
 * @def BORDER_COLOR
 * @brief Color of UI borders (RGBA8888).
 */
#define BORDER_COLOR                    RGBA32(0xFF, 0xFF, 0xFF, 0xFF)

/**
 * @def PROGRESSBAR_BG_COLOR
 * @brief Background color of the progress bar (RGBA8888).
 */
#define PROGRESSBAR_BG_COLOR            RGBA32(0x00, 0x00, 0x00, 0xFF)
/**
 * @def PROGRESSBAR_DONE_COLOR
 * @brief Color of the completed portion of the progress bar (RGBA8888).
 */
#define PROGRESSBAR_DONE_COLOR          RGBA32(0x3B, 0x7C, 0xF5, 0xFF)

/**
 * @def SCROLLBAR_BG_COLOR
 * @brief Background color of the scrollbar (RGBA8888).
 */
#define SCROLLBAR_BG_COLOR              RGBA32(0x3F, 0x3F, 0x3F, 0xFF)
/**
 * @def SCROLLBAR_INACTIVE_COLOR
 * @brief Inactive color of the scrollbar (RGBA8888).
 */
#define SCROLLBAR_INACTIVE_COLOR        RGBA32(0x5F, 0x5F, 0x5F, 0xFF)
/**
 * @def SCROLLBAR_POSITION_COLOR
 * @brief Color of the scrollbar position indicator (RGBA8888).
 */
#define SCROLLBAR_POSITION_COLOR        RGBA32(0x7F, 0x7F, 0x7F, 0xFF)

/**
 * @def DIALOG_BG_COLOR
 * @brief Background color for dialog boxes (RGBA8888).
 */
#define DIALOG_BG_COLOR                 RGBA32(0x00, 0x00, 0x00, 0xFF)

/**
 * @def BOXART_LOADING_COLOR
 * @brief Color used while boxart is loading (RGBA8888).
 */
#define BOXART_LOADING_COLOR            RGBA32(0x00, 0x00, 0x00, 0xFF)

/**
 * @def FILE_LIST_HIGHLIGHT_COLOR
 * @brief Highlight color for file list entries (RGBA8888).
 */
#define FILE_LIST_HIGHLIGHT_COLOR       RGBA32(0x7F, 0x7F, 0x7F, 0xFF)

/**
 * @def CONTEXT_MENU_HIGHLIGHT_COLOR
 * @brief Highlight color for context menu entries (RGBA8888).
 */
#define CONTEXT_MENU_HIGHLIGHT_COLOR    RGBA32(0x7F, 0x7F, 0x7F, 0xFF)

/**
 * @def TAB_INACTIVE_BORDER_COLOR
 * @brief Border color for inactive tabs (RGBA8888).
 */
#define TAB_INACTIVE_BORDER_COLOR       RGBA32(0x5F, 0x5F, 0x5F, 0xFF)
/**
 * @def TAB_ACTIVE_BORDER_COLOR
 * @brief Border color for active tabs (RGBA8888).
 */
#define TAB_ACTIVE_BORDER_COLOR         RGBA32(0xFF, 0xFF, 0xFF, 0xFF)
/**
 * @def TAB_INACTIVE_BACKGROUND_COLOR
 * @brief Background color for inactive tabs (RGBA8888).
 */
#define TAB_INACTIVE_BACKGROUND_COLOR   RGBA32(0x3F, 0x3F, 0x3F, 0xFF)
/**
 * @def TAB_ACTIVE_BACKGROUND_COLOR
 * @brief Background color for active tabs (RGBA8888).
 */
#define TAB_ACTIVE_BACKGROUND_COLOR     RGBA32(0x6F, 0x6F, 0x6F, 0xFF)

#endif /* COMPONENTS_CONSTANTS_H__ */
