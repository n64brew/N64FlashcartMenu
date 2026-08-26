#include "views.h"
#include "../sound.h"
#include "../lang.h"

#ifndef MENU_VERSION
#define MENU_VERSION "Unknown"
#endif

#ifndef BUILD_TIMESTAMP
#define BUILD_TIMESTAMP "Unknown"
#endif

/** @brief libdragon SDK 版本信息 */
static sys_version_t sdk_version = {0};

/** @brief 是否显示开源库信息弹窗 */
static bool show_oss_lib_info_message = false;

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    if (menu->actions.back) {
        show_oss_lib_info_message = false;
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
    else if (menu->actions.lz_context) {
        show_oss_lib_info_message = !show_oss_lib_info_message;
        sound_play_effect(SFX_SETTING);
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    /* 主标题 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s",
        _T(STR_ABOUT_TITLE)
    );

    /* 主文本内容 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n\n"
        "%s：\t%s\n"
        "%s：\t%s\n"
        "%s：\t%s\n"
        "%s：\t%s%s（%s，%.7s）\n"
        "\n"
        "%s：\n"
        "\thttps://github.com/Polprzewodnikowy/N64FlashcartMenu\n"
        "\n"
        "%s：\n"
        "\tRobin Jones / NetworkFusion\n"
        "\tMateusz Faderewski / Polprzewodnikowy\n"
        "%s：\n"
        "\t%s\n"
        "\n\n%s\n",
        _T(STR_ABOUT_CART_TYPE),
        format_cart_type(),
        _T(STR_ABOUT_MENU_VERSION),
        MENU_VERSION,
        _T(STR_ABOUT_BUILD_TIME),
        BUILD_TIMESTAMP,
        _T(STR_ABOUT_SDK),
        sdk_version.branch,
        sdk_version.dirty ? "*" : "",
        sdk_version.commit_date,
        sdk_version.hash,
        _T(STR_ABOUT_GET_LATEST),
        _T(STR_ABOUT_AUTHORS),
        _T(STR_ABOUT_TRANSLATOR_LABEL),
        _T(STR_ABOUT_TRANSLATOR_NAME),
        _T(STR_ABOUT_LICENSE)
    );

    /* 开源库信息弹窗 */
    if (show_oss_lib_info_message) {
        ui_components_messagebox_draw(
            "%s：\n\n"
            "\tlibdragon (UNLICENSE License)\n"
            "\tlibspng (BSD 2-Clause License)\n"
            "\tminimp3 (CC0 1.0 Universal)\n"
            "\tminiz (MIT License)\n"
            "\tdr_flac (MIT License)\n",
            _T(STR_ABOUT_OSS_LIBS_TITLE)
        );
    }

    /* 底部操作提示 */
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n%s",
        _T(STR_ABOUT_ACT_BACK)
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "\n%s",
        _T(STR_ABOUT_ACT_OSS)
    );

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_credits_init(menu_t *menu) {
    sys_get_version(&sdk_version);
}

void view_credits_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}