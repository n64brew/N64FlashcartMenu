/**
 * @file constants.h
 * @brief 菜单系统 UI 组件的布局与颜色常量定义
 * @ingroup ui_components
 *
 * 本文件定义了所有 UI 组件共用的布局、尺寸与颜色常量，
 * 用于保证菜单界面的一致性和可维护性。
 */

#ifndef COMPONENTS_CONSTANTS_H__
#define COMPONENTS_CONSTANTS_H__

/* =========================
   标签页高度
   ========================= */

/**
 * @def TAB_HEIGHT
 * @brief 主菜单标签页高度（像素）
 */
#define TAB_HEIGHT (20)

/* =========================
   边框厚度
   ========================= */

/**
 * @def BORDER_THICKNESS
 * @brief UI 边框厚度（像素）
 */
#define BORDER_THICKNESS (4)

/* =========================
   显示分辨率
   ========================= */

/**
 * @def DISPLAY_WIDTH
 * @brief 屏幕宽度（像素）
 */
#define DISPLAY_WIDTH  (640)

/**
 * @def DISPLAY_HEIGHT
 * @brief 屏幕高度（像素）
 */
#define DISPLAY_HEIGHT (480)

/**
 * @def DISPLAY_CENTER_X
 * @brief 屏幕水平中心坐标
 */
#define DISPLAY_CENTER_X (DISPLAY_WIDTH / 2)

/**
 * @def DISPLAY_CENTER_Y
 * @brief 屏幕垂直中心坐标
 */
#define DISPLAY_CENTER_Y (DISPLAY_HEIGHT / 2)

/* =========================
   过扫描边距（Overscan）
   ========================= */

/**
 * @def OVERSCAN_WIDTH
 * @brief 水平方向过扫描边距（像素）
 */
#define OVERSCAN_WIDTH  (32)

/**
 * @def OVERSCAN_HEIGHT
 * @brief 垂直方向过扫描边距（像素）
 */
#define OVERSCAN_HEIGHT (24)

/* =========================
   可见区域
   ========================= */

/**
 * @def VISIBLE_AREA_X0
 * @brief 可见区域左上角 X 坐标
 */
#define VISIBLE_AREA_X0 (OVERSCAN_WIDTH)

/**
 * @def VISIBLE_AREA_Y0
 * @brief 可见区域左上角 Y 坐标
 */
#define VISIBLE_AREA_Y0 (OVERSCAN_HEIGHT)

/**
 * @def VISIBLE_AREA_X1
 * @brief 可见区域右下角 X 坐标
 */
#define VISIBLE_AREA_X1 (DISPLAY_WIDTH - OVERSCAN_WIDTH)

/**
 * @def VISIBLE_AREA_Y1
 * @brief 可见区域右下角 Y 坐标
 */
#define VISIBLE_AREA_Y1 (DISPLAY_HEIGHT - OVERSCAN_HEIGHT)

/**
 * @def VISIBLE_AREA_WIDTH
 * @brief 可见区域宽度（像素）
 */
#define VISIBLE_AREA_WIDTH  (VISIBLE_AREA_X1 - VISIBLE_AREA_X0)

/**
 * @def VISIBLE_AREA_HEIGHT
 * @brief 可见区域高度（像素）
 */
#define VISIBLE_AREA_HEIGHT (VISIBLE_AREA_Y1 - VISIBLE_AREA_Y0)

/* =========================
   操作栏分隔线
   ========================= */

/**
 * @def LAYOUT_ACTIONS_SEPARATOR_Y
 * @brief 操作栏分隔线 Y 坐标
 */
#define LAYOUT_ACTIONS_SEPARATOR_Y (400)

/* =========================
   进度条（Seekbar）
   ========================= */

#define SEEKBAR_HEIGHT  (24)
#define SEEKBAR_WIDTH   (524)
#define SEEKBAR_X       (DISPLAY_CENTER_X - (SEEKBAR_WIDTH / 2))
#define SEEKBAR_Y       (VISIBLE_AREA_Y1 - SEEKBAR_HEIGHT - 80)

/* =========================
   加载条（Loader）
   ========================= */

#define LOADER_WIDTH  (320)
#define LOADER_HEIGHT (24)
#define LOADER_X      (DISPLAY_CENTER_X - (LOADER_WIDTH / 2))
#define LOADER_Y      (DISPLAY_CENTER_Y - (LOADER_HEIGHT / 2) - 8)

/* =========================
   消息框
   ========================= */

#define MESSAGEBOX_MAX_WIDTH  (360)
#define MESSAGEBOX_MARGIN     (32)

/* =========================
   文本边距与行距
   ========================= */

