/**
 * @file view_flashcart_info.c
 * @brief 烧录卡（Flashcart）信息界面
 */

#include "views.h"
#include "info_tabs.h"
#include "../sound.h"
#include "utils/fs.h"
#include <stdio.h>
#include <libcart/cart.h>

/* =========================
   工具函数
   ========================= */

static bool show_extra_info_message = false;

/** @brief 将布尔值转换为"支持 / 不支持" */
static inline const char *format_boolean_type(bool bool_value) {
    return bool_value
        ? "支持"
        : "不支持";
}

/** @brief 格式化烧录卡类型 */
const char *format_cart_type(void) {
    switch (cart_type) {
        case CART_CI:
            return "64Drive";
        case CART_EDX:
            return "EverDrive-64 X 系列";
        case CART_ED:
            return "EverDrive-64 V 系列";
        case CART_SC:
            return "SummerCart64";
        default:
            return "模拟器？";
    }
}

/** @brief 格式化固件版本号 */
static const char *format_cart_version(void) {
    if (!flashcart_has_firmware_version()) {
        return "不可用";
    }

    flashcart_firmware_version_t version =
        flashcart_get_firmware_version();

    static char buffer[16];
    snprintf(buffer, sizeof(buffer),
             "%u.%u.%lu",
             version.major,
             version.minor,
             version.revision);
    return buffer;
}

static const char *format_button_state (void) {
    char *unknown = "未知";
    bool pressed = false;

    if (!flashcart_has_button_state()) {
        return unknown;
    }

    if (flashcart_get_button_state(&pressed) != FLASHCART_OK) {
        return unknown;
    }

    return pressed ?  "已按下": "已释放";
}

static const char *format_voltage_temperature (void) {
    static char buffer[48];
    uint16_t voltage_mv;
    int16_t temperature_deci_c;
    int temperature_abs;
    int temperature_whole;
    int temperature_frac;

    if (!flashcart_has_voltage_temperature()) {
        return "不支持";
    }

    if (flashcart_get_voltage_temperature(&voltage_mv, &temperature_deci_c) != FLASHCART_OK) {
        return "不可用";
    }

    temperature_abs = (temperature_deci_c < 0) ? -temperature_deci_c : temperature_deci_c;
    temperature_whole = (temperature_abs / 10);
    temperature_frac = (temperature_abs % 10);

    snprintf(
        buffer,
        sizeof(buffer),
        "%u mV / %s%d.%d C",
        voltage_mv,
        (temperature_deci_c < 0) ? "-" : "",
        temperature_whole,
        temperature_frac
    );
    return buffer;
}

static const char *format_sd_capacity(void) {
    static char buffer[64];
    uint64_t total_bytes;
    uint64_t free_bytes;
    if (!filesystem_capacity(&total_bytes, &free_bytes)) {
        return "不可用";
    }
    snprintf(buffer, sizeof(buffer), "%lu / %lu MiB",
             (unsigned long)(free_bytes / (1024u * 1024u)),
             (unsigned long)(total_bytes / (1024u * 1024u)));
    return buffer;
}

static void process (menu_t *menu) {
    bool has_button_support = flashcart_has_button_state();
    bool has_diagnostics_support = flashcart_has_voltage_temperature();
    bool has_extra_info = has_button_support || has_diagnostics_support;

    if (menu->actions.go_left) {
        sound_play_effect(SFX_SETTING);
        menu->next_mode = MENU_MODE_CREDITS;
    } else if (menu->actions.go_right) {
        sound_play_effect(SFX_SETTING);
        menu->next_mode = MENU_MODE_SYSTEM_INFO;
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.lz_context && has_extra_info) {
        show_extra_info_message = !show_extra_info_message;
        sound_play_effect(SFX_SETTING);
    }
}

static void draw (menu_t *menu, surface_t *d) {
    bool has_button_support = flashcart_has_button_state();
    bool has_diagnostics_support = flashcart_has_voltage_temperature();
    bool has_extra_info = has_button_support || has_diagnostics_support;

    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_tabs_draw(info_tabs, 3, 1, 162.0f);
    ui_components_layout_draw_tabbed();

    /* 标题 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s\n\n",
        "烧录卡信息"
    );

    char info_text[512];
    snprintf(info_text, sizeof(info_text),
             "\n类型：\t\t%s\nSD 卡（可用/总量）：\t%s\n固件版本：\t%s\n\n功能：\n  虚拟 64DD：\t%s\n  实时时钟（RTC）：\t%s\n  USB 调试：\t%s\n  自动 CIC：\t%s\n  区域检测：\t%s\n  存档回写：\t%s\n  自动固件更新：\t%s\n  快速 ROM 重启：\t%s\n  按钮：\t%s\n  诊断：\t%s",
             format_cart_type(),
             format_sd_capacity(),
             format_cart_version(),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_64DD)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_RTC)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_USB)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_AUTO_CIC)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_AUTO_REGION)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_SAVE_WRITEBACK)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_BIOS_UPDATE_FROM_MENU)),
             format_boolean_type(
                 flashcart_has_feature(FLASHCART_FEATURE_ROM_REBOOT_FAST)),
	        format_boolean_type(has_button_support),
	        format_boolean_type(has_diagnostics_support)
    );

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n\n%s",
        info_text
    );

    /* 底部操作提示 */
    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s",
        "\nB：返回"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "\n◀ 标签页 ▶"
    );

    if (has_extra_info) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            "\n"
            "L|Z：诊断信息"
        );
    }

    if (show_extra_info_message && has_extra_info) {
        ui_components_messagebox_draw(
            "烧录卡诊断信息\n"
            "\n"
            "诊断数据：\n"
            "  硬件按键：%s\n"
            "  电压/温度：%s\n"
            "\n"
            "按 L|Z 返回。\n",
            format_button_state(),
            format_voltage_temperature()
        );
    }

    rdpq_detach_show();
}


void view_flashcart_info_init (menu_t *menu) {
    show_extra_info_message = false;
}

void view_flashcart_info_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
