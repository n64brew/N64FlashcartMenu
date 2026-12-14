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
    // Dismissing an error always leads back to the browser (see process() above), so any
    // pending History/Favorites load target must be abandoned here too; otherwise a mode
    // that preserves it across a round-trip (e.g. the ROM info screen handing a
    // description off to the text viewer) could leave it set after an error diverts away
    // from that round-trip, causing a later, unrelated browser selection to be ignored in
    // favor of the stale entry.
    menu->load.load_history_id = -1;
    menu->load.load_favorite_id = -1;
    menu->next_mode = MENU_MODE_ERROR;
    menu->error_message = error_message;
}