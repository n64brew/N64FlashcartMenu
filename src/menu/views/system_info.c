/**
 * @file view_system_info.c
 * @brief N64 系统信息界面
 */

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../cart_load.h"
#include "../sound.h"
#include "../lang.h"
#include "views.h"

// N64 标准最大支持 4 个手柄 (端口 0~3)
#define JOYPAD_COUNT 4

/** @brief 手柄是否连接 */
static int joypad[JOYPAD_COUNT];

/** @brief 手柄外设类型 */
static int accessory[JOYPAD_COUNT];

/**
 * @brief 格式化手柄外接设备名称（N64 手柄外设）
 */
static const char *format_accessory(int joypad) {
    if (joypad < 0 || joypad >= JOYPAD_COUNT) {
        return _T(STR_SYS_INFO_ACCESSORY_INVALID);
    }

    switch (accessory[joypad]) {
        case JOYPAD_ACCESSORY_TYPE_RUMBLE_PAK:
            return _T(STR_SYS_INFO_ACCESSORY_RUMBLE);
        case JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK:
            return _T(STR_SYS_INFO_ACCESSORY_MEMPAK);
        case JOYPAD_ACCESSORY_TYPE_TRANSFER_PAK:
            return _T(STR_SYS_INFO_ACCESSORY_TRANSFER);
        case JOYPAD_ACCESSORY_TYPE_BIO_SENSOR:
            return _T(STR_SYS_INFO_ACCESSORY_BIOSENSOR);
        case JOYPAD_ACCESSORY_TYPE_SNAP_STATION:
            return _T(STR_SYS_INFO_ACCESSORY_SNAPSTATION);
        case JOYPAD_ACCESSORY_TYPE_NONE:
            return _T(STR_SYS_INFO_ACCESSORY_NONE);
        default:
            return _T(STR_SYS_INFO_ACCESSORY_UNKNOWN);
    }
}

static const char *format_console_region (void) {
    switch (get_tv_type()) {
        case TV_NTSC: return "NTSC";
        case TV_PAL: return "PAL";
        case TV_MPAL: return "MPAL";
        default: return "Unknown";
    }
}
/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    JOYPAD_PORT_FOREACH(port) {
        joypad[port] =
            (joypad_get_style(port) != JOYPAD_STYLE_NONE);
        accessory[port] =
            joypad_get_accessory_type(port);
    }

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
    ui_components_layout_draw();

    /* 标题 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s",
        _T(STR_SYS_INFO_TITLE)
    );

    /* 先用 snprintf 把翻译文本里的 %s 全部展开，再传给绘制函数 */
	char body[512];
    snprintf(body, sizeof(body),
        _T(STR_SYS_INFO_BODY),
        is_memory_expanded()
            ? _T(STR_SYS_INFO_EXP_PAK_INSTALLED)
            : _T(STR_SYS_INFO_EXP_PAK_NOT_INSTALLED),
        format_console_region(), 
        joypad[0]
            ? _T(STR_SYS_INFO_JOYPAD_CONNECTED)
            : _T(STR_SYS_INFO_JOYPAD_DISCONNECTED),
        format_accessory(0),
        joypad[1]
            ? _T(STR_SYS_INFO_JOYPAD_CONNECTED)
            : _T(STR_SYS_INFO_JOYPAD_DISCONNECTED),
        format_accessory(1),
        joypad[2]
            ? _T(STR_SYS_INFO_JOYPAD_CONNECTED)
            : _T(STR_SYS_INFO_JOYPAD_DISCONNECTED),
        format_accessory(2),
        joypad[3]
            ? _T(STR_SYS_INFO_JOYPAD_CONNECTED)
            : _T(STR_SYS_INFO_JOYPAD_DISCONNECTED),
        format_accessory(3),
        is_64dd_connected()
            ? _T(STR_SYS_INFO_DRIVE_YES)
            : _T(STR_SYS_INFO_DRIVE_NO)
    );

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s",
        body
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s",
        _T(STR_SYS_INFO_ACT_BACK)
    );

    rdpq_detach_show();
}


void view_system_info_init (menu_t *menu) {
    // Nothing to initialize (yet)
}

void view_system_info_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);
}
