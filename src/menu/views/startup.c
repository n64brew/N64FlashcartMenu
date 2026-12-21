#include "utils/fs.h"
#include "../../flashcart/flashcart.h"
#include "../shadow_cpak.h"
#include "views.h"
#include <stdlib.h>
#include <string.h>



static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach_clear(d, NULL);
    rdpq_detach_show();
}

static char low_space_warning[256];
#define SHADOW_CPAK_RECOVERY_MAX_ATTEMPTS 30

static void draw_shadow_cpak_progress(float progress, const char *operation) {
    surface_t *display = progress >= 1.0f ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, operation);
        rdpq_detach_show();
    }
}

void view_startup_init (menu_t *menu) {
    if (flashcart_has_voltage_temperature()) {
        uint16_t voltage_mv;
        int16_t temperature_deci_c;

        if (flashcart_get_voltage_temperature(&voltage_mv, &temperature_deci_c) == FLASHCART_OK && voltage_mv < 3000) {
            menu_show_error(menu, (char*)"错误：检测到低电压\n\n烧录卡报告电压低于 3.0V。\n\n常见原因：\n- 电源故障\n- 克隆烧录卡改装。");
            return;
        }
    }

    if (menu->settings.shadow_cpak_enabled ||
        shadow_cpak_recovery_pending(menu->storage_prefix)) {
        shadow_cpak_err_t shadow_err = SHADOW_CPAK_OK;
        for (int attempt = 0; attempt < SHADOW_CPAK_RECOVERY_MAX_ATTEMPTS; attempt++) {
            joypad_poll();
            shadow_err = shadow_cpak_finish(menu->storage_prefix, draw_shadow_cpak_progress);
            if (shadow_err != SHADOW_CPAK_ERR_RECOVERY_NO_PAK) {
                break;
            }
            wait_ms(16);
        }
        if (shadow_err != SHADOW_CPAK_OK) {
            menu_show_error(menu, shadow_cpak_error_message(shadow_err));
            return;
        }
    }

    uint64_t total_bytes;
    uint64_t free_bytes;
    if (filesystem_capacity(&total_bytes, &free_bytes) &&
        free_bytes < LOW_SD_SPACE_THRESHOLD_BYTES) {
        snprintf(
            low_space_warning,
            sizeof(low_space_warning),
            "警告：SD 卡剩余空间不足\n\n"
            "可用空间：%lu MiB\n"
            "总容量：%lu MiB\n\n"
            "存档回写和新建文件可能失败。\n"
            "请删除不需要的文件，然后重启菜单。",
            (unsigned long)(free_bytes / (1024u * 1024u)),
            (unsigned long)(total_bytes / (1024u * 1024u))
        );
        menu_show_error(menu, low_space_warning);
        return;
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    // FIXME: 与其使用手柄按键，是否改用卡带按键更好？
    JOYPAD_PORT_FOREACH (port) {
        joypad_poll();
        joypad_buttons_t b_held = joypad_get_buttons_held(port);

        if (menu->settings.rom_autoload_enabled && b_held.start) {
            menu->settings.rom_autoload_enabled = false;
            // SC64SS：set_autoload_type() 会释放这些内容，因此它们保持为堆字符串。
            free(menu->settings.rom_autoload_path);
            menu->settings.rom_autoload_path = strdup("");
            free(menu->settings.rom_autoload_filename);
            menu->settings.rom_autoload_filename = strdup("");
            settings_save(&menu->settings);
        }
    }
    // SC64SS：如果不是例程要求的启动（退出到菜单、挂起）：自动加载针对的是
    // 开机和复位键，并为这些情况保持设置
    if (menu->settings.rom_autoload_enabled && !menu->exit_start) {
        path_free(menu->browser.directory);
        menu->browser.directory = path_init(menu->storage_prefix, menu->settings.rom_autoload_path);
        path_free(menu->load.rom_path);
        menu->load.rom_path = path_clone_push(menu->browser.directory, menu->settings.rom_autoload_filename);
        menu->load_pending.rom_file = true;
        menu->next_mode = MENU_MODE_LOAD_ROM;

        return;
    }
#endif

    // SC64SS：复位键会重新启动正在运行的游戏（菜单设置，复位键）。
    // 每次启动会记录其 ROM；每次启动都会取走该记录，而在复位键之后进行的启动
    // 会像上面的自动加载那样再次启动该 ROM，除非在返回过程中按住 Start：
    // 那样就进入菜单。启动时会再次记录它，因此每次复位都会重新启动它。复位
    // 键通过例程的字（menu.c）识别，而不是通过复位类型，因为开机后和退出到菜单后
    // 的复位类型同样是热复位。没有该例程的游戏不会留下
    // 字，其复位会进入菜单。
    bool reset = menu->reset_start && !menu->exit_start;
    debugf("SC64SS: menu start after a %s reset%s%s, restart note '%s'\n", (sys_reset_type() == RESET_WARM) ? "warm" : "cold",
           menu->exit_start ? " (Exit to menu)" : "", menu->reset_start ? " (the reset button)" : "",
           menu->settings.reset_rom_path);
    if (menu->settings.reset_rom_path[0] != '\0') {
        char *rom = menu->settings.reset_rom_path;
        bool start_held = false;
        joypad_poll();
        JOYPAD_PORT_FOREACH (port) {
            if (joypad_get_buttons_held(port).start) {
                start_held = true;
            }
        }
        menu->settings.reset_rom_path = strdup("");
        settings_save(&menu->settings);
        if (reset && menu->settings.reset_restarts_rom && !start_held) {
            menu->load.rom_path = path_create(rom);
            menu->browser.directory = path_clone(menu->load.rom_path);
            path_pop(menu->browser.directory);
            menu->load_pending.rom_file = true;
            menu->next_mode = MENU_MODE_LOAD_ROM;
            free(rom);
            return;
        }
        free(rom);
    }

    if (menu->settings.first_run) {
        menu->settings.first_run = false;
        settings_save(&menu->settings);
        menu->next_mode = MENU_MODE_CREDITS;
    }
    else {
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

void view_startup_display (menu_t *menu, surface_t *display) {
    draw(menu, display);
}
