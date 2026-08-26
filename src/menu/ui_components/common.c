/**
 * @file common.c
 * @brief 通用 UI 组件实现
 * @ingroup ui_components
 */

#include <stdarg.h>

#include "../ui_components.h"
#include "../fonts.h"
#include "constants.h"

/**
 * @brief 绘制纯色填充矩形
 * 
 * @param x0    左上角 X 坐标
 * @param y0    左上角 Y 坐标
 * @param x1    右下角 X 坐标
 * @param y1    右下角 Y 坐标
 * @param color 填充颜色
 */
void ui_components_box_draw(int x0, int y0, int x1, int y1, color_t color) {
    rdpq_mode_push();
        rdpq_set_mode_fill(color);
        rdpq_fill_rectangle(x0, y0, x1, y1);
    rdpq_mode_pop();
}

/**
 * @brief 内部函数：绘制指定颜色的边框
 * 
 * @param x0    左上角 X 坐标
 * @param y0    左上角 Y 坐标
 * @param x1    右下角 X 坐标
 * @param y1    右下角 Y 坐标
 * @param color 边框颜色
 */
static void ui_components_border_draw_internal(int x0, int y0, int x1, int y1, color_t color) {
    rdpq_mode_push();
        rdpq_set_mode_fill(color);
        // 绘制上边框
        rdpq_fill_rectangle(x0 - BORDER_THICKNESS, y0 - BORDER_THICKNESS, x1 + BORDER_THICKNESS, y0);
        // 绘制下边框
        rdpq_fill_rectangle(x0 - BORDER_THICKNESS, y1, x1 + BORDER_THICKNESS, y1 + BORDER_THICKNESS);
        // 绘制左边框
        rdpq_fill_rectangle(x0 - BORDER_THICKNESS, y0, x0, y1);
        // 绘制右边框
        rdpq_fill_rectangle(x1, y0, x1 + BORDER_THICKNESS, y1);
    rdpq_mode_pop();
}

/**
 * @brief 绘制默认颜色的边框
 * 
 * @param x0 左上角 X 坐标
 * @param y0 左上角 Y 坐标
 * @param x1 右下角 X 坐标
 * @param y1 右下角 Y 坐标
 */
void ui_components_border_draw(int x0, int y0, int x1, int y1) {
    ui_components_border_draw_internal(x0, y0, x1, y1, BORDER_COLOR);
}

/**
 * @brief 绘制带标签页的布局边框
 */
void ui_components_layout_draw_tabbed(void) {
    // 绘制主区域边框（避开顶部标签高度）
    ui_components_border_draw(
        VISIBLE_AREA_X0,
        VISIBLE_AREA_Y0 + TAB_HEIGHT + BORDER_THICKNESS,
        VISIBLE_AREA_X1,
        VISIBLE_AREA_Y1
    );

    // 绘制底部操作栏分隔线
    ui_components_box_draw(
        VISIBLE_AREA_X0,
        LAYOUT_ACTIONS_SEPARATOR_Y,
        VISIBLE_AREA_X1,
        LAYOUT_ACTIONS_SEPARATOR_Y + BORDER_THICKNESS,
        BORDER_COLOR
    );
}

/**
 * @brief 绘制普通布局边框
 */
void ui_components_layout_draw(void) {
    // 绘制主区域边框
    ui_components_border_draw(
        VISIBLE_AREA_X0,
        VISIBLE_AREA_Y0,
        VISIBLE_AREA_X1,
        VISIBLE_AREA_Y1
    );
    // 绘制底部操作栏分隔线
    ui_components_box_draw(
        VISIBLE_AREA_X0,
        LAYOUT_ACTIONS_SEPARATOR_Y,
        VISIBLE_AREA_X1,
        LAYOUT_ACTIONS_SEPARATOR_Y + BORDER_THICKNESS,
        BORDER_COLOR
    );
}

/**
 * @brief 绘制进度条
 * 
 * @param x0       左上角 X 坐标
 * @param y0       左上角 Y 坐标
 * @param x1       右下角 X 坐标
 * @param y1       右下角 Y 坐标
 * @param progress 进度值（0.0 ~ 1.0）
 */
void ui_components_progressbar_draw(int x0, int y0, int x1, int y1, float progress) {    
    float progress_width = progress * (x1 - x0);

    // 已完成部分
    ui_components_box_draw(x0, y0, x0 + progress_width, y1, PROGRESSBAR_DONE_COLOR);
    // 未完成部分
    ui_components_box_draw(x0 + progress_width, y0, x1, y1, PROGRESSBAR_BG_COLOR);
}

/**
 * @brief 绘制拖动条（音乐/视频进度）
 * 
 * @param position 位置值（0.0 ~ 1.0）
 */
void ui_components_seekbar_draw(float position) {
    int x0 = SEEKBAR_X;
    int y0 = SEEKBAR_Y;
    int x1 = SEEKBAR_X + SEEKBAR_WIDTH;
    int y1 = SEEKBAR_Y + SEEKBAR_HEIGHT;

    ui_components_border_draw(x0, y0, x1, y1);
    ui_components_progressbar_draw(x0, y0, x1, y1, position);
}

