/**
 * @file view_settings.c
 * @brief 菜单设置界面（含多语言选择，全 _T() 化）
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "../sound.h"
#include "../settings.h"
#include "../lang.h"
#include "views.h"

/* =========================
   静态状态
   ========================= */

static bool show_message_reset_settings = false;

/* =========================
   设置项回调
   ========================= */

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_loading_progress_bar_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.loading_progress_bar_enabled =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}
#endif

static void set_protected_entries_type(
    menu_t *menu, void *arg) {
    menu->settings.show_protected_entries =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_use_saves_folder_type(
    menu_t *menu, void *arg) {
    menu->settings.use_saves_folder =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void set_show_saves_folder_type(
    menu_t *menu, void *arg) {
    menu->settings.show_saves_folder =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_show_save_files_type(
    menu_t *menu, void *arg) {
    menu->settings.show_save_files =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_show_cheat_files_type(
    menu_t *menu, void *arg) {
    menu->settings.show_cheat_files =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_soundfx_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.soundfx_enabled =
        (bool)(uintptr_t)arg;
    sound_use_sfx(menu->settings.soundfx_enabled);
    settings_save(&menu->settings);
}

static void set_bgm_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.bgm_enabled =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void set_preview_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.preview_enabled =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void set_preview_type(menu_t *menu, void *arg) {
    menu->settings.preview_type = (int)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_pal60_type(menu_t *menu, void *arg) {
    menu->settings.pal60_enabled = (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void set_joybus_rtc_enabled_type(menu_t *menu, void *arg) {
    menu->settings.joybus_rtc_enabled = (bool)(uintptr_t)arg;
}

static void set_wrap_file_list_scrolling_type(menu_t *menu, void *arg) {
    menu->settings.wrap_file_list_scrolling = (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static int get_wrap_file_list_scrolling_current_selection(menu_t *menu) {
    return menu->settings.wrap_file_list_scrolling ? 0 : 1;
}

static component_context_menu_t set_wrap_file_list_scrolling_context_menu = {
    .get_default_selection = get_wrap_file_list_scrolling_current_selection,
    .list = {
        { NULL, set_wrap_file_list_scrolling_type, (void *)(uintptr_t)true },
        { NULL, set_wrap_file_list_scrolling_type, (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_use_rom_fast_reboot_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.rom_fast_reboot_enabled =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}
#endif

#ifdef BETA_SETTINGS
static void set_show_browser_file_extensions_type(
    menu_t *menu, void *arg) {
    menu->settings.show_browser_file_extensions =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_show_browser_rom_tags_type(
    menu_t *menu, void *arg) {
    menu->settings.show_browser_rom_tags =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void set_rumble_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.rumble_enabled =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

#endif

// SC64SS: the reset button: the menu (as the SummerCart64 does it), or the game that was
// running started again (view_startup_init)
static void set_reset_restarts_rom_type (menu_t *menu, void *arg) {
    menu->settings.reset_restarts_rom = (bool)(uintptr_t)(arg);
    if (!menu->settings.reset_restarts_rom) {
        free(menu->settings.reset_rom_path);
        menu->settings.reset_rom_path = strdup("");
    }
    settings_save(&menu->settings);
}

// SC64SS: the save state hotkeys every game gets (a ROM's own options can override them)
static void open_hotkeys (menu_t *menu, void *arg) {
    (void)arg;
    menu->hotkeys_for_rom = false;
    menu->next_mode = MENU_MODE_HOTKEYS;
}

static void remove_background_image (menu_t *menu, void *arg) {
    (void)arg;
    (void)menu;
    ui_components_background_clear();
}

/* =========================
   语言切换回调
   ========================= */

static void set_language_type(menu_t *menu, void *arg) {
    menu->settings.language = (lang_id_t)(uintptr_t)arg;
    lang_set(menu->settings.language);
    settings_save(&menu->settings);
}

/* =========================
   子菜单（.text 全部 NULL，运行时填充）
   ========================= */

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static int get_loading_progress_bar_enabled_current_selection(
    menu_t *menu) {
    return menu->settings.loading_progress_bar_enabled ? 0 : 1;
}

static component_context_menu_t
set_loading_progress_bar_enabled_context_menu = {
    .get_default_selection =
        get_loading_progress_bar_enabled_current_selection,
    .list = {
        { NULL, set_loading_progress_bar_enabled_type,
          (void *)(uintptr_t)true },
        { NULL, set_loading_progress_bar_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};
#endif

static int get_protected_entries_current_selection(
    menu_t *menu) {
    return menu->settings.show_protected_entries ? 0 : 1;
}

static component_context_menu_t
set_protected_entries_type_context_menu = {
    .get_default_selection =
        get_protected_entries_current_selection,
    .list = {
        { NULL, set_protected_entries_type,
          (void *)(uintptr_t)true },
        { NULL, set_protected_entries_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_soundfx_enabled_current_selection(
    menu_t *menu) {
    return menu->settings.soundfx_enabled ? 0 : 1;
}

static component_context_menu_t
set_soundfx_enabled_type_context_menu = {
    .get_default_selection =
        get_soundfx_enabled_current_selection,
    .list = {
        { NULL, set_soundfx_enabled_type,
          (void *)(uintptr_t)true },
        { NULL, set_soundfx_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_bgm_enabled_current_selection(
    menu_t *menu) {
    return menu->settings.bgm_enabled ? 0 : 1;
}

static component_context_menu_t
set_bgm_enabled_type_context_menu = {
    .get_default_selection =
        get_bgm_enabled_current_selection,
    .list = {
        { NULL, set_bgm_enabled_type,
          (void *)(uintptr_t)true },
        { NULL, set_bgm_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_preview_enabled_current_selection(
    menu_t *menu) {
    return menu->settings.preview_enabled ? 0 : 1;
}

static component_context_menu_t
set_preview_enabled_type_context_menu = {
    .get_default_selection =
        get_preview_enabled_current_selection,
    .list = {
        { NULL, set_preview_enabled_type,
          (void *)(uintptr_t)true },
        { NULL, set_preview_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_preview_type_current_selection(menu_t *menu) {
    return menu->settings.preview_type;
}

static component_context_menu_t set_preview_type_context_menu = {
    .get_default_selection = get_preview_type_current_selection,
    .list = {
        { NULL, set_preview_type, (void *)(uintptr_t)0 },
        { NULL, set_preview_type, (void *)(uintptr_t)1 },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_use_saves_folder_current_selection(
    menu_t *menu) {
    return menu->settings.use_saves_folder ? 0 : 1;
}

static component_context_menu_t
set_use_saves_folder_type_context_menu = {
    .get_default_selection =
        get_use_saves_folder_current_selection,
    .list = {
        { NULL, set_use_saves_folder_type,
          (void *)(uintptr_t)true },
        { NULL, set_use_saves_folder_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_show_saves_folder_current_selection(
    menu_t *menu) {
    return menu->settings.show_saves_folder ? 0 : 1;
}

static component_context_menu_t
set_show_saves_folder_type_context_menu = {
    .get_default_selection =
        get_show_saves_folder_current_selection,
    .list = {
        { NULL, set_show_saves_folder_type,
          (void *)(uintptr_t)true },
        { NULL, set_show_saves_folder_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_show_save_files_current_selection(
    menu_t *menu) {
    return menu->settings.show_save_files ? 0 : 1;
}

static component_context_menu_t
set_show_save_files_type_context_menu = {
    .get_default_selection =
        get_show_save_files_current_selection,
    .list = {
        { NULL, set_show_save_files_type,
          (void *)(uintptr_t)true },
        { NULL, set_show_save_files_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_show_cheat_files_current_selection(
    menu_t *menu) {
    return menu->settings.show_cheat_files ? 0 : 1;
}

static component_context_menu_t
set_show_cheat_files_type_context_menu = {
    .get_default_selection =
        get_show_cheat_files_current_selection,
    .list = {
        { NULL, set_show_cheat_files_type,
          (void *)(uintptr_t)true },
        { NULL, set_show_cheat_files_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_pal60_current_selection(menu_t *menu) {
    return menu->settings.pal60_enabled ? 0 : 1;
}

static component_context_menu_t set_pal60_type_context_menu = {
    .get_default_selection = get_pal60_current_selection,
    .list = {
        { NULL, set_pal60_type, (void *)(uintptr_t)true },
        { NULL, set_pal60_type, (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_joybus_rtc_current_selection(menu_t *menu) {
    return menu->settings.joybus_rtc_enabled ? 0 : 1;
}

static component_context_menu_t set_joybus_rtc_enabled_type_context_menu = {
    .get_default_selection = get_joybus_rtc_current_selection,
    .list = {
        { NULL, set_joybus_rtc_enabled_type, (void *)(uintptr_t)true },
        { NULL, set_joybus_rtc_enabled_type, (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_reset_restarts_rom_current_selection (menu_t *menu) {
    return menu->settings.reset_restarts_rom ? 1 : 0;
}

static component_context_menu_t set_reset_button_context_menu = {
    .get_default_selection = get_reset_restarts_rom_current_selection,
    .list = {
        {.text = "Menu", .action = set_reset_restarts_rom_type, .arg = (void *)(uintptr_t)(false) },
        {.text = "Restart game", .action = set_reset_restarts_rom_type, .arg = (void *)(uintptr_t)(true) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
static int get_use_rom_fast_reboot_current_selection(
    menu_t *menu) {
    return menu->settings.rom_fast_reboot_enabled ? 0 : 1;
}

static component_context_menu_t
set_use_rom_fast_reboot_context_menu = {
    .get_default_selection =
        get_use_rom_fast_reboot_current_selection,
    .list = {
        { NULL, set_use_rom_fast_reboot_enabled_type,
          (void *)(uintptr_t)true },
        { NULL, set_use_rom_fast_reboot_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};
#endif

#ifdef BETA_SETTINGS
static int get_show_browser_file_extensions_current_selection(
    menu_t *menu) {
    return menu->settings.show_browser_file_extensions ? 0 : 1;
}

static component_context_menu_t
set_show_browser_file_extensions_context_menu = {
    .get_default_selection =
        get_show_browser_file_extensions_current_selection,
    .list = {
        { NULL, set_show_browser_file_extensions_type,
          (void *)(uintptr_t)true },
        { NULL, set_show_browser_file_extensions_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_show_browser_rom_tags_current_selection(
    menu_t *menu) {
    return menu->settings.show_browser_rom_tags ? 0 : 1;
}

static component_context_menu_t
set_show_browser_rom_tags_context_menu = {
    .get_default_selection =
        get_show_browser_rom_tags_current_selection,
    .list = {
        { NULL, set_show_browser_rom_tags_type,
          (void *)(uintptr_t)true },
        { NULL, set_show_browser_rom_tags_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_rumble_enabled_current_selection(
    menu_t *menu) {
    return menu->settings.rumble_enabled ? 0 : 1;
}

static component_context_menu_t
set_rumble_enabled_type_context_menu = {
    .get_default_selection =
        get_rumble_enabled_current_selection,
    .list = {
        { NULL, set_rumble_enabled_type,
          (void *)(uintptr_t)true },
        { NULL, set_rumble_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};
#endif

static int get_language_current_selection(menu_t *menu) {
    return (int)menu->settings.language;
}

static component_context_menu_t set_language_context_menu = {
    .get_default_selection = get_language_current_selection,
    .list = {
        { NULL, set_language_type, (void *)(uintptr_t)LANG_ZH_CN },
        { NULL, set_language_type, (void *)(uintptr_t)LANG_EN_US },
        { NULL, set_language_type, (void *)(uintptr_t)LANG_JA_JP },
        { NULL, set_language_type, (void *)(uintptr_t)LANG_DE_DE },
        { NULL, set_language_type, (void *)(uintptr_t)LANG_FR_FR },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t options_context_menu = {
    .list = {
        { .text = "Show Hidden Files", .submenu = &set_protected_entries_type_context_menu },
        { .text = "Sound Effects", .submenu = &set_soundfx_enabled_type_context_menu },
        { .text = "Background Music", .submenu = &set_bgm_enabled_type_context_menu },
        { .text = "Preview", .submenu = &set_preview_enabled_type_context_menu },
        { .text = "Preview Source", .submenu = &set_preview_type_context_menu },
        { .text = "Use Saves Folder", .submenu = &set_use_saves_folder_type_context_menu },
        { .text = "Show Saves Folder", .submenu = &set_show_saves_folder_type_context_menu },
        { .text = "Show Save Files", .submenu = &set_show_save_files_type_context_menu },
        { .text = "Show Cheat Files", .submenu = &set_show_cheat_files_type_context_menu },
        { .text = "PAL60 Mode", .submenu = &set_pal60_type_context_menu },
        { .text = "Joybus RTC", .submenu = &set_joybus_rtc_enabled_type_context_menu },
        { .text = "Language", .submenu = &set_language_context_menu },
        { .text = "Wrap File List", .submenu = &set_wrap_file_list_scrolling_context_menu },
        { .text = "Save State Hotkeys", .action = open_hotkeys },
        { .text = "Reset Button", .submenu = &set_reset_button_context_menu },
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        { .text = "ROM Loading Bar", .submenu = &set_loading_progress_bar_enabled_context_menu },
#else
        { .text = "Fast Reboot ROM", .submenu = &set_use_rom_fast_reboot_context_menu },
#endif
        { NULL, .action = remove_background_image },
#ifdef BETA_SETTINGS
        { .text = "Hide ROM Extensions", .submenu = &set_show_browser_file_extensions_context_menu },
        { .text = "Hide ROM Tags", .submenu = &set_show_browser_rom_tags_context_menu },
        { .text = "Rumble", .submenu = &set_rumble_enabled_type_context_menu },
#endif
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    if (ui_components_context_menu_process(
            menu, &options_context_menu)) {
        return;
    }

    if (menu->actions.enter) {
        if (show_message_reset_settings) {
            settings_reset_to_defaults();
            menu_show_error(menu, (char*)_T(STR_SETTINGS_RESET_MSG));
            show_message_reset_settings = false;
        } else {
            ui_components_context_menu_show(
                &options_context_menu);
        }
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.back) {
        if (show_message_reset_settings) {
            show_message_reset_settings = false;
        } else {
            menu->next_mode = MENU_MODE_BROWSER;
        }
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.options) {
        show_message_reset_settings = true;
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s\n\n",
        _T(STR_SETTINGS_TITLE)
    );

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "\n\n"
        "  %s：\t%s\n\n"
        "%s：\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        "     %s：\t%s\n"
#else
        "     %s：\t%s\n"
#endif
#ifdef BETA_SETTINGS
        "     %s：\t%s\n"
        "     %s：\t%s\n"
        "     %s：\t%s\n"
#endif
        "\n\n"
        "%s\n"
        "%s\n"
        "%s\n",
        _T(STR_SETTING_DEFAULT_DIR),
        menu->settings.default_directory,
        _T(STR_ACT_ENTER),
        _T(STR_SETTING_SHOW_HIDDEN),
        format_switch(menu->settings.show_protected_entries),
        _T(STR_SETTING_SOUNDFX),
        format_switch(menu->settings.soundfx_enabled),
        _T(STR_SETTING_BGM),
        format_switch(menu->settings.bgm_enabled),
        _T(STR_SETTING_PREVIEW),
        format_switch(menu->settings.preview_enabled),
        _T(STR_SETTING_PREVIEW_SOURCE),
        _T(menu->settings.preview_type == 1 ? STR_PREVIEW_SOURCE_A3D : STR_PREVIEW_SOURCE_BOXART),
        _T(STR_SETTING_USE_SAVES_FOLDER),
        format_switch(menu->settings.use_saves_folder),
        _T(STR_SETTING_SHOW_SAVES_FOLDER),
        format_switch(menu->settings.show_saves_folder),
        _T(STR_SETTING_SHOW_SAVE_FILES),
        format_switch(menu->settings.show_save_files),
        _T(STR_SETTING_SHOW_CHEAT_FILES),
        format_switch(menu->settings.show_cheat_files),
        _T(STR_SETTING_PAL60),
        format_switch(menu->settings.pal60_enabled),
        _T(STR_SETTING_JOYBUS_RTC),
        format_switch(menu->settings.joybus_rtc_enabled),
        _T(STR_SETTING_WRAP_FILE_LIST),
        format_switch(menu->settings.wrap_file_list_scrolling),
        _T(STR_SETTING_RESET_BUTTON),
        _T(menu->settings.reset_restarts_rom ? STR_RESET_BUTTON_RESTART : STR_RESET_BUTTON_MENU),
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        _T(STR_SETTING_LOADING_PROGRESS),
        format_switch(menu->settings.loading_progress_bar_enabled),
#else
        _T(STR_SETTING_FAST_REBOOT),
        format_switch(menu->settings.rom_fast_reboot_enabled),
#endif
#ifdef BETA_SETTINGS
        _T(STR_SETTING_HIDE_EXTENSIONS),
        format_switch(menu->settings.show_browser_file_extensions),
        _T(STR_SETTING_HIDE_TAGS),
        format_switch(menu->settings.show_browser_rom_tags),
        _T(STR_SETTING_RUMBLE),
        format_switch(menu->settings.rumble_enabled),
#endif
        _T(STR_SETTINGS_REBOOT_NOTICE),
        _T(STR_SETTINGS_REBOOT_LINE1),
        _T(STR_SETTINGS_REBOOT_LINE2)
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n%s",
        _T(STR_ACT_ENTER), _T(STR_ROM_ACT_BACK)
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "R：%s\n\n",
        _T(STR_SETTINGS_RESET_CONFIRM)
    );

    ui_components_context_menu_draw(&options_context_menu);

    if (show_message_reset_settings) {
        ui_components_messagebox_draw(
            "%s\n\nA：%s    B：%s",
            _T(STR_SETTINGS_RESET_CONFIRM),
            _T(STR_SETTINGS_RESET_YES),
            _T(STR_SETTINGS_RESET_NO)
        );
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_settings_text_init(void) {
        /* 语言子菜单 */
        set_language_context_menu.list[0].text =
            strdup(_T(STR_LANG_ZH_CN));
        set_language_context_menu.list[1].text =
            strdup(_T(STR_LANG_EN_US));
        set_language_context_menu.list[2].text =
            strdup(_T(STR_LANG_JA_JP));
        set_language_context_menu.list[3].text =
            strdup(_T(STR_LANG_DE_DE));
        set_language_context_menu.list[4].text =
            strdup(_T(STR_LANG_FR_FR));

        /* 开关子菜单 */
        set_protected_entries_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_protected_entries_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_soundfx_enabled_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_soundfx_enabled_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_bgm_enabled_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_bgm_enabled_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_preview_enabled_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_preview_enabled_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_preview_type_context_menu.list[0].text =
            strdup(_T(STR_PREVIEW_SOURCE_BOXART));
        set_preview_type_context_menu.list[1].text =
            strdup(_T(STR_PREVIEW_SOURCE_A3D));
        set_use_saves_folder_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_use_saves_folder_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_show_saves_folder_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_show_saves_folder_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_show_save_files_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_show_save_files_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_show_cheat_files_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_show_cheat_files_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_pal60_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_pal60_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_joybus_rtc_enabled_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_joybus_rtc_enabled_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_reset_button_context_menu.list[0].text =
            strdup(_T(STR_RESET_BUTTON_MENU));
        set_reset_button_context_menu.list[1].text =
            strdup(_T(STR_RESET_BUTTON_RESTART));
        set_wrap_file_list_scrolling_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_wrap_file_list_scrolling_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
        set_use_rom_fast_reboot_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_use_rom_fast_reboot_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
#endif
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        set_loading_progress_bar_enabled_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_loading_progress_bar_enabled_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
#endif
#ifdef BETA_SETTINGS
        set_show_browser_file_extensions_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_show_browser_file_extensions_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_show_browser_rom_tags_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_show_browser_rom_tags_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
        set_rumble_enabled_type_context_menu.list[0].text =
            strdup(_T(STR_SWITCH_ON));
        set_rumble_enabled_type_context_menu.list[1].text =
            strdup(_T(STR_SWITCH_OFF));
#endif

        /* 主设置菜单 */
        options_context_menu.list[0].text =
            strdup(_T(STR_SETTING_SHOW_HIDDEN));
        options_context_menu.list[1].text =
            strdup(_T(STR_SETTING_SOUNDFX));
        options_context_menu.list[2].text =
            strdup(_T(STR_SETTING_BGM));
        options_context_menu.list[3].text =
            strdup(_T(STR_SETTING_PREVIEW));
        options_context_menu.list[4].text =
            strdup(_T(STR_SETTING_PREVIEW_SOURCE));
        options_context_menu.list[5].text =
            strdup(_T(STR_SETTING_USE_SAVES_FOLDER));
        options_context_menu.list[6].text =
            strdup(_T(STR_SETTING_SHOW_SAVES_FOLDER));
        options_context_menu.list[7].text =
            strdup(_T(STR_SETTING_SHOW_SAVE_FILES));
        options_context_menu.list[8].text =
            strdup(_T(STR_SETTING_SHOW_CHEAT_FILES));
        options_context_menu.list[9].text =
            strdup(_T(STR_SETTING_PAL60));
        options_context_menu.list[10].text =
            strdup(_T(STR_SETTING_JOYBUS_RTC));
        options_context_menu.list[11].text =
            strdup(_T(STR_SETTING_LANGUAGE));
        options_context_menu.list[12].text =
            strdup(_T(STR_SETTING_WRAP_FILE_LIST));
        options_context_menu.list[13].text =
            strdup(_T(STR_SETTING_SAVE_STATE_HOTKEYS));
        options_context_menu.list[14].text =
            strdup(_T(STR_SETTING_RESET_BUTTON));
#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
        options_context_menu.list[15].text =
            strdup(_T(STR_SETTING_FAST_REBOOT));
#else
        options_context_menu.list[15].text =
            strdup(_T(STR_SETTING_LOADING_PROGRESS));
#endif
        options_context_menu.list[16].text =
            strdup(_T(STR_SETTING_REMOVE_BACKGROUND));
#ifdef BETA_SETTINGS
        options_context_menu.list[17].text =
            strdup(_T(STR_SETTING_HIDE_EXTENSIONS));
        options_context_menu.list[18].text =
            strdup(_T(STR_SETTING_HIDE_TAGS));
        options_context_menu.list[19].text =
            strdup(_T(STR_SETTING_RUMBLE));
#endif
}

void view_settings_init(menu_t *menu) {
    ui_components_context_menu_init(&options_context_menu);
    ui_components_context_menu_init(&set_language_context_menu);
}


void view_settings_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