#define TEXT_MARGIN_HORIZONTAL   (10)
#define TEXT_MARGIN_VERTICAL     (6)
#define TEXT_OFFSET_VERTICAL     (1)
#define TEXT_LINE_SPACING_ADJUST (0)

/* =========================
   封面图（Boxart）
   ========================= */

#define BOXART_WIDTH        (158)
#define BOXART_HEIGHT       (112)

#define BOXART_WIDTH_DD     (129)
#define BOXART_HEIGHT_DD    (112)

#define BOXART_WIDTH_MAX    (158)
#define BOXART_HEIGHT_MAX   (158)

#define BOXART_X            (VISIBLE_AREA_X1 - BOXART_WIDTH - 24)
#define BOXART_Y            (LAYOUT_ACTIONS_SEPARATOR_Y - BOXART_HEIGHT - 24)

#define BOXART_X_JP         (VISIBLE_AREA_X1 - BOXART_WIDTH_MAX + 21)
#define BOXART_Y_JP         (LAYOUT_ACTIONS_SEPARATOR_Y - BOXART_HEIGHT_MAX - 24)

#define BOXART_X_DD         (VISIBLE_AREA_X1 - BOXART_WIDTH_DD - 23)
#define BOXART_Y_DD         (LAYOUT_ACTIONS_SEPARATOR_Y - BOXART_HEIGHT_DD - 24)

/* =========================
   列表滚动条
   ========================= */

#define LIST_SCROLLBAR_WIDTH   (12)
#define LIST_SCROLLBAR_HEIGHT  \
    (LAYOUT_ACTIONS_SEPARATOR_Y - OVERSCAN_HEIGHT - TAB_HEIGHT - BORDER_THICKNESS)

#define LIST_SCROLLBAR_X (VISIBLE_AREA_X1 - LIST_SCROLLBAR_WIDTH)
#define LIST_SCROLLBAR_Y (VISIBLE_AREA_Y0 + TAB_HEIGHT + BORDER_THICKNESS)

/* =========================
   文件列表
   ========================= */

#define LIST_ENTRIES                (19)
#define FILE_LIST_MAX_WIDTH        (480)
#define FILE_LIST_HIGHLIGHT_WIDTH  \
    (VISIBLE_AREA_X1 - VISIBLE_AREA_X0 - LIST_SCROLLBAR_WIDTH)

#define FILE_LIST_HIGHLIGHT_X (VISIBLE_AREA_X0)

/* =========================
   颜色定义（RGBA8888）
   ========================= */

/* 背景 */
#define BACKGROUND_EMPTY_COLOR      RGBA32(0x00, 0x00, 0x00, 0xFF)
#define BACKGROUND_OVERLAY_COLOR    RGBA32(0x00, 0x00, 0x00, 0xA0)

/* 边框 */
#define BORDER_COLOR                RGBA32(0xFF, 0xFF, 0xFF, 0xFF)

/* 进度条 */
#define PROGRESSBAR_BG_COLOR        RGBA32(0x00, 0x00, 0x00, 0xFF)
#define PROGRESSBAR_DONE_COLOR      RGBA32(0x3B, 0x7C, 0xF5, 0xFF)

/* 滚动条 */
#define SCROLLBAR_BG_COLOR          RGBA32(0x3F, 0x3F, 0x3F, 0xFF)
#define SCROLLBAR_INACTIVE_COLOR    RGBA32(0x5F, 0x5F, 0x5F, 0xFF)
#define SCROLLBAR_POSITION_COLOR    RGBA32(0x7F, 0x7F, 0x7F, 0xFF)

/* 对话框 */
#define DIALOG_BG_COLOR             RGBA32(0x00, 0x00, 0x00, 0xFF)

/* 封面占位 */
#define BOXART_LOADING_COLOR        RGBA32(0x00, 0x00, 0x00, 0xFF)

/* 高亮 */
#define FILE_LIST_HIGHLIGHT_COLOR       RGBA32(0x7F, 0x7F, 0x7F, 0xFF)
#define CONTEXT_MENU_HIGHLIGHT_COLOR    RGBA32(0x7F, 0x7F, 0x7F, 0xFF)

/* 标签页 */
#define TAB_INACTIVE_BORDER_COLOR       RGBA32(0x5F, 0x5F, 0x5F, 0xFF)
#define TAB_ACTIVE_BORDER_COLOR         RGBA32(0xFF, 0xFF, 0xFF, 0xFF)
#define TAB_INACTIVE_BACKGROUND_COLOR    RGBA32(0x3F, 0x3F, 0x3F, 0xFF)
#define TAB_ACTIVE_BACKGROUND_COLOR      RGBA32(0x6F, 0x6F, 0x6F, 0xFF)

#endif /* COMPONENTS_CONSTANTS_H__ */