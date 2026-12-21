/**
 * @file view_error.c
 * @brief 错误提示界面实现
 */

#include "views.h"
#include "../sound.h"
#include "../shadow_cpak.h"

/* =========================
   输入处理
   ========================= */

static bool confirm_shadow_cpak_abandon;

static void process(menu_t *menu) {
    if (confirm_shadow_cpak_abandon) {
        if (menu->actions.enter) {
            shadow_cpak_err_t result = shadow_cpak_abandon(menu->storage_prefix);
            if (result == SHADOW_CPAK_OK) {
                sound_play_effect(SFX_ENTER);
                confirm_shadow_cpak_abandon = false;
                menu->load.shadow_cpak_prepared = false;
                menu->next_mode = MENU_MODE_BROWSER;
            } else {
                sound_play_effect(SFX_ERROR);
                menu->error_message = shadow_cpak_error_message(result);
            }
            return;
        }
        if (menu->actions.back) {
            sound_play_effect(SFX_EXIT);
            confirm_shadow_cpak_abandon = false;
            menu->error_message = shadow_cpak_error_message(SHADOW_CPAK_ERR_RECOVERY_NO_PAK);
            return;
        }
    }

    if (menu->actions.enter && shadow_cpak_recovery_pending(menu->storage_prefix)) {
        sound_play_effect(SFX_ENTER);
        menu->next_mode = MENU_MODE_STARTUP;
        return;
    }

    if (menu->actions.back) {
        if (shadow_cpak_recovery_pending(menu->storage_prefix)) {
            sound_play_effect(SFX_SETTING);
            confirm_shadow_cpak_abandon = true;
            return;
        }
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

    if (confirm_shadow_cpak_abandon) {
        ui_components_messagebox_draw(
            "退出 Controller Pak 恢复？\n\n"
            "本次影子记忆卡会话中的更改\n"
            "将不会保存。\n\n"
            "A：退出恢复\n"
            "B：继续等待"
        );
    } else if (menu->error_message) {
        ui_components_messagebox_draw("%s", menu->error_message);
    } else {
        ui_components_messagebox_draw(
            "%s",
            "发生未知错误"
        );
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s",
        confirm_shadow_cpak_abandon
            ? "A：退出恢复\nB：继续等待"
            : shadow_cpak_recovery_pending(menu->storage_prefix)
                ? "A：重试恢复\nB：退出恢复"
                : "B：返回浏览器"
    );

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
    confirm_shadow_cpak_abandon = false;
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
