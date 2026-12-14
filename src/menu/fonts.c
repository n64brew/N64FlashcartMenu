#include <libdragon.h>

#include "fonts.h"
#include "utils/fs.h"

/**
 * @brief 加载默认字体（支持自定义字体覆盖）
 * @param custom_font_path 自定义字体路径（为 NULL 则使用默认）
 */
static void load_default_font(char *custom_font_path)
{
    // 默认使用系统自带字体（rom 分区内）
    char *font_path = "rom:/menu/fonts/default_4M.font64";
    //if (is_memory_expanded()) 
    {
        //font_path = "rom:/default_8M.font64";//大字库
    } 

    // 如果传入了自定义字体路径，且文件存在 → 使用自定义字体
    if (custom_font_path && file_exists(custom_font_path))
    {
        font_path = custom_font_path;
    }

    // 从文件加载字体到内存
    rdpq_font_t *default_font = rdpq_font_load(font_path);

    // 注册各种字体样式（颜色 + 风格）
    // 样式 0：默认白色（普通文字）
    rdpq_font_style(default_font, STL_DEFAULT, &((rdpq_fontstyle_t) {
        .color = RGBA32(0xFF, 0xFF, 0xFF, 0xFF)
    }));

    // 样式 1：绿色（提示/成功信息）
    rdpq_font_style(default_font, STL_GREEN, &((rdpq_fontstyle_t) {
        .color = RGBA32(0x70, 0xFF, 0x70, 0xFF)
    }));

    // 样式 2：蓝色（选中/高亮）
    rdpq_font_style(default_font, STL_BLUE, &((rdpq_fontstyle_t) {
        .color = RGBA32(0x70, 0xBC, 0xFF, 0xFF)
    }));

    // 样式 3：黄色（警告/提醒）
    rdpq_font_style(default_font, STL_YELLOW, &((rdpq_fontstyle_t) {
        .color = RGBA32(0xFF, 0xFF, 0x70, 0xFF)
    }));

    // 样式 4：橙色（菜单/操作）
    rdpq_font_style(default_font, STL_ORANGE, &((rdpq_fontstyle_t) {
        .color = RGBA32(0xFF, 0x99, 0x00, 0xFF)
    }));

    // 样式 5：红色（错误/警告）
    rdpq_font_style(default_font, STL_RED, &((rdpq_fontstyle_t) {
        .color = RGBA32(0xFF, 0x40, 0x40, 0xFF)
    }));

    // 样式 6：灰色（禁用/次要信息）
    rdpq_font_style(default_font, STL_GRAY, &((rdpq_fontstyle_t) {
        .color = RGBA32(0xA0, 0xA0, 0xA0, 0xFF)
    }));

    // 将加载好的字体注册为系统默认字体（ID: FNT_DEFAULT）
    rdpq_text_register_font(FNT_DEFAULT, default_font);
}

/**
 * @brief 字体系统初始化（入口函数）
 * @param custom_font_path 自定义字体路径（可为 NULL）
 */
void fonts_init(char *custom_font_path) {
    load_default_font(custom_font_path);
}