/**
 * @brief 绘制加载弹窗（带进度+文字）
 * 
 * @param progress 进度值（0.0 ~ 1.0）
 * @param msg      显示文本（最多30字符）
 */
void ui_components_loader_draw(float progress, const char *msg) {
    int x0 = LOADER_X;
    int y0 = LOADER_Y;
    int x1 = LOADER_X + LOADER_WIDTH;
    int y1 = LOADER_Y + LOADER_HEIGHT;

    ui_components_border_draw(x0, y0, x1, y1);
    ui_components_progressbar_draw(x0, y0, x1, y1, progress);

    if (msg != NULL) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_CENTER,
            "\n%.30s",
            msg
        );
    }
}

/**
 * @brief 绘制滚动条
 * 
 * @param x             左上角 X 坐标
 * @param y             左上角 Y 坐标
 * @param width         滚动条宽度
 * @param height        滚动条高度
 * @param position      当前选中项索引
 * @param items         总项目数
 * @param visible_items 可见项目数
 */
void ui_components_scrollbar_draw(int x, int y, int width, int height, int position, int items, int visible_items) {
    if (items <= 1 || items <= visible_items) {
        // 无需滚动：显示灰色占位
        ui_components_box_draw(x, y, x + width, y + height, SCROLLBAR_INACTIVE_COLOR);
    } else {
        // 计算滑块高度与位置
        int scroll_height = (int)((visible_items / (float)(items)) * height);
        float scroll_position = ((position / (float)(items - 1)) * (height - scroll_height));

        // 滚动条背景
        ui_components_box_draw(x, y, x + width, y + height, SCROLLBAR_BG_COLOR);
        // 滚动条滑块
        ui_components_box_draw(x, y + scroll_position, x + width, y + scroll_position + scroll_height, SCROLLBAR_POSITION_COLOR);
    }
}

/**
 * @brief 绘制列表专用滚动条
 * 
 * @param position      当前选中项索引
 * @param items         总项目数
 * @param visible_items 可见项目数
 */
void ui_components_list_scrollbar_draw(int position, int items, int visible_items) {
    ui_components_scrollbar_draw(
        LIST_SCROLLBAR_X,
        LIST_SCROLLBAR_Y,
        LIST_SCROLLBAR_WIDTH,
        LIST_SCROLLBAR_HEIGHT,
        position,
        items,
        visible_items
    );
}

/**
 * @brief 绘制对话框背景
 * 
 * @param width  对话框宽度
 * @param height 对话框高度
 */
void ui_components_dialog_draw(int width, int height) {
    int x0 = DISPLAY_CENTER_X - (width / 2);
    int y0 = DISPLAY_CENTER_Y - (height / 2);
    int x1 = DISPLAY_CENTER_X + (width / 2);
    int y1 = DISPLAY_CENTER_Y + (height / 2);

    ui_components_border_draw(x0, y0, x1, y1);
    ui_components_box_draw(x0, y0, x1, y1, DIALOG_BG_COLOR);
}

/**
 * @brief 绘制格式化文本消息框
 * 
 * @param fmt 格式化字符串
 * @param ... 可变参数
 */
void ui_components_messagebox_draw(char *fmt, ...) {
    char buffer[512];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, fmt, va);
    va_end(va);

    int paragraph_nbytes = nbytes;

    // 构建自动换行文本段落
    rdpq_paragraph_t *paragraph = rdpq_paragraph_build(&(rdpq_textparms_t) {
        .width = MESSAGEBOX_MAX_WIDTH,
        .height = VISIBLE_AREA_HEIGHT,
        .align = ALIGN_CENTER,
        .valign = VALIGN_CENTER,
        .wrap = WRAP_WORD,
        .line_spacing = TEXT_LINE_SPACING_ADJUST,
    }, FNT_DEFAULT, formatted, &paragraph_nbytes);

    if (formatted != buffer) {
        free(formatted);
    }

    // 绘制背景对话框
    ui_components_dialog_draw(
        paragraph->bbox.x1 - paragraph->bbox.x0 + MESSAGEBOX_MARGIN,
        paragraph->bbox.y1 - paragraph->bbox.y0 + MESSAGEBOX_MARGIN
    );

    // 渲染文本
    rdpq_paragraph_render(paragraph, DISPLAY_CENTER_X - (MESSAGEBOX_MAX_WIDTH / 2), VISIBLE_AREA_Y0);

    rdpq_paragraph_free(paragraph);
}

/**
 * @brief 绘制主区域格式化文本
 * 
 * @param style   字体样式
 * @param align   水平对齐
 * @param valign  垂直对齐
 * @param fmt     格式化字符串
 * @param ...     可变参数
 */
