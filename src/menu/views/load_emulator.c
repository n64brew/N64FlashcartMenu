/**
 * @file view_load_emulator.c
 * @brief 模拟器 ROM 加载界面
 */

#include <stdio.h>
#include "../cart_load.h"
#include "boot/boot.h"
#include "utils/fs.h"
#include "../sound.h"
#include "../lang.h"
#include "views.h"

/* =========================
   模拟器支持的 ROM 扩展名
   ========================= */

static const char *emu_nes_rom_extensions[] = {
    "nes", "fc", NULL
};

static const char *emu_snes_rom_extensions[] = {
    "sfc", "smc", "fig", "swc", "qd", NULL
};

static const char *emu_gameboy_rom_extensions[] = {
    "gb", NULL
};

static const char *emu_gameboy_color_rom_extensions[] = {
    "gbc", NULL
};

static const char *emu_sega_8bit_rom_extensions[] = {
    "sg", "sms", "gg", NULL
};

static const char *emu_fairchild_channelf_rom_extensions[] = {
    "chf", NULL
};

static const char *emu_sinclair_zxspectrum_rom_extensions[] = { "rzx", NULL };
static const char *emu_microsoft_msx_rom_extensions[] = { "mx1", "mx2", NULL};
static const char *emu_dev_rom_extensions[] = { "emu", NULL};

/* =========================
   当前要加载的模拟器类型
   ========================= */

static cart_load_emu_type_t emu_type;

/* =========================
   辅助函数
   ========================= */

static char *format_emulator_name(cart_load_emu_type_t emulator_info) {
    switch (emulator_info) {
        case CART_LOAD_EMU_TYPE_NES:
            return _T(STR_LOAD_EMU_NAME_NES);
        case CART_LOAD_EMU_TYPE_SNES:
            return _T(STR_LOAD_EMU_NAME_SNES);
        case CART_LOAD_EMU_TYPE_GAMEBOY:
            return _T(STR_LOAD_EMU_NAME_GB);
        case CART_LOAD_EMU_TYPE_GAMEBOY_COLOR:
            return _T(STR_LOAD_EMU_NAME_GBC);
        case CART_LOAD_EMU_TYPE_SEGA_GENERIC_8BIT:
            return _T(STR_LOAD_EMU_NAME_SEGA_8BIT);
        case CART_LOAD_EMU_TYPE_FAIRCHILD_CHANNELF:
            return _T(STR_LOAD_EMU_NAME_CHANNELF);
        case CART_LOAD_EMU_TYPE_SINCLAIR_ZXSPECTRUM:
            return "Sinclair ZX Spectrum";
        case CART_LOAD_EMU_TYPE_MICROSOFT_MSX:
            return "Microsoft MSX";
        case CART_LOAD_EMU_TYPE_DEV:
            return "Development Emulator";
        default:
            return _T(STR_LOAD_EMU_NAME_UNKNOWN);
    }
}

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    if (menu->actions.enter) {
        menu->load_pending.emulator_file = true;
    } else if (menu->actions.back) {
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

    if (menu->load_pending.emulator_file) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
        ui_components_layout_draw();

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "%s",
            _T(STR_LOAD_EMU_TITLE)
        );

        /* 先拼好 info 文本，展开翻译文本里的 %s */
        char info_text[256];
        snprintf(info_text, sizeof(info_text),
                 _T(STR_LOAD_EMU_INFO),
                 format_emulator_name(emu_type),
                 menu->browser.entry->name);

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            info_text
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            _T(STR_LOAD_EMU_ACT_LOAD)
        );
    }

    rdpq_detach_show();
}

/* =========================
   加载进度回调
   ========================= */

static void draw_progress(float progress) {
    surface_t *d = (progress >= 1.0f)
        ? display_get()
        : display_try_get();

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();
        ui_components_loader_draw(
            progress,
            _T(STR_LOAD_EMU_PROGRESS)
        );

        rdpq_detach_show();
    }
}

/* =========================
   执行加载
   ========================= */

static void load(menu_t *menu) {
    cart_load_err_t err =
        cart_load_emulator(menu, emu_type, draw_progress);

    if (err != CART_LOAD_OK) {
        menu_show_error(
            menu,
            cart_load_convert_error_message(err)
        );
        return;
    }

    menu->next_mode = MENU_MODE_BOOT;
    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH;
    menu->boot_params->detect_cic_seed = true;
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->clear_rdram = false;
}

/* =========================
   视图初始化
   ========================= */

void view_load_emulator_init(menu_t *menu) {
    menu->load_pending.emulator_file = false;

    path_t *path = path_clone_push(
        menu->browser.directory,
        menu->browser.entry->name
    );

    const char *ext = file_get_extension(menu->browser.entry->name);

    if (file_has_extensions_ex(ext, emu_nes_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_NES;
    } else if (file_has_extensions_ex(ext, emu_snes_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_SNES;
    } else if (file_has_extensions_ex(ext, emu_gameboy_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_GAMEBOY;
    } else if (file_has_extensions_ex(ext, emu_gameboy_color_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_GAMEBOY_COLOR;
    } else if (file_has_extensions_ex(ext, emu_sega_8bit_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_SEGA_GENERIC_8BIT;
    } else if (file_has_extensions_ex(ext, emu_fairchild_channelf_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_FAIRCHILD_CHANNELF;
    } else if (file_has_extensions_ex(ext, emu_sinclair_zxspectrum_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_SINCLAIR_ZXSPECTRUM;
    } else if (file_has_extensions_ex(ext, emu_microsoft_msx_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_MICROSOFT_MSX;
    } else if (file_has_extensions_ex(ext, emu_dev_rom_extensions)) {
        emu_type = CART_LOAD_EMU_TYPE_DEV;
    } else {
        menu_show_error(menu, _T(STR_LOAD_EMU_ERR_UNSUPPORTED));
    }

    path_free(path);
}

void view_load_emulator_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->load_pending.emulator_file) {
        menu->load_pending.emulator_file = false;
        load(menu);
    }
}
