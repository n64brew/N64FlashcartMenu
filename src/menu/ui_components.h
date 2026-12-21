/**
 * @file ui_components.h
 * @brief 菜单图形界面组件
 * @ingroup menu
 */

#ifndef UI_COMPONENTS_H__
#define UI_COMPONENTS_H__

#include <libdragon.h>
#include "menu_state.h"
#include "fonts.h"


/**
 * @brief 文件图像枚举。
 * 
 * 用户界面中使用的不同类型文件图像的枚举。
 */
typedef enum {
    IMAGE_BOXART_FRONT,    /**< 正面封面图 */
    IMAGE_BOXART_BACK,     /**< 背面封面图 */
    IMAGE_BOXART_TOP,      /**< 顶部封面图 */
    IMAGE_BOXART_BOTTOM,   /**< 底部封面图 */
    IMAGE_BOXART_LEFT,     /**< 左侧封面图 */
    IMAGE_BOXART_RIGHT,    /**< 右侧封面图 */
    IMAGE_GAMEPAK_FRONT,   /**< 正面 GamePak 图像 */
    IMAGE_GAMEPAK_BACK,    /**< 背面 GamePak 图像 */
    IMAGE_THUMBNAIL,       /**< 文件图像缩略图 */
    IMAGE_TYPE_END         /**< 列表结束标记 */
} file_image_type_t;


typedef struct fat_file_attributes {
    bool is_read_only;    /**< 只读属性 */
    bool is_hidden;       /**< 隐藏属性 */
    bool is_system;       /**< 系统属性 */
    bool is_archive;      /**< 归档属性 */
} fat_file_attributes_t;


typedef struct zip_file_attributes {
    
    bool writeable;                             /**< 文件可写 */
    bool encrypted;                             /**< 文件已加密 */
    uint64_t compressed_size;                   /**< 压缩时的文件大小（字节） */
    uint32_t crc32;                             /**< 压缩文件的校验和 */
} zip_file_attributes_t;


typedef struct pak_file_attributes {
    bool is_controller_pak_dump;                /**< 文件为 Controller Pak 转储 */
    bool is_controller_pak_dump_note;           /**< 文件为 Controller Pak 转储便签 */
} pak_file_attributes_t;


/**
 * @brief 文件信息结构体。
 * 
 * 用户界面中用于显示文件信息的结构体。
 */
typedef struct {
    bool directory;                             /**< 目录而非文件 */
    time_t mtime;                               /**< 最后修改时间 */
    uint64_t size;                              /**< 文件大小（字节） */
    fat_file_attributes_t fat_file_attributes;  /**< FAT 文件属性 */
    zip_file_attributes_t zip_file_attributes;  /**< ZIP 文件属性 */
    pak_file_attributes_t pak_file_attributes;  /**< pak 文件的附加属性 */
} file_info_t;

/**
 * @brief 绘制一个方框组件。
 * 
 * @param x0 起始 x 坐标。
 * @param y0 起始 y 坐标。
 * @param x1 结束 x 坐标。
 * @param y1 结束 y 坐标。
 * @param color 方框的颜色。
 */
void ui_components_box_draw(int x0, int y0, int x1, int y1, color_t color);

/**
 * @brief 绘制一个边框组件。
 * 
 * @param x0 起始 x 坐标。
 * @param y0 起始 y 坐标。
 * @param x1 结束 x 坐标。
 * @param y1 结束 y 坐标。
 */
void ui_components_border_draw(int x0, int y0, int x1, int y1);

/**
 * @brief 绘制带标签页的布局组件。
 */
void ui_components_layout_draw_tabbed(void);

/**
 * @brief 绘制布局组件。
 */
void ui_components_layout_draw(void);

/**
 * @brief 绘制一个进度条组件。
 * 
 * @param x0 起始 x 坐标。
 * @param y0 起始 y 坐标。
 * @param x1 结束 x 坐标。
 * @param y1 结束 y 坐标。
 * @param progress 进度值（0.0 到 1.0）。
 */
void ui_components_progressbar_draw(int x0, int y0, int x1, int y1, float progress);

