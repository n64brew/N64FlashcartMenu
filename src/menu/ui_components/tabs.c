/**
 * @file tabs.c
 * @brief 标签页（Tabs）UI 组件实现
 * @ingroup ui_components
 */

#include "../ui_components.h"
#include "../lang.h"
#include "constants.h"

/* =========================
   主菜单公共标签页
   ========================= */

/** @brief 主菜单通用的标签页标题 */
static const char *tabs[] = {
    NULL,
    NULL,
    NULL,
    NULL
};

/* =========================
   初始化
   ========================= */

void ui_components_tabs_text_init(void) {
    tabs[0] = _T(STR_TAB_FILES);
    tabs[1] = _T(STR_TAB_HISTORY);
    tabs[2] = _T(STR_TAB_FAVORITES);
    tabs[3] = NULL;
}

/* =========================
   绘制公共标签页
   ========================= */

/**
 * @brief 绘制主菜单使用的公共标签页
 *
 * @param selected 当前选中的标签页索引
 */
void ui_components_tabs_common_draw(int selected)
{
    uint8_t tabs_count = 3;

    /* 计算每个标签页的宽度（留边距） */
    float width =
        (VISIBLE_AREA_X1 - VISIBLE_AREA_X0 - 8.0f) /
        (tabs_count + 1 * 0.5f);

    ui_components_tabs_draw(
        tabs,
        tabs_count,
        selected,
        width
    );
}