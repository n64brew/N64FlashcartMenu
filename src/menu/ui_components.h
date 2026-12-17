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
 * @brief File image Enumeration.
 * 
 * Enumeration for different types of file images used in the user interface.
 */
typedef enum {
    IMAGE_BOXART_FRONT,    /**< Boxart image from the front */
    IMAGE_BOXART_BACK,     /**< Boxart image from the back */
    IMAGE_BOXART_TOP,      /**< Boxart image from the top */
    IMAGE_BOXART_BOTTOM,   /**< Boxart image from the bottom */
    IMAGE_BOXART_LEFT,     /**< Boxart image from the left side */
    IMAGE_BOXART_RIGHT,    /**< Boxart image from the right side */
    IMAGE_GAMEPAK_FRONT,   /**< GamePak image from the front */
    IMAGE_GAMEPAK_BACK,    /**< GamePak image from the back */
    IMAGE_THUMBNAIL,       /**< File image thumbnail */
    IMAGE_TYPE_END         /**< List end marker */
} file_image_type_t;


typedef struct fat_file_attributes {
    bool is_read_only;    /**< Read-only attribute */
    bool is_hidden;       /**< Hidden attribute */
    bool is_system;       /**< System attribute */
    bool is_archive;      /**< Archive attribute */
} fat_file_attributes_t;


typedef struct zip_file_attributes {
    
    bool writeable;                             /**< File is writeable */
    bool encrypted;                             /**< File is encrypted */
    uint64_t compressed_size;                   /**< File size in bytes while compressed */
    uint32_t crc32;                             /**< Checksum for compressed files */
} zip_file_attributes_t;


typedef struct pak_file_attributes {
    bool is_controller_pak_dump;                /**< file is a controller pak dump */
    bool is_controller_pak_dump_note;           /**< file is a controller pak dump note */
} pak_file_attributes_t;


/** 
 * @brief File information Structure.
 * 
 * Structure with file information displayed used in the user interface.
 */
typedef struct {
    bool directory;                             /**< Directory rather than a file */
    time_t mtime;                               /**< Last modification time */
    uint64_t size;                              /**< File size in bytes */
    fat_file_attributes_t fat_file_attributes;  /**< FAT file attributes */
    zip_file_attributes_t zip_file_attributes;  /**< ZIP file attributes */
    pak_file_attributes_t pak_file_attributes;  /**< Additional attributes for pak files */
} file_info_t;

/**
 * @brief Draw a box component.
 * 
 * @param x0 Starting x-coordinate.
 * @param y0 Starting y-coordinate.
 * @param x1 Ending x-coordinate.
 * @param y1 Ending y-coordinate.
 * @param color Color of the box.
 */
void ui_components_box_draw(int x0, int y0, int x1, int y1, color_t color);

/**
 * @brief Draw a border component.
 * 
 * @param x0 Starting x-coordinate.
 * @param y0 Starting y-coordinate.
 * @param x1 Ending x-coordinate.
 * @param y1 Ending y-coordinate.
 */
void ui_components_border_draw(int x0, int y0, int x1, int y1);

/**
 * @brief Draw the layout component with tabs.
 */
void ui_components_layout_draw_tabbed(void);

/**
 * @brief Draw the layout component.
 */
void ui_components_layout_draw(void);

/**
 * @brief Draw a progress bar component.
 * 
 * @param x0 Starting x-coordinate.
 * @param y0 Starting y-coordinate.
 * @param x1 Ending x-coordinate.
 * @param y1 Ending y-coordinate.
 * @param progress Progress value (0.0 to 1.0).
 */
void ui_components_progressbar_draw(int x0, int y0, int x1, int y1, float progress);

/**
 * @brief Draw a seek bar component.
 * 
 * @param progress Progress value (0.0 to 1.0).
 */
void ui_components_seekbar_draw(float progress);

/**
 * @brief Draw a loader component.
 * 
 * @param position Position value (0.0 to 1.0).
 * @param msg Message to display, truncated to 30 characters.
 */
void ui_components_loader_draw(float progress, const char *msg);

/**
 * @brief Draw a scrollbar component.
 * 
 * @param x Starting x-coordinate.
 * @param y Starting y-coordinate.
 * @param width Width of the scrollbar.
 * @param height Height of the scrollbar.
 * @param position Current position.
 * @param items Total number of items.
 * @param visible_items Number of visible items.
 */
void ui_components_scrollbar_draw(int x, int y, int width, int height, int position, int items, int visible_items);

/**
 * @brief Draw a list scrollbar component.
 * 
 * @param position Current position.
 * @param items Total number of items.
 * @param visible_items Number of visible items.
 */
void ui_components_list_scrollbar_draw(int position, int items, int visible_items);

/**
 * @brief Draw a dialog component.
 * 
 * @param width Width of the dialog.
 * @param height Height of the dialog.
 */
void ui_components_dialog_draw(int width, int height);

/**
 * @brief Draw a message box component.
 * 
 * @param fmt Format string for the message.
 * @param ... Additional arguments for the format string.
 */
void ui_components_messagebox_draw(char *fmt, ...);

/**
 * @brief Draw the main text component.
 * 
 * @param style The font style.
 * @param align Horizontal alignment.
 * @param valign Vertical alignment.
 * @param fmt Format string for the text.
 * @param ... Additional arguments for the format string.
 */
void ui_components_main_text_draw(menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...);

/**
 * @brief Draw the actions bar text component.
 * 
 * @param style The font style.
 * @param align Horizontal alignment.
 * @param valign Vertical alignment.
 * @param fmt Format string for the text.
 * @param ... Additional arguments for the format string.
 */