/**
 * @brief 绘制一个拖动条组件。
 * 
 * @param progress 进度值（0.0 到 1.0）。
 */
void ui_components_seekbar_draw(float progress);

/**
 * @brief 绘制一个加载器组件。
 * 
 * @param position 位置值（0.0 到 1.0）。
 * @param msg 要显示的消息，截断为 30 个字符。
 */
void ui_components_loader_draw(float progress, const char *msg);

/**
 * @brief 绘制一个滚动条组件。
 * 
 * @param x 起始 x 坐标。
 * @param y 起始 y 坐标。
 * @param width 滚动条的宽度。
 * @param height 滚动条的高度。
 * @param position 当前位置。
 * @param items 项目总数。
 * @param visible_items 可见项目数。
 */
void ui_components_scrollbar_draw(int x, int y, int width, int height, int position, int items, int visible_items);

/**
 * @brief 绘制一个列表滚动条组件。
 * 
 * @param position 当前位置。
 * @param items 项目总数。
 * @param visible_items 可见项目数。
 */
void ui_components_list_scrollbar_draw(int position, int items, int visible_items);

/**
 * @brief 绘制一个对话框组件。
 * 
 * @param width 对话框的宽度。
 * @param height 对话框的高度。
 */
void ui_components_dialog_draw(int width, int height);

/**
 * @brief 绘制一个消息框组件。
 * 
 * @param fmt 消息的格式字符串。
 * @param ... 格式字符串的附加参数。
 */
void ui_components_messagebox_draw(char *fmt, ...);

/**
 * @brief 绘制主文本组件。
 * 
 * @param style 字体样式。
 * @param align 水平对齐方式。
 * @param valign 垂直对齐方式。
 * @param fmt 文本的格式字符串。
 * @param ... 格式字符串的附加参数。
 */
void ui_components_main_text_draw(menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...);

/**
 * @brief 绘制操作栏文本组件。
 * 
 * @param style 字体样式。
 * @param align 水平对齐方式。
 * @param valign 垂直对齐方式。
 * @param fmt 文本的格式字符串。
 * @param ... 格式字符串的附加参数。
 */
void ui_components_actions_bar_text_draw(menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...);

/**
 * @brief 初始化背景组件。
 * 
 * @param cache_location 缓存的位置。
 */
void ui_components_background_init(char *cache_location);

/**
 * @brief 释放背景组件资源。
 */
void ui_components_background_free(void);

/**
 * @brief 释放并删除缓存的背景图像。
 */
void ui_components_background_clear(void);

/**
 * @brief 替换背景图像。
 * 
 * @param image 新的背景图像。
 */
void ui_components_background_replace_image(surface_t *image);

/**
 * @brief 绘制背景组件。
 */
void ui_components_background_draw(void);

/**
 * @brief 返回当前背景图像表面，若未设置则返回 NULL。
 */
surface_t *ui_components_background_get_image(void);

/**
 * @brief 在临时释放后从缓存恢复背景图像。
 *
 * 绘制背景时会增量加载缓存数据。
 */
void ui_components_background_reload(void);

/**
 * @brief 仅释放内存中的图像和显示列表，保持缓存完整。
 */
void ui_components_background_image_free_only(void);

/**
 * @brief 返回保留的背景解码表面，若不可用则返回 NULL。
 */
surface_t *ui_components_background_get_decode_buffer(void);

/** 设置文件列表可用宽度；传 0 恢复全宽。 */
void ui_components_file_list_set_width(int width);

/**
 * @brief 绘制文件列表组件。
 *
 * @param list 条目列表。
 * @param entries 条目数量。
 * @param selected 选中条目的索引。
 * @param visible_items 可见条目数。
 * @param show_size 是否显示大小列。
 * @param column_header 可选列标题。
 * @param empty_message 列表为空时显示的消息。
 */
void ui_components_file_list_draw(
    entry_t *list,
    int entries,
    int selected,
    int visible_items,
    bool show_size,
    const char *column_header,
    const char *empty_message
);

/**
 * @brief 释放文件列表组件缓存的资源。
 */
void ui_components_file_list_free(void);