void ui_components_main_text_draw(menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...) {
    char buffer[1024];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, fmt, va);
    va_end(va);

    rdpq_text_printn(
        &(rdpq_textparms_t) {
            .style_id = style,
            .width = VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
            .height = LAYOUT_ACTIONS_SEPARATOR_Y - OVERSCAN_HEIGHT - (TEXT_MARGIN_VERTICAL * 2),
            .align = align,
            .valign = valign,
            .wrap = WRAP_WORD,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL,
        formatted,
        nbytes
    );

    if (formatted != buffer) {
        free(formatted);
    }
}

/**
 * @brief 绘制底部操作栏文本
 * 
 * @param style   字体样式
 * @param align   水平对齐
 * @param valign  垂直对齐
 * @param fmt     格式化字符串
 * @param ...     可变参数
 */
void ui_components_actions_bar_text_draw(menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...) {
    char buffer[256];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, fmt, va);
    va_end(va);

    rdpq_text_printn(
        &(rdpq_textparms_t) {
            .style_id = style,
            .width = VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
            .height = VISIBLE_AREA_Y1 - LAYOUT_ACTIONS_SEPARATOR_Y - BORDER_THICKNESS - (TEXT_MARGIN_VERTICAL * 2),
            .align = align,
            .valign = valign,
            .wrap = WRAP_ELLIPSES,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        LAYOUT_ACTIONS_SEPARATOR_Y + BORDER_THICKNESS + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL,
        formatted,
        nbytes
    );

    if (formatted != buffer) {
        free(formatted);
    }
}

/**
 * @brief 绘制标签页（TAB）切换栏
 * 
 * @param text     标签文本数组
 * @param count    标签数量
 * @param selected 选中标签索引
 * @param width    单个标签宽度
 */
void ui_components_tabs_draw(const char **text, int count, int selected, float width ) {
    float starting_x = VISIBLE_AREA_X0;

    float x = starting_x;
    float y = OVERSCAN_HEIGHT;    
    float height = TAB_HEIGHT;

    // 先绘制所有未选中标签
    for(int i=0;i< count;i++) {
        if(i != selected) {
            ui_components_box_draw(
                x, y,
                x + width, y + height,
                TAB_INACTIVE_BACKGROUND_COLOR
            );

            ui_components_border_draw_internal(
                x, y,
                x + width, y + height,
                TAB_INACTIVE_BORDER_COLOR
            );
        }
        x += width;
    }
    
    // 再绘制选中标签（显示在最上层）
    if(selected >= 0 && selected < count) {
        x = starting_x + (width * selected);

        ui_components_box_draw(
            x, y,
            x + width, y + height,
            TAB_ACTIVE_BACKGROUND_COLOR
        );

        ui_components_border_draw_internal(
            x, y,
            x + width, y + height,
            TAB_ACTIVE_BORDER_COLOR
        );
    }

    // 绘制标签文字
    rdpq_textparms_t tab_textparms = {
        .width = width,
        .height = 24,
        .align = ALIGN_CENTER,
        .wrap = WRAP_NONE
    };
    x = starting_x;
    for(int i=0;i< count;i++) {
        rdpq_text_print(
            &tab_textparms,
            FNT_DEFAULT,
            x, y,
            text[i]
        );
        x += width;
    }
}

/**
 * @brief 绘制数值编辑器（多选项横向切换）
 * 
 * @param header_text     标题文本数组
 * @param value_text      数值文本数组
 * @param count           项目数量
 * @param selected        选中项索引
 * @param width_adjustment 宽度调整系数
 */
void ui_component_value_editor(const char **header_text, const char **value_text, int count, int selected, float width_adjustment ) {
    float field_width = (VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2)) / width_adjustment;
    float starting_x = DISPLAY_CENTER_X - (field_width * count / 2.0f);

    float x = starting_x;
    float y = DISPLAY_CENTER_Y;    
    float height = TAB_HEIGHT;

    // 绘制未选中项
    for(int i=0;i< count;i++) {
        if(i != selected) {
            ui_components_box_draw(
                x, y,
                x + field_width, y + height + 24,
                TAB_INACTIVE_BACKGROUND_COLOR
            );
        }
        x += field_width;
    }
    
    // 绘制选中项
    if(selected >= 0 && selected < count) {
        x = starting_x + (field_width * selected);

        ui_components_box_draw(
            x, y,
            x + field_width, y + height + 24,
            TAB_ACTIVE_BACKGROUND_COLOR
        );
    }

    // 绘制标题与数值文字
    rdpq_textparms_t value_textparms = {
        .width = field_width,
        .height = 24,
        .align = ALIGN_CENTER,
        .wrap = WRAP_NONE
    };
    x = starting_x;
    for(int i=0;i< count;i++) {
        rdpq_text_print(&value_textparms, FNT_DEFAULT, x, y, header_text[i]);
        rdpq_text_print(&value_textparms, FNT_DEFAULT, x, y + 24, value_text[i]);
        x += field_width;
    }

    // 绘制整体外框
    ui_components_border_draw(starting_x, y, x, y + height + 24);
}