void ui_components_actions_bar_text_draw(menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...);

/**
 * @brief Initialize the background component.
 * 
 * @param cache_location Location of the cache.
 */
void ui_components_background_init(char *cache_location);

/**
 * @brief Free the background component resources.
 */
void ui_components_background_free(void);

/**
 * @brief Free and delete the cached background image.
 */
void ui_components_background_clear(void);

/**
 * @brief Replace the background image.
 * 
 * @param image New background image.
 */
void ui_components_background_replace_image(surface_t *image);

/**
 * @brief Draw the background component.
 */
void ui_components_background_draw(void);

/**
 * @brief Return the current background image surface, or NULL if none is set.
 */
surface_t *ui_components_background_get_image(void);

/**
 * @brief Restore the background image from cache after temporarily freeing it.
 *
 * Cache data is loaded incrementally while drawing the background.
 */
void ui_components_background_reload(void);

/**
 * @brief Free only the in-memory image and display list, keeping the cache intact.
 */
void ui_components_background_image_free_only(void);

/**
 * @brief Return the reserved background decode surface, or NULL if unavailable.
 */
surface_t *ui_components_background_get_decode_buffer(void);

/**
 * @brief Draw the file list component.
 * 
 * @param list List of entries.
 * @param entries Number of entries.
 * @param selected Index of the selected entry.
 */
void ui_components_file_list_draw(entry_t *list, int entries, int selected);

/**
 * @brief Free file list component cached resources.
 */
void ui_components_file_list_free(void);

/**
 * @brief Free file list component cached resources.
 */
void ui_components_file_list_free(void);

/**
 * @brief Context menu structure.
 */
typedef struct component_context_menu {
    int row_count; /**< Number of rows in the context menu */
    int row_selected; /**< Index of the selected row */
    bool hide_pending; /**< Flag to indicate if hiding is pending */
    struct component_context_menu *parent; /**< Pointer to the parent context menu */
    struct component_context_menu *submenu; /**< Pointer to the submenu */
    int (*get_default_selection)(menu_t *menu); /**< Optional function to get the default selected row */
    struct {
        const char *text; /**< Text of the menu item */
        void (*action)(menu_t *menu, void *arg); /**< Action function for the menu item */
        void *arg; /**< Argument for the action function */
        struct component_context_menu *submenu; /**< Pointer to the submenu */
        bool gray; /**< SC64SS: drawn in gray (the action still runs, to say why) */
        bool stay; /**< SC64SS: a setting: the menu stays open after the action, at its top level */
    } list[]; /**< List of menu items */
} component_context_menu_t;

#define COMPONENT_CONTEXT_MENU_LIST_END { .text = NULL } /**< End marker for the context menu list */

/**
 * @brief Initialize the context menu component.
 * 
 * @param cm Pointer to the context menu structure.
 */
void ui_components_context_menu_init(component_context_menu_t *cm);

/**
 * @brief Show the context menu component.
 * 
 * @param cm Pointer to the context menu structure.
 */
void ui_components_context_menu_show(component_context_menu_t *cm);

/**
 * @brief Process the context menu component.
 * 
 * @param menu Pointer to the menu structure.
 * @param cm Pointer to the context menu structure.
 * @return True if the context menu was processed, false otherwise.
 */
bool ui_components_context_menu_process(menu_t *menu, component_context_menu_t *cm);

/**
 * @brief Draw the context menu component.
 * 
 * @param cm Pointer to the context menu structure.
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
};

/**
 * @brief Initialize the box art component.
 * 
 * @param storage_prefix Prefix for the storage location.
 * @param game_code Game code for the box art.
 * @param rom_title Title of the ROM (may be NULL). If used, it is sanitized for filesystem safety.
 * @param current_image_view Current image view type.
 * @return Pointer to the initialized box art component.
 */
component_boxart_t *ui_components_boxart_init(const char *storage_prefix, const char *game_code, const char *rom_title, file_image_type_t current_image_view);

/** Initialize boxart from an image buffer owned by the decoder. */
component_boxart_t *ui_components_boxart_init_mem(const char *filename, void *data, size_t size,
                                                  int max_width, int max_height);
component_boxart_t *ui_components_boxart_init_mem_into(const char *filename, void *data, size_t size,
                                                       int max_width, int max_height,
                                                       surface_t *output_buffer);

/**
 * @brief Free the box art component resources.
 * 
 * @param b Pointer to the box art component.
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
 * @brief Draw the tabs component.
 * 
 * @param text Array of tab labels.
 * @param count Number of tabs.
 * @param selected Index of the selected tab.
 * @param width Width of the tabs.
 */
void ui_components_tabs_draw(const char **text, int count, int selected, float width);

/**
 * @brief Draw the common part of the tabs component.
 * 
 * @param selected Index of the selected tab.
 */
void ui_components_tabs_common_draw(int selected);

/**
 * @brief Draw a value editor component.
 * 
 * @param header_text Array of header text for the values.
 * @param value_text Array of value text to be displayed.
 * @param count Number of values.
 * @param selected Index of the selected value.
 * @param width_adjustment Negative width adjustment of each value box.
 */
void ui_component_value_editor(const char **header_text, const char **value_text, int count, int selected, float width_adjustment);

/**
 * @brief Draw the file info component.
 * 
 * @param filename Name of the file for which to show the information.
 * @param info Metadata information of the file to be displayed.
 */
void ui_components_file_info_draw (char* filename, file_info_t *info);

#endif /* UI_COMPONENTS_H__ */