/**
 * @brief 上下文菜单结构体。
 */
typedef struct component_context_menu {
    int row_count; /**< 上下文菜单中的行数 */
    int row_selected; /**< 选中行的索引 */
    bool hide_pending; /**< 指示是否待隐藏的标志 */
    struct component_context_menu *parent; /**< 指向父上下文菜单的指针 */
    struct component_context_menu *submenu; /**< 指向子菜单的指针 */
    int (*get_default_selection)(menu_t *menu); /**< 获取默认选中行的可选函数 */
    struct {
        const char *text; /**< 菜单项文本 */
        void (*action)(menu_t *menu, void *arg); /**< 菜单项的动作函数 */
        void *arg; /**< 动作函数的参数 */
        struct component_context_menu *submenu; /**< 指向子菜单的指针 */
        bool gray; /**< SC64SS：以灰色绘制（动作仍会执行，以说明原因） */
        bool stay; /**< SC64SS：设置项：动作执行后菜单保持打开，并停留在顶层 */
    } list[]; /**< 菜单项列表 */
} component_context_menu_t;

#define COMPONENT_CONTEXT_MENU_LIST_END { .text = NULL } /**< 上下文菜单列表的结束标记 */

/**
 * @brief 初始化上下文菜单组件。
 * 
 * @param cm 指向上下文菜单结构的指针。
 */
void ui_components_context_menu_init(component_context_menu_t *cm);

/**
 * @brief 显示上下文菜单组件。
 * 
 * @param cm 指向上下文菜单结构的指针。
 */
void ui_components_context_menu_show(component_context_menu_t *cm);

/**
 * @brief 处理上下文菜单组件。
 * 
 * @param menu 指向菜单结构的指针。
 * @param cm 指向上下文菜单结构的指针。
 * @return 若已处理上下文菜单则返回 true，否则返回 false。
 */
bool ui_components_context_menu_process(menu_t *menu, component_context_menu_t *cm);

/**
 * @brief 绘制上下文菜单组件。
 * 
 * @param cm 指向上下文菜单结构的指针。
 */
void ui_components_context_menu_draw(component_context_menu_t *cm);


/* 前置声明 */
struct component_boxart_t;
typedef struct component_boxart_t component_boxart_t;

/**
 * @brief Boxart PNG 解码完成回调类型
 *
 * 当 PNG 解码器完成一张封面图的解码后，
 * 会通过该回调通知上层逻辑。
 *
 * 使用场景：
 * - 浏览器刷新预览
 * - 校验 generation（防止快速滚动产生过期任务）
 * - 将解码完成的封面加入缓存或显示
 *
 * 约定：
 * - 该回调由 PNG 解码器在解码完成后调用
 * - 禁止在回调中阻塞或执行耗时操作
 * - 回调只负责“通知”，不负责释放资源
 *
 * @param boxart 已解码完成的 Boxart 组件
 */
typedef void (*boxart_decoded_cb)(component_boxart_t *boxart);

/**
 * @brief 封面解码状态枚举
 */
typedef enum {
    BOXART_STATE_IDLE = 0,      /**< 空闲状态（未开始或已释放） */
    BOXART_STATE_LOADING,       /**< 正在异步解码中 */
    BOXART_STATE_COMPLETED,     /**< 解码成功完成 */
    BOXART_STATE_FAILED,        /**< 解码失败 */
    BOXART_STATE_ABORTED,       /**< 解码中断 */
} boxart_state_t;

/**
 * @brief 游戏封面结构体
 */
struct component_boxart_t {
    surface_t *image;          /**< 解码后的图像（未完成时为 NULL） */
    boxart_state_t state;      /**< 当前解码状态 */
    surface_t *output_buffer;   /**< 可选解码目标缓冲区，由调用方持有 */
    bool image_uses_output_buffer; /**< image 是否仅为外部缓冲区的描述符 */
    char *fallback_image_path; /**< 自定义预览解码失败后回退的元数据封面路径 */
};

