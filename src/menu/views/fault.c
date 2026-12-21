/**
 * @file view_fault.c
 * @brief 致命错误界面（不可恢复错误）
 */

#include "views.h"

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    /* 红色背景，表示严重错误 */
    rdpq_clear(RGBA32(0x7F, 0x00, 0x00, 0xFF));

    /* 固件版本要求提示 */
    const char *firmware_message =
        "最低支持的固件版本：\n64Drive：2.05 及以上\nEverDrive-64：??? 及以上\nSummerCart64：2.17.0 及以上";

    ui_components_messagebox_draw(
        "⚠ 发生致命错误 ⚠\n\n%s\n\n%s",
        flashcart_convert_error_message(menu->flashcart_err),
        (menu->flashcart_err == FLASHCART_ERR_OUTDATED)
            ? firmware_message
            : ""
    );

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_fault_init(menu_t *menu) {
    /* 当前无需初始化 */
}

void view_fault_display(menu_t *menu, surface_t *display) {
    draw(menu, display);
}