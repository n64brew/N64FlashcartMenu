#include "views.h"
#include "info_tabs.h"
#include "../sound.h"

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
    if (menu->actions.go_right) {
        show_oss_lib_info_message = false;
        sound_play_effect(SFX_SETTING);
        menu->next_mode = MENU_MODE_FLASHCART;
    } else if (menu->actions.go_left) {
        show_oss_lib_info_message = false;
        sound_play_effect(SFX_SETTING);
        menu->next_mode = MENU_MODE_SYSTEM_INFO;
    } else if (menu->actions.back) {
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
    ui_components_tabs_draw(info_tabs, 3, 0, 162.0f);
    ui_components_layout_draw_tabbed();

    /* 主标题 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "\n%s",
        "菜单信息"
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
        "\tRobin Jones / NetworkFusion / John Steinmeyer\n"
        "\tMateusz Faderewski / Polprzewodnikowy\n"
        "%s：\n"
        "\t%s\n"
        "\n\n%s\n",
        "卡类型",
        format_cart_type(),
        "菜单版本",
        MENU_VERSION,
        "构建时间",
        BUILD_TIMESTAMP,
        "libdragon SDK",
        sdk_version.branch,
        sdk_version.dirty ? "*" : "",
        sdk_version.commit_date,
        sdk_version.hash,
        "获取最新菜单版本",
        "作者",
        "汉化",
        "几米天空[EME](QQ:3412975)",
        "本菜单基于 AGPL-3.0 许可证发布。"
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
            "使用的开源库软件"
        );
    }

    /* 底部操作提示 */
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n%s",
        "B：退出"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "\n%s",
        "L｜Z：查看使用的开源库"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "\n◀ 标签页 ▶"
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
