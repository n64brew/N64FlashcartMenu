/**
 * @file view_error.c
 * @brief 错误提示界面实现
 */

#include "views.h"
#include "../sound.h"
#include "../lang.h"

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    /* 按 B 键返回文件浏览器 */
    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    /* 显示错误信息 */
    if (menu->error_message) {
        ui_components_messagebox_draw("%s", menu->error_message);
    } else {
        ui_components_messagebox_draw(
            "%s",
            _T(STR_ERROR_UNKNOWN)
        );
    }

    rdpq_detach_show();
}

/* =========================
   视图清理
   ========================= */

static void deinit(menu_t *menu) {
    menu->error_message = NULL;
    menu->flashcart_err = FLASHCART_OK;
}

/* =========================
   视图生命周期
   ========================= */

void view_error_init(menu_t *menu) {
    /* 如果是烧录卡相关错误，输出调试信息 */
    if (menu->flashcart_err != FLASHCART_OK) {
        debugf(
            "烧录卡错误 [%d]：%s\n",
            menu->flashcart_err,
            flashcart_convert_error_message(menu->flashcart_err)
        );
    }
}

void view_error_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    /* 离开错误界面时进行清理 */
    if (menu->next_mode != MENU_MODE_ERROR) {
        deinit(menu);
    }
}

/* =========================
   对外接口
   ========================= */

void menu_show_error(menu_t *menu, char *error_message) {
    /* 播放错误音效并切换到错误界面 */
    sound_play_effect(SFX_ERROR);
    // 关闭错误提示后总是返回文件浏览器（见上方的 process()），因此任何
    // 待处理的“历史记录/收藏”加载目标也必须在此处放弃；否则，某个
    // 在一次往返过程中保留该目标的模式（例如 ROM 信息界面把描述
    // 交给文本查看器）在错误使其偏离该往返流程后，可能仍会保留它，
    // 导致之后一次无关的浏览器选择因这个过期条目而被忽略，
    // 而不是使用新的选择。
    menu->load.load_history_id = -1;
    menu->load.load_favorite_id = -1;
    menu->next_mode = MENU_MODE_ERROR;
    menu->error_message = error_message;
}