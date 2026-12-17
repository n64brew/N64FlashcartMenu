#include "utils/fs.h"
#include "../../flashcart/flashcart.h"
#include "views.h"
#include <stdlib.h>
#include <string.h>


static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach_clear(d, NULL);
    rdpq_detach_show();
}


void view_startup_init (menu_t *menu) {
    if (flashcart_has_voltage_temperature()) {
        uint16_t voltage_mv;
        int16_t temperature_deci_c;

        if (flashcart_get_voltage_temperature(&voltage_mv, &temperature_deci_c) == FLASHCART_OK && voltage_mv < 3000) {
            menu_show_error(menu, "ERROR: Low voltage detected\n\n"
                                  "The flashcart reports a voltage less than 3.0V.\n"
                                  "\n"
                                  "COMMON CAUSES:\n"
                                  "- Faulty power supply\n"
                                  "- Clone Flashcart modifications."
                                  );
            return;
        }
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
