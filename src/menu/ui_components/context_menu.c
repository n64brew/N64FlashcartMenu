/**
 * @file context_menu.c
 * @brief 上下文菜单 UI 组件实现
 * @ingroup ui_components
 */

#include "../ui_components.h"
#include "../fonts.h"
#include "../sound.h"
#include "constants.h"

/**
 * @brief 获取当前菜单的最深层子菜单
 *
 * @param cm 菜单组件指针
 * @return 当前最底层的子菜单
 */
static component_context_menu_t *get_current_submenu(component_context_menu_t *cm) {
    while (cm->submenu != NULL) {
        cm = cm->submenu;
    }
    return cm;
}

/**
 * @brief 初始化上下文菜单
 *
 * @param cm 菜单组件指针
 */
void ui_components_context_menu_init(component_context_menu_t *cm) {
    cm->row_selected = -1;
    cm->row_count = 0;
    cm->hide_pending = false;
    cm->parent = NULL;

    // 统计菜单项数量
    for (int i = 0; (cm->list[i].text) != NULL; i++) {
        cm->row_count += 1;
    }
}

/**
 * @brief 显示上下文菜单（重置选择与子菜单）
 *
 * @param cm 菜单组件指针
 */
void ui_components_context_menu_show(component_context_menu_t *cm) {
    cm->row_selected = 0;
    cm->submenu = NULL;
}

/**
 * @brief 处理菜单交互（上下选择、确认、返回）
 *
 * @param menu 菜单全局结构体
 * @param cm 菜单组件指针
 * @return 菜单是否正在显示
 */
bool ui_components_context_menu_process(menu_t *menu, component_context_menu_t *cm) {
    if (!cm || cm->row_selected < 0) {
        return false;
    }

    component_context_menu_t *top = cm;
    cm = get_current_submenu(cm);

    // 按下返回键
    if (menu->actions.back) {
        if (cm->parent) {
            cm->parent->submenu = NULL;
        } else {
            cm->hide_pending = true;
        }
        sound_play_effect(SFX_EXIT);
    }
    // 按下确认键
    else if (menu->actions.enter) {
        // 打开子菜单
        if (cm->list[cm->row_selected].submenu) {
            cm->submenu = cm->list[cm->row_selected].submenu;
            ui_components_context_menu_init(cm->submenu);

            // 设置默认选中项
            if (cm->submenu->get_default_selection) {
                cm->submenu->row_selected = cm->submenu->get_default_selection(menu);
            } else {
                cm->submenu->row_selected = 0;
            }
            cm->submenu->parent = cm;
        } else if (cm->list[cm->row_selected].action) {
            bool stay = cm->list[cm->row_selected].stay;   // SC64SS: a setting: the menu stays, at its top
            cm->list[cm->row_selected].action(menu, cm->list[cm->row_selected].arg);
            if (stay) {
                top->submenu = NULL;
            } else {
                top->hide_pending = true;
            }
        }
        sound_play_effect(SFX_ENTER);
    }
    // 向上选择
    else if (menu->actions.go_up) {
        cm->row_selected--;
        if (cm->row_selected < 0) {
            cm->row_selected = 0;
        }
        sound_play_effect(SFX_CURSOR);
    }
    // 向下选择
    else if (menu->actions.go_down) {
        cm->row_selected++;
        if (cm->row_selected >= cm->row_count) {
            cm->row_selected = cm->row_count - 1;
        }
        sound_play_effect(SFX_CURSOR);
    }

    return true;
}

/**
 * @brief 绘制上下文菜单
 *
 * @param cm 菜单组件指针
 */
void ui_components_context_menu_draw(component_context_menu_t *cm) {
    if (!cm || cm->row_selected < 0) {
        return;
    }

    component_context_menu_t *top = cm;
    cm = get_current_submenu(cm);

    // 开始构建菜单文本
    rdpq_paragraph_builder_begin(
        &(rdpq_textparms_t) {
            .width = VISIBLE_AREA_WIDTH,
            .height = VISIBLE_AREA_HEIGHT,
            .align = ALIGN_CENTER,
            .valign = VALIGN_CENTER,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        NULL
    );

    // 绘制所有菜单项
    for (int i = 0; i < cm->row_count; i++) {
        const char *text = cm->list[i].text;
        rdpq_paragraph_builder_style(cm->list[i].gray ? STL_GRAY : STL_DEFAULT);   // SC64SS: a grayed row
        rdpq_paragraph_builder_span(text, strlen(text));
        if (cm->list[i + 1].text != NULL) {
            rdpq_paragraph_builder_newline();
        }
    }

    rdpq_paragraph_t *layout = rdpq_paragraph_builder_end();

    // 计算菜单宽高
    int width = (layout->bbox.x1 - layout->bbox.x0) + MESSAGEBOX_MARGIN;
    int height = (layout->bbox.y1 - layout->bbox.y0) + MESSAGEBOX_MARGIN;

    // 绘制菜单背景对话框
    ui_components_dialog_draw(width, height);

    // 计算高亮条位置
    int highlight_x0 = DISPLAY_CENTER_X - width / 2;
    int highlight_x1 = DISPLAY_CENTER_X + width / 2;
    int highlight_height = (layout->bbox.y1 - layout->bbox.y0) / layout->nlines;
    int highlight_y = VISIBLE_AREA_Y0 + layout->bbox.y0 + cm->row_selected * highlight_height;

    // 绘制选中高亮框
    ui_components_box_draw(
        highlight_x0,
        highlight_y,
        highlight_x1,
        highlight_y + highlight_height,
        CONTEXT_MENU_HIGHLIGHT_COLOR
    );

    // 渲染菜单文字
    rdpq_paragraph_render(layout, VISIBLE_AREA_X0, VISIBLE_AREA_Y0);
    rdpq_paragraph_free(layout);

    // 隐藏菜单
    if (top->hide_pending) {
        top->hide_pending = false;
        top->row_selected = -1;
    }
}