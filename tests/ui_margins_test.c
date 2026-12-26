#include <acutest.h>

#include "menu/ui_components/constants.h"

/** @brief Restore the default 32/32/24/24 safe area used by the original layout. */
static void apply_default_margins (void) {
    ui_margins_apply(
        UI_MARGIN_HORIZONTAL_DEFAULT,
        UI_MARGIN_HORIZONTAL_DEFAULT,
        UI_MARGIN_VERTICAL_DEFAULT,
        UI_MARGIN_VERTICAL_DEFAULT
    );
}

/** @brief Default margins keep the previous 576x432 visible area and 19 list rows. */
static void test_default_layout (void) {
    apply_default_margins();

    TEST_CHECK(ui_margin_left == 32);
    TEST_CHECK(ui_margin_right == 32);
    TEST_CHECK(ui_margin_top == 24);
    TEST_CHECK(ui_margin_bottom == 24);
    TEST_CHECK(VISIBLE_AREA_X0 == 32);
    TEST_CHECK(VISIBLE_AREA_Y0 == 24);
    TEST_CHECK(VISIBLE_AREA_X1 == 608);
    TEST_CHECK(VISIBLE_AREA_Y1 == 456);
    TEST_CHECK(VISIBLE_AREA_WIDTH == 576);
    TEST_CHECK(VISIBLE_AREA_HEIGHT == 432);
    TEST_CHECK(VISIBLE_AREA_CENTER_X == 320);
    TEST_CHECK(VISIBLE_AREA_CENTER_Y == 240);
    TEST_CHECK(LAYOUT_ACTIONS_SEPARATOR_Y == 400);
    TEST_CHECK(LIST_ENTRIES == 19);
    TEST_CHECK(SEEKBAR_X == 58);
    TEST_CHECK(SEEKBAR_WIDTH == 524);
    TEST_CHECK(INFO_TAB_WIDTH == 162);
    TEST_CHECK(CONTROLLER_TAB_WIDTH == 132);
    TEST_CHECK(FILE_LIST_NAME_WIDTH == 544);
    TEST_CHECK(FILE_LIST_MAX_WIDTH == 480);
}

/** @brief Out-of-range margins clamp to 0–96 instead of leaving layout unbounded. */
static void test_clamp_margins (void) {
    ui_margins_apply(-8, 200, -1, 97);

    TEST_CHECK(ui_margin_left == 0);
    TEST_CHECK(ui_margin_right == UI_MARGIN_MAX);
    TEST_CHECK(ui_margin_top == 0);
    TEST_CHECK(ui_margin_bottom == UI_MARGIN_MAX);
}

/** @brief Independent edges move the safe area without forcing symmetric insets. */
static void test_asymmetric_margins (void) {
    ui_margins_apply(16, 48, 8, 40);

    TEST_CHECK(VISIBLE_AREA_X0 == 16);
    TEST_CHECK(VISIBLE_AREA_X1 == 592);
    TEST_CHECK(VISIBLE_AREA_Y0 == 8);
    TEST_CHECK(VISIBLE_AREA_Y1 == 440);
    TEST_CHECK(VISIBLE_AREA_WIDTH == 576);
    TEST_CHECK(VISIBLE_AREA_HEIGHT == 432);
    TEST_CHECK(VISIBLE_AREA_CENTER_X == 304);
    TEST_CHECK(VISIBLE_AREA_CENTER_Y == 224);
    TEST_CHECK(SEEKBAR_X == 42);
    TEST_CHECK(SEEKBAR_WIDTH == 524);
    TEST_CHECK(LAYOUT_ACTIONS_SEPARATOR_Y == 384);
}

/** @brief List height follows remaining vertical space and stays within the stack cap. */
static void test_visible_list_entries (void) {
    ui_margins_apply(0, 0, 0, 0);
    TEST_CHECK(LIST_ENTRIES == 21);
    TEST_CHECK(LIST_ENTRIES <= LIST_ENTRIES_MAX);

    ui_margins_apply(UI_MARGIN_MAX, UI_MARGIN_MAX, UI_MARGIN_MAX, UI_MARGIN_MAX);
    TEST_CHECK(LIST_ENTRIES == 11);
    TEST_CHECK(LIST_ENTRIES >= 1);

    apply_default_margins();
}

/** @brief History/Favorites keep all 8 entries at default margins and scroll when the safe area shrinks. */
static void test_history_viewport (void) {
    apply_default_margins();
    TEST_CHECK(ui_history_visible_items() >= 8);
    TEST_CHECK(ui_viewport_start(7, 0, ui_history_visible_items(), 8) == 0);

    ui_margins_apply(UI_MARGIN_MAX, UI_MARGIN_MAX, UI_MARGIN_MAX, UI_MARGIN_MAX);
    int visible = ui_history_visible_items();
    TEST_CHECK(visible >= 1);
    TEST_CHECK(visible < 8);
    TEST_CHECK(ui_viewport_start(0, 0, visible, 8) == 0);
    TEST_CHECK(ui_viewport_start(7, 0, visible, 8) == 8 - visible);
    TEST_CHECK(ui_viewport_start(3, 8 - visible, visible, 8) <= 3);

    apply_default_margins();
}

TEST_LIST = {
    {"default margins keep the original 576x432 layout", test_default_layout},
    {"out of range margins clamp to 0-96", test_clamp_margins},
    {"asymmetric margins move the safe area independently", test_asymmetric_margins},
    {"visible list rows follow remaining safe-area height", test_visible_list_entries},
    {"history viewport follows the selected entry", test_history_viewport},
    {NULL, NULL},
};