/**
 * @brief 初始化封面图组件。
 * 
 * @param storage_prefix 存储位置的前缀。
 * @param game_code 封面图的游戏代码。
 * @param rom_title ROM 标题（可能为 NULL）。若使用，会对其进行清理以保证文件系统安全。
 * @param current_image_view 当前图像视图类型。
 * @return 指向已初始化封面图组件的指针。
 */
component_boxart_t *ui_components_boxart_init(const char *storage_prefix, const char *game_code, const char *rom_title, file_image_type_t current_image_view);
/**
 * 优先从 ROM 同目录的 boxart/<文件名>.png 加载自定义封面；未启用自定义预览、
 * 文件不存在或解码失败时，回退到元数据封面。
 */
component_boxart_t *ui_components_boxart_init_for_rom_path(
    const char *rom_path, const char *storage_prefix, const char *game_code,
    const char *rom_title, file_image_type_t current_image_view,
    bool preview_enabled);

/** 从解码器拥有的图像缓冲区初始化封面图。 */
component_boxart_t *ui_components_boxart_init_mem(const char *filename, void *data, size_t size,
                                                  int max_width, int max_height);
component_boxart_t *ui_components_boxart_init_mem_into(const char *filename, void *data, size_t size,
                                                       int max_width, int max_height,
                                                       surface_t *output_buffer);

/**
 * @brief 释放封面图组件资源。
 * 
 * @param b 指向封面图组件的指针。
 */
void ui_components_boxart_free(component_boxart_t *b);

/**
 * @brief 绘制封面图或加载占位框
 *
 * @param b        封面组件指针
 * @param opt_x    可选 X 坐标（传 -1 则使用默认 BOXART_X）
 * @param opt_y    可选 Y 坐标（传 -1 则使用默认 BOXART_Y）
 */
void ui_components_boxart_draw(component_boxart_t *b, int opt_x, int opt_y);

/**
 * @brief 绘制封面图：按宽度等比缩放，X轴居中且Y轴以底边为基准对齐。
 * 
 * @details 该函数强制将图像宽度缩放至 BOXART_WIDTH_MAX。
 *          利用 RDPQ 的 cx/cy 变换原点特性，将 (center_x, opt_y) 作为缩放后图像的【底部中心点】。
 *          X 轴自然水平居中；Y 轴则以该底边中心点为基准向上延伸。
 * 
 * @note    ⚠️ 警告：由于是按宽度强制拉伸，如果原图极高极窄，缩放后的图像可能会超出屏幕上边界。
 *          请确保底层 rdpq_tex_blit 具备硬件级视口裁剪能力。
 * 
 * @param b         指向 component_boxart_t 结构体的指针，包含待绘制的图像数据。
 *                  若为 NULL 或内部 image 为空，函数将安全返回。
 * @param center_x  目标绘制区域在水平方向上的绝对中心点 X 坐标。
 * @param opt_y     目标绘制区域在垂直方向上的底边 Y 坐标（传 -1 使用默认值 BOXART_Y）。
 */
void ui_components_boxart_draw_bottom_center(
    component_boxart_t *b,
    int center_x,
    int opt_y);

/**
 * @brief 绘制标签页组件。
 * 
 * @param text 标签页标签数组。
 * @param count 标签页数量。
 * @param selected 选中标签页的索引。
 * @param width 标签页的宽度。
 */
void ui_components_tabs_draw(const char **text, int count, int selected, float width);

/**
 * @brief 绘制标签页组件的公共部分。
 * 
 * @param selected 选中标签页的索引。
 */
void ui_components_tabs_common_draw(int selected);

/**
 * @brief 绘制值编辑器组件。
 * 
 * @param header_text 各值的标题文本数组。
 * @param value_text 要显示的值文本数组。
 * @param count 值的数量。
 * @param selected 选中值的索引。
 * @param width_adjustment 每个值框的负宽度调整量。
 */
void ui_component_value_editor(const char **header_text, const char **value_text, int count, int selected, float width_adjustment);

/**
 * @brief 绘制文件信息组件。
 * 
 * @param filename 要显示信息的文件名。
 * @param info 要显示的文件元数据信息。
 */
void ui_components_file_info_draw (char* filename, file_info_t *info);

#endif /* UI_COMPONENTS_H__ */
