/**
 * @file view_settings.c
 * @brief 菜单设置界面
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <dir.h>
#include "../sound.h"
#include "../settings.h"
#include "../path.h"
#include "utils/fs.h"
#include "views.h"

/* =========================
   静态状态
   ========================= */

static bool show_message_reset_settings = false;

#define BGM_FILE_MAX 32
static char *bgm_files[BGM_FILE_MAX];
static int bgm_file_count = 0;
static component_context_menu_t *bgm_file_menu = NULL;
static const char *bgm_extensions[] = { "mp3", "flac", NULL };

#define FONT_FILE_MAX 32
static char *font_files[FONT_FILE_MAX];
static int font_file_count = 0;
static component_context_menu_t *font_file_menu = NULL;
static const char *font_extensions[] = { "font64", NULL };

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

static void set_wrap_file_list_scrolling_type(menu_t *menu, void *arg) {
    menu->settings.wrap_file_list_scrolling = (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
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

static void set_bgm_mode_type(
    menu_t *menu, void *arg) {
    menu->settings.bgm_mode =
        (bgm_mode_t)(uintptr_t)arg;
    sound_use_bgm(menu->settings.bgm_mode);
    settings_save(&menu->settings);
}

static const char *format_bgm_mode(bgm_mode_t mode) {
    switch (mode) {
        case BGM_MODE_LOOP_ONE:
            return "打开（循环单首）";
        case BGM_MODE_LOOP_ALL:
            return "打开（循环全部）";
        default:
            return "关闭";
    }
}

static void bgm_file_noop(menu_t *menu, void *arg) {
    (void)menu;
    (void)arg;
}

static void set_bgm_file(menu_t *menu, void *arg) {
    int index = (int)(uintptr_t)arg;
    if (index < 0 || index >= bgm_file_count || !bgm_files[index]) {
        return;
    }
    free(menu->settings.bgm_file);
    menu->settings.bgm_file = strdup(bgm_files[index]);
    sound_set_bgm_file(menu->storage_prefix, menu->settings.bgm_file);
    settings_save(&menu->settings);
}

static int get_bgm_file_current_selection(menu_t *menu) {
    if (menu->settings.bgm_file) {
        for (int i = 0; i < bgm_file_count; i++) {
            if (strcmp(bgm_files[i], menu->settings.bgm_file) == 0) {
                return i;
            }
        }
    }
    return 0;
}

static int bgm_file_compare(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcasecmp(sa, sb);
}

static void bgm_files_free(void) {
    for (int i = 0; i < bgm_file_count; i++) {
        free(bgm_files[i]);
        bgm_files[i] = NULL;
    }
    bgm_file_count = 0;
    free(bgm_file_menu);
    bgm_file_menu = NULL;
}

static void bgm_files_scan(menu_t *menu) {
    bgm_files_free();

    path_t *dir = path_init(menu->storage_prefix, MENU_BGM_DIRECTORY);
    directory_create(path_get(dir));

    dir_t info;
    int result = dir_findfirst(path_get(dir), &info);
    while (result == 0) {
        if (info.d_type != DT_DIR && bgm_file_count < BGM_FILE_MAX) {
            const char *ext = file_get_extension(info.d_name);
            if (ext && file_has_extensions_ex(ext, bgm_extensions)) {
                char *name = strdup(info.d_name);
                if (name) {
                    bgm_files[bgm_file_count++] = name;
                }
            }
        }
        result = dir_findnext(path_get(dir), &info);
    }
    path_free(dir);

    if (bgm_file_count > 1) {
        qsort(bgm_files, bgm_file_count, sizeof(char *), bgm_file_compare);
    }

    int item_count = (bgm_file_count > 0) ? bgm_file_count : 1;
    size_t menu_size = sizeof(component_context_menu_t) +
        (size_t)(item_count + 1) * sizeof(((component_context_menu_t *)0)->list[0]);
    bgm_file_menu = calloc(1, menu_size);
    if (!bgm_file_menu) {
        return;
    }
    bgm_file_menu->get_default_selection = get_bgm_file_current_selection;

    if (bgm_file_count == 0) {
        bgm_file_menu->list[0].text = "未找到音频文件";
        bgm_file_menu->list[0].action = bgm_file_noop;
        bgm_file_menu->list[0].gray = true;
    } else {
        for (int i = 0; i < bgm_file_count; i++) {
            bgm_file_menu->list[i].text = bgm_files[i];
            bgm_file_menu->list[i].action = set_bgm_file;
            bgm_file_menu->list[i].arg = (void *)(uintptr_t)i;
        }
    }
    bgm_file_menu->list[item_count].text = NULL;
}

static bool font_setting_matches(const char *setting, const char *filename) {
    static const char prefix[] = "fonts/";
    size_t prefix_len = sizeof(prefix) - 1;
    return setting && strncmp(setting, prefix, prefix_len) == 0 &&
        strcmp(setting + prefix_len, filename) == 0;
}

static void set_font_file(menu_t *menu, void *arg) {
    int index = (int)(uintptr_t)arg;
    if (index < 0 || index > font_file_count) {
        return;
    }

    char *new_value = NULL;
    const char *selected = "";
    if (index > 0) {
        static const char prefix[] = "fonts/";
        size_t prefix_len = sizeof(prefix) - 1;
        size_t filename_len = strlen(font_files[index - 1]);
        new_value = malloc(prefix_len + filename_len + 1);
        if (!new_value) {
            return;
        }
        memcpy(new_value, prefix, prefix_len);
        memcpy(new_value + prefix_len, font_files[index - 1], filename_len + 1);
        selected = new_value;
    }

    if (strcmp(menu->settings.font_file ? menu->settings.font_file : "", selected) != 0) {
        char *saved_value = strdup(selected);
        if (saved_value) {
            free(menu->settings.font_file);
            menu->settings.font_file = saved_value;
            settings_save(&menu->settings);
            menu_show_error(menu, (char *)"字体设置已保存，请重启主机以应用新字库。");
        }
    }
    free(new_value);
}

static int get_font_file_current_selection(menu_t *menu) {
    for (int i = 0; i < font_file_count; i++) {
        if (font_setting_matches(menu->settings.font_file, font_files[i])) {
            return i + 1;
        }
    }
    return 0;
}

static int font_file_compare(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcasecmp(sa, sb);
}

static void font_files_free(void) {
    for (int i = 0; i < font_file_count; i++) {
        free(font_files[i]);
        font_files[i] = NULL;
    }
    font_file_count = 0;
    free(font_file_menu);
    font_file_menu = NULL;
}

static void font_files_scan(menu_t *menu) {
    font_files_free();

    path_t *dir = path_init(menu->storage_prefix, MENU_FONT_DIRECTORY);
    directory_create(path_get(dir));

    dir_t info;
    int result = dir_findfirst(path_get(dir), &info);
    while (result == 0) {
        if (info.d_type != DT_DIR && font_file_count < FONT_FILE_MAX) {
            const char *ext = file_get_extension(info.d_name);
            if (ext && file_has_extensions_ex(ext, font_extensions)) {
                char *name = strdup(info.d_name);
                if (name) {
                    font_files[font_file_count++] = name;
                }
            }
        }
        result = dir_findnext(path_get(dir), &info);
    }
    path_free(dir);

    if (font_file_count > 1) {
        qsort(font_files, font_file_count, sizeof(char *), font_file_compare);
    }

    size_t item_count = (size_t)font_file_count + 1;
    size_t menu_size = sizeof(component_context_menu_t) +
        (item_count + 1) * sizeof(((component_context_menu_t *)0)->list[0]);
    font_file_menu = calloc(1, menu_size);
    if (!font_file_menu) {
        return;
    }
    font_file_menu->get_default_selection = get_font_file_current_selection;
    font_file_menu->list[0].text = "默认内置";
    font_file_menu->list[0].action = set_font_file;
    font_file_menu->list[0].arg = (void *)(uintptr_t)0;
    for (int i = 0; i < font_file_count; i++) {
        font_file_menu->list[i + 1].text = font_files[i];
        font_file_menu->list[i + 1].action = set_font_file;
        font_file_menu->list[i + 1].arg = (void *)(uintptr_t)(i + 1);
    }
    font_file_menu->list[item_count].text = NULL;
}

static const char *get_font_file_display_name(menu_t *menu) {
    if (!menu->settings.font_file || !menu->settings.font_file[0]) {
        return "默认内置";
    }
    for (int i = 0; i < font_file_count; i++) {
        if (font_setting_matches(menu->settings.font_file, font_files[i])) {
            return font_files[i];
        }
    }
    return menu->settings.font_file;
}

static void set_preview_enabled_type(
    menu_t *menu, void *arg) {
    menu->settings.preview_enabled =
        (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_pal60_type(menu_t *menu, void *arg) {
    menu->settings.pal60_enabled = (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void set_joybus_rtc_enabled_type(menu_t *menu, void *arg) {
    menu->settings.joybus_rtc_enabled = (bool)(uintptr_t)arg;
    settings_save(&menu->settings);
}

static void toggle_shadow_cpak_enabled(menu_t *menu, void *arg) {
    (void)arg;
    menu->settings.shadow_cpak_enabled = !menu->settings.shadow_cpak_enabled;
    settings_save(&menu->settings);
}

static void toggle_hook_enabled(menu_t *menu, void *arg) {
    (void)arg;
    menu->settings.hook_enabled = !menu->settings.hook_enabled;
    settings_save(&menu->settings);
}

static void toggle_hook_savestates_enabled(menu_t *menu, void *arg) {
    (void)arg;
    menu->settings.hook_savestates_enabled = !menu->settings.hook_savestates_enabled;
    settings_save(&menu->settings);
}

static void toggle_hook_vpak_enabled(menu_t *menu, void *arg) {
    (void)arg;
    menu->settings.hook_vpak_enabled = !menu->settings.hook_vpak_enabled;
    settings_save(&menu->settings);
}

static void toggle_hook_screenshots_enabled(menu_t *menu, void *arg) {
    (void)arg;
    menu->settings.hook_screenshots_enabled = !menu->settings.hook_screenshots_enabled;
    settings_save(&menu->settings);
}

static void toggle_hook_speed_enabled(menu_t *menu, void *arg) {
    (void)arg;
    menu->settings.hook_speed_enabled = !menu->settings.hook_speed_enabled;
    settings_save(&menu->settings);
}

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

// SC64SS：复位按钮：返回菜单（如 SummerCart64 的做法），或
// 重新启动之前运行的游戏（view_startup_init）
static void set_reset_restarts_rom_type (menu_t *menu, void *arg) {
    menu->settings.reset_restarts_rom = (bool)(uintptr_t)(arg);
    if (!menu->settings.reset_restarts_rom) {
        free(menu->settings.reset_rom_path);
        menu->settings.reset_rom_path = strdup("");
    }
    settings_save(&menu->settings);
}

// SC64SS：每个游戏都会得到的存档状态热键（ROM 自己的选项可覆盖它们）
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
   子菜单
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
        { "开启", set_loading_progress_bar_enabled_type,
          (void *)(uintptr_t)true },
        { "关闭", set_loading_progress_bar_enabled_type,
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
        { "开启", set_protected_entries_type,
          (void *)(uintptr_t)true },
        { "关闭", set_protected_entries_type,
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
        { "开启", set_soundfx_enabled_type,
          (void *)(uintptr_t)true },
        { "关闭", set_soundfx_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_bgm_mode_current_selection(
    menu_t *menu) {
    switch (menu->settings.bgm_mode) {
        case BGM_MODE_LOOP_ONE:
            return 0;
        case BGM_MODE_LOOP_ALL:
            return 1;
        default:
            return 2;
    }
}

static component_context_menu_t
set_bgm_mode_context_menu = {
    .get_default_selection =
        get_bgm_mode_current_selection,
    .list = {
        { "打开（循环单首）", set_bgm_mode_type,
          (void *)(uintptr_t)BGM_MODE_LOOP_ONE },
        { "打开（循环全部）", set_bgm_mode_type,
          (void *)(uintptr_t)BGM_MODE_LOOP_ALL },
        { "关闭", set_bgm_mode_type,
          (void *)(uintptr_t)BGM_MODE_OFF },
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
        { "开启", set_preview_enabled_type,
          (void *)(uintptr_t)true },
        { "关闭", set_preview_enabled_type,
          (void *)(uintptr_t)false },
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
        { "开启", set_use_saves_folder_type,
          (void *)(uintptr_t)true },
        { "关闭", set_use_saves_folder_type,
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
        { "开启", set_show_saves_folder_type,
          (void *)(uintptr_t)true },
        { "关闭", set_show_saves_folder_type,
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
        { "开启", set_show_save_files_type,
          (void *)(uintptr_t)true },
        { "关闭", set_show_save_files_type,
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
        { "开启", set_show_cheat_files_type,
          (void *)(uintptr_t)true },
        { "关闭", set_show_cheat_files_type,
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
        { "开启", set_pal60_type, (void *)(uintptr_t)true },
        { "关闭", set_pal60_type, (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_wrap_file_list_scrolling_current_selection(menu_t *menu) {
    return menu->settings.wrap_file_list_scrolling ? 0 : 1;
}

static component_context_menu_t set_wrap_file_list_scrolling_context_menu = {
    .get_default_selection = get_wrap_file_list_scrolling_current_selection,
    .list = {
        { "开启", set_wrap_file_list_scrolling_type, (void *)(uintptr_t)true },
        { "关闭", set_wrap_file_list_scrolling_type, (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static char shadow_cpak_enabled_text[64] = "映射记忆卡自动切换（关闭）";
static char hook_master_text[48] = "Hook 总开关";
static char hook_savestates_text[48] = "即时存档";
static char hook_vpak_text[48] = "虚拟手柄记忆卡";
static char hook_screenshots_text[48] = "截图";
static char hook_speed_text[48] = "慢动作";

static void refresh_hook_texts(menu_t *menu) {
    const char *on = "开启";
    const char *off = "关闭";
    snprintf(shadow_cpak_enabled_text, sizeof(shadow_cpak_enabled_text),
             "映射记忆卡自动切换（%s）",
             menu->settings.shadow_cpak_enabled ? on : off);
    snprintf(hook_master_text, sizeof(hook_master_text), "Hook 总开关（%s）",
             menu->settings.hook_enabled ? on : off);
    snprintf(hook_savestates_text, sizeof(hook_savestates_text), "即时存档（%s）",
             menu->settings.hook_savestates_enabled ? on : off);
    snprintf(hook_vpak_text, sizeof(hook_vpak_text), "虚拟手柄记忆卡（%s）",
             menu->settings.hook_vpak_enabled ? on : off);
    snprintf(hook_screenshots_text, sizeof(hook_screenshots_text), "截图（%s）",
             menu->settings.hook_screenshots_enabled ? on : off);
    snprintf(hook_speed_text, sizeof(hook_speed_text), "慢动作（%s）",
             menu->settings.hook_speed_enabled ? on : off);
}

static component_context_menu_t set_hook_options_menu = {
    .list = {
        { .text = hook_master_text, .action = toggle_hook_enabled, .stay = true },
        { .text = hook_savestates_text, .action = toggle_hook_savestates_enabled, .stay = true },
        { .text = hook_vpak_text, .action = toggle_hook_vpak_enabled, .stay = true },
        { .text = hook_screenshots_text, .action = toggle_hook_screenshots_enabled, .stay = true },
        { .text = hook_speed_text, .action = toggle_hook_speed_enabled, .stay = true },
        { .text = "快捷键", .action = open_hotkeys },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_joybus_rtc_current_selection(menu_t *menu) {
    return menu->settings.joybus_rtc_enabled ? 0 : 1;
}

static component_context_menu_t set_joybus_rtc_enabled_type_context_menu = {
    .get_default_selection = get_joybus_rtc_current_selection,
    .list = {
        { "开启", set_joybus_rtc_enabled_type, (void *)(uintptr_t)true },
        { "关闭", set_joybus_rtc_enabled_type, (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static int get_reset_restarts_rom_current_selection (menu_t *menu) {
    return menu->settings.reset_restarts_rom ? 1 : 0;
}

static component_context_menu_t set_reset_button_context_menu = {
    .get_default_selection = get_reset_restarts_rom_current_selection,
    .list = {
        {.text = "返回菜单", .action = set_reset_restarts_rom_type, .arg = (void *)(uintptr_t)(false) },
        {.text = "重启游戏", .action = set_reset_restarts_rom_type, .arg = (void *)(uintptr_t)(true) },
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
        { "开启", set_use_rom_fast_reboot_enabled_type,
          (void *)(uintptr_t)true },
        { "关闭", set_use_rom_fast_reboot_enabled_type,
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
        { "开启", set_show_browser_file_extensions_type,
          (void *)(uintptr_t)true },
        { "关闭", set_show_browser_file_extensions_type,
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
        { "开启", set_show_browser_rom_tags_type,
          (void *)(uintptr_t)true },
        { "关闭", set_show_browser_rom_tags_type,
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
        { "开启", set_rumble_enabled_type,
          (void *)(uintptr_t)true },
        { "关闭", set_rumble_enabled_type,
          (void *)(uintptr_t)false },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};
#endif

static component_context_menu_t options_context_menu = {
    .list = {
        { .text = "显示隐藏文件", .submenu = &set_protected_entries_type_context_menu },
        { .text = "音效", .submenu = &set_soundfx_enabled_type_context_menu },
        { .text = "背景音乐", .submenu = &set_bgm_mode_context_menu },
        { .text = "背景音乐文件", .submenu = NULL },
        { .text = "自定义字体", .submenu = NULL },
        { .text = "自定义预览图", .submenu = &set_preview_enabled_type_context_menu },
        { .text = "使用存档文件夹", .submenu = &set_use_saves_folder_type_context_menu },
        { .text = "显示存档文件夹", .submenu = &set_show_saves_folder_type_context_menu },
        { .text = "显示存档文件", .submenu = &set_show_save_files_type_context_menu },
        { .text = "显示金手指文件", .submenu = &set_show_cheat_files_type_context_menu },
        { .text = "列表循环滚动", .submenu = &set_wrap_file_list_scrolling_context_menu },
        { .text = "Hook 高级设置", .submenu = &set_hook_options_menu },
        { .text = shadow_cpak_enabled_text, .action = toggle_shadow_cpak_enabled, .stay = true },
        { .text = "禁用RTC（动物森林需关闭）", .submenu = &set_joybus_rtc_enabled_type_context_menu },
        { .text = "PAL60 模式", .submenu = &set_pal60_type_context_menu },
        { .text = "重置按钮", .submenu = &set_reset_button_context_menu },
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        { .text = "ROM 加载进度条", .submenu = &set_loading_progress_bar_enabled_context_menu },
#else
        { .text = "快速重启 ROM", .submenu = &set_use_rom_fast_reboot_context_menu },
#endif
        { "移除背景", .action = remove_background_image },
#ifdef BETA_SETTINGS
        { .text = "隐藏 ROM 扩展名", .submenu = &set_show_browser_file_extensions_context_menu },
        { .text = "隐藏 ROM 标签", .submenu = &set_show_browser_rom_tags_context_menu },
        { .text = "震动反馈", .submenu = &set_rumble_enabled_type_context_menu },
#endif
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    refresh_hook_texts(menu);
    if (ui_components_context_menu_process(
            menu, &options_context_menu)) {
        return;
    }

    if (menu->actions.enter) {
        if (show_message_reset_settings) {
            settings_reset_to_defaults();
            menu_show_error(menu, (char*)"请重启 N64 以生效！");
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
        "菜单设置编辑器"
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
        "默认目录",
        menu->settings.default_directory,
        "A：进入",
        "显示隐藏文件",
        format_switch(menu->settings.show_protected_entries),
        "音效",
        format_switch(menu->settings.soundfx_enabled),
        "背景音乐",
        format_bgm_mode(menu->settings.bgm_mode),
        "背景音乐文件",
        (menu->settings.bgm_file && menu->settings.bgm_file[0])
            ? menu->settings.bgm_file : "未选择",
        "字体",
        get_font_file_display_name(menu),
        "自定义预览图",
        format_switch(menu->settings.preview_enabled),
        "使用存档文件夹",
        format_switch(menu->settings.use_saves_folder),
        "显示存档文件夹",
        format_switch(menu->settings.show_saves_folder),
        "显示存档文件",
        format_switch(menu->settings.show_save_files),
        "显示金手指文件",
        format_switch(menu->settings.show_cheat_files),
        "映射记忆卡自动切换",
        format_switch(menu->settings.shadow_cpak_enabled),
        "PAL60 模式",
        format_switch(menu->settings.pal60_enabled),
        "列表循环滚动",
        format_switch(menu->settings.wrap_file_list_scrolling),
        "禁用RTC（动物森林需关闭）",
        format_switch(menu->settings.joybus_rtc_enabled),
        "重置按钮",
        (menu->settings.reset_restarts_rom ? "重启游戏" : "返回菜单"),
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
        "ROM 加载进度条",
        format_switch(menu->settings.loading_progress_bar_enabled),
#else
        "快速重启 ROM",
        format_switch(menu->settings.rom_fast_reboot_enabled),
#endif
#ifdef BETA_SETTINGS
        "隐藏 ROM 扩展名",
        format_switch(menu->settings.show_browser_file_extensions),
        "隐藏 ROM 标签",
        format_switch(menu->settings.show_browser_rom_tags),
        "震动反馈",
        format_switch(menu->settings.rumble_enabled),
#endif
        "* 注意：该设置可能导致黑屏。",
        "  若出现问题，需手动编辑 SD 卡上的",
        "  menu/config.ini 以关闭该选项。"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n%s",
        "A：进入", "B：返回"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "R：%s\n\n",
        "是否重置所有设置？"
    );

    refresh_hook_texts(menu);
    ui_components_context_menu_draw(&options_context_menu);

    if (show_message_reset_settings) {
        ui_components_messagebox_draw(
            "%s\n\nA：%s    B：%s",
            "是否重置所有设置？",
            "是",
            "取消"
        );
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_settings_init(menu_t *menu) {
    bgm_files_scan(menu);
    font_files_scan(menu);
    refresh_hook_texts(menu);
    ui_components_context_menu_init(&options_context_menu);
    for (int i = 0; options_context_menu.list[i].text != NULL; i++) {
        if (strcmp(options_context_menu.list[i].text, "背景音乐文件") == 0) {
            options_context_menu.list[i].submenu = bgm_file_menu;
        } else if (strcmp(options_context_menu.list[i].text, "字体") == 0) {
            options_context_menu.list[i].submenu = font_file_menu;
        }
    }
}


void view_settings_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
