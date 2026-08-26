/**
 * @file fonts.h
 * @brief 菜单字体管理
 * @ingroup menu 
 */

#ifndef FONTS_H__
#define FONTS_H__

/**
 * @brief 字体类型枚举
 * 
 * 定义菜单系统中可使用的所有字体类型
 */
typedef enum {
    FNT_DEFAULT = 1, /**< 默认字体 */
} menu_font_type_t;

/**
 * @brief 字体样式（颜色）枚举
 * 
 * 定义菜单系统中可使用的所有字体显示样式（主要为颜色区分）
 */
typedef enum {
    STL_DEFAULT = 0, /**< 默认样式 */
    STL_GREEN,       /**< 绿色样式 */
    STL_BLUE,        /**< 蓝色样式 */
    STL_YELLOW,      /**< 黄色样式 */
    STL_ORANGE,      /**< 橙色样式 */
    STL_RED,         /**< 红色样式 */
    STL_GRAY,        /**< 灰色样式 */
} menu_font_style_t;

/**
 * @brief 初始化字体系统
 * 
 * 初始化菜单使用的字体资源，可从指定路径加载自定义字体
 * 
 * @param custom_font_path 自定义字体文件路径
 */
void fonts_init(char *custom_font_path);

#endif /* FONTS_H__ */