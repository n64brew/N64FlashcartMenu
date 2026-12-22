#include <libdragon.h>
#include "ini_parser.h"

#include "settings.h"
#include "utils/fs.h"

/** @brief 当前设置文件的完整路径（由 settings_init 设置） */
static char *settings_path = NULL;

/** @brief 设置的默认值（工厂初始化值） */
static settings_t init = {
    .schema_revision = 1,                  // 设置结构版本号
    .first_run = true,                     // 首次运行标志
    .pal60_enabled = true,                 // PAL 主机是否启用 60Hz
    .joybus_rtc_enabled = true,            // 启动 ROM 时保持 Joybus RTC 运行
    .force_progressive_scan = false,       // 强制逐行扫描（240p）
    .show_protected_entries = false,       // 是否显示受保护文件
    .default_directory = "/",              // 默认启动目录（根目录）
    .font_file = "",                       // 使用的字库（使用内置）
    .use_saves_folder = true,              // 使用 saves 子目录存放存档
    .show_saves_folder = false,            // 是否显示 saves 文件夹
    .show_save_files = false,              // 是否显示 .sav 文件
    .show_cheat_files = false,             // 是否显示金手指文件
    .show_rom_configuration_files = false, // 是否显示 ROM 配置文件
    .soundfx_enabled = true,               // 是否启用菜单音效
    .bgm_mode = BGM_MODE_OFF,              // 背景音乐播放模式（默认关闭）
    .bgm_file = "",                        // 背景音乐文件名（/menu/bgm）
    .preview_enabled = false,              // 是否启用自定义预览图

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    .rom_autoload_enabled = false,         // 是否启用 ROM 自动加载
    .rom_autoload_path = "",               // 自动加载 ROM 的路径
    .rom_autoload_filename = "",           // 自动加载 ROM 的文件名
    .loading_progress_bar_enabled = true,   // 是否显示加载进度条
#else
    .rom_fast_reboot_enabled = false,      // 是否启用快速重启 ROM
#endif

    /* ===== Beta 功能标志（应始终初始化为默认值）===== */
    .show_browser_file_extensions = true,  // 是否显示文件扩展名
    .show_browser_rom_tags = true,          // 是否显示 ROM 标签
    .rumble_enabled = false,               // 是否启用震动反馈
    .wrap_file_list_scrolling = true,
    .show_full_rom_descriptions = false,
    .shadow_cpak_enabled = false,
    .hook_enabled = true,
    .hook_savestates_enabled = true,
    .hook_vpak_enabled = true,
    .hook_screenshots_enabled = true,
    .hook_speed_enabled = true,
    /* SC64SS: 存档状态快捷键 */
    .ss_key_save = "L+R+Up",
    .ss_key_load = "L+R+Down",
    .ss_key_panel = "R+Z+Start",
    .ss_key_step = "L",
    .ss_key_shot = "",
    /* SC64SS: 重置按钮 */
    .reset_restarts_rom = false,
    .reset_rom_path = "",
};

/** @brief 初始化设置系统并指定配置文件路径 */
void settings_init (char *path) {
    if (settings_path) {
        free(settings_path);
    }
    settings_path = strdup(path);
}

/** @brief 从 SD 卡加载设置到内存 */
void settings_load (settings_t *settings) {
    /* 如果配置文件不存在，则创建并写入默认值 */
    if (!file_exists(settings_path)) {
        settings_save(&init);
    }

    ini_t *ini = ini_try_load(settings_path);

    settings->schema_revision =
        ini_get_int(ini, "menu", "schema_revision", init.schema_revision);

    settings->first_run =
        ini_get_bool(ini, "menu", "first_run", init.first_run);
    settings->pal60_enabled =
        ini_get_bool(ini, "menu", "pal60", init.pal60_enabled);
    settings->joybus_rtc_enabled =
        ini_get_bool(ini, "menu", "joybus_rtc_enabled", init.joybus_rtc_enabled);
    settings->force_progressive_scan =
        ini_get_bool(ini, "menu", "force_progressive_scan", init.force_progressive_scan);
    settings->show_protected_entries =
        ini_get_bool(ini, "menu", "show_protected_entries", init.show_protected_entries);

    free(settings->default_directory);
    settings->default_directory =
        strdup(ini_get_string(ini, "menu", "default_directory", init.default_directory));

    settings->use_saves_folder =
        ini_get_bool(ini, "menu", "use_saves_folder", init.use_saves_folder);
    settings->show_saves_folder =
        ini_get_bool(ini, "menu", "show_saves_folder", init.show_saves_folder);
    settings->show_save_files =
        ini_get_bool(ini, "menu", "show_save_files", init.show_save_files);
    settings->show_cheat_files =
        ini_get_bool(ini, "menu", "show_cheat_files", init.show_cheat_files);
    settings->show_rom_configuration_files =
        ini_get_bool(ini, "menu", "show_rom_configuration_files", init.show_rom_configuration_files);

    settings->soundfx_enabled =
        ini_get_bool(ini, "menu", "soundfx_enabled", init.soundfx_enabled);
    int bgm_mode = ini_get_int(ini, "menu", "bgm_mode", -1);
    if (bgm_mode < BGM_MODE_OFF) {
        /* 兼容旧配置：bgm_enabled=true 视为循环单首。 */
        bgm_mode = ini_get_bool(ini, "menu", "bgm_enabled", false)
            ? BGM_MODE_LOOP_ONE : BGM_MODE_OFF;
    }
    if (bgm_mode > BGM_MODE_LOOP_ALL) {
        bgm_mode = BGM_MODE_OFF;
    }
    settings->bgm_mode = (bgm_mode_t)bgm_mode;
    free(settings->bgm_file);
    settings->bgm_file =
        strdup(ini_get_string(ini, "menu", "bgm_file", init.bgm_file));

    settings->preview_enabled =
        ini_get_bool(ini, "menu", "preview_enabled", init.preview_enabled);

    free(settings->font_file);
    settings->font_file =
        strdup(ini_get_string(ini, "menu", "font_file", init.font_file));

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    settings->rom_autoload_enabled =
        ini_get_bool(ini, "menu", "autoload_rom_enabled", init.rom_autoload_enabled);

    free(settings->rom_autoload_path);
    settings->rom_autoload_path =
        strdup(ini_get_string(ini, "autoload", "rom_path", init.rom_autoload_path));

    free(settings->rom_autoload_filename);
    settings->rom_autoload_filename =
        strdup(ini_get_string(ini, "autoload", "rom_filename", init.rom_autoload_filename));

    settings->loading_progress_bar_enabled =
        ini_get_bool(ini, "menu", "loading_progress_bar_enabled", init.loading_progress_bar_enabled);
#else
    settings->rom_fast_reboot_enabled =
        ini_get_bool(ini, "menu", "reboot_rom_enabled", init.rom_fast_reboot_enabled);
#endif

    /* ===== Beta 功能（可能尚未写入配置文件）===== */
    settings->show_browser_file_extensions =
        ini_get_bool(ini, "menu", "show_browser_file_extensions", init.show_browser_file_extensions);
    settings->show_browser_rom_tags =
        ini_get_bool(ini, "menu", "show_browser_rom_tags", init.show_browser_rom_tags);
    settings->rumble_enabled =
        ini_get_bool(ini, "menu_beta_flag", "rumble_enabled", init.rumble_enabled);
    settings->wrap_file_list_scrolling =
        ini_get_bool(ini, "menu", "wrap_file_list_scrolling", init.wrap_file_list_scrolling);
    settings->show_full_rom_descriptions =
        ini_get_bool(ini, "menu", "show_full_rom_descriptions", init.show_full_rom_descriptions);
    settings->shadow_cpak_enabled =
        ini_get_bool(ini, "menu", "shadow_cpak_enabled", init.shadow_cpak_enabled);
    settings->hook_enabled =
        ini_get_bool(ini, "menu", "hook_enabled", init.hook_enabled);
    settings->hook_savestates_enabled =
        ini_get_bool(ini, "menu", "hook_savestates_enabled", init.hook_savestates_enabled);
    settings->hook_vpak_enabled =
        ini_get_bool(ini, "menu", "hook_vpak_enabled", init.hook_vpak_enabled);
    settings->hook_screenshots_enabled =
        ini_get_bool(ini, "menu", "hook_screenshots_enabled", init.hook_screenshots_enabled);
    settings->hook_speed_enabled =
        ini_get_bool(ini, "menu", "hook_speed_enabled", init.hook_speed_enabled);

    /* SC64SS: 存档状态快捷键 */
    free(settings->ss_key_save);
    settings->ss_key_save = strdup(ini_get_string(ini, "savestates", "hotkey_save", init.ss_key_save));
    free(settings->ss_key_load);
    settings->ss_key_load = strdup(ini_get_string(ini, "savestates", "hotkey_load", init.ss_key_load));
    free(settings->ss_key_panel);
    settings->ss_key_panel = strdup(ini_get_string(ini, "savestates", "hotkey_panel", init.ss_key_panel));
    free(settings->ss_key_step);
    settings->ss_key_step = strdup(ini_get_string(ini, "savestates", "hotkey_step", init.ss_key_step));
    settings->ss_key_set_save = ini_get_int(ini, "savestates", "hotkey_save_set", 0);
    settings->ss_key_set_load = ini_get_int(ini, "savestates", "hotkey_load_set", 0);
    settings->ss_key_set_panel = ini_get_int(ini, "savestates", "hotkey_panel_set", 0);
    settings->ss_key_set_step = ini_get_int(ini, "savestates", "hotkey_step_set", 0);
    free(settings->ss_key_shot);
    settings->ss_key_shot = strdup(ini_get_string(ini, "savestates", "screenshot_button", init.ss_key_shot));
    settings->ss_key_set_shot = ini_get_int(ini, "savestates", "screenshot_button_set", 0);

    /* SC64SS: 重置按钮 */
    settings->reset_restarts_rom = ini_get_bool(ini, "menu", "reset_restarts_rom", init.reset_restarts_rom);
    free(settings->reset_rom_path);
    settings->reset_rom_path = strdup(ini_get_string(ini, "reset", "rom_path", init.reset_rom_path));

    ini_free(ini);
}

/** @brief 将当前设置保存到 SD 卡 */
void settings_save (settings_t *settings) {
    ini_t *ini = ini_create();

    ini_set_int(ini, "menu", "schema_revision", settings->schema_revision);
    ini_set_bool(ini, "menu", "first_run", settings->first_run);
    ini_set_bool(ini, "menu", "pal60", settings->pal60_enabled);
    ini_set_bool(ini, "menu", "joybus_rtc_enabled", settings->joybus_rtc_enabled);
    ini_set_bool(ini, "menu", "force_progressive_scan", settings->force_progressive_scan);
    ini_set_bool(ini, "menu", "show_protected_entries", settings->show_protected_entries);
    ini_set_string(ini, "menu", "default_directory", settings->default_directory);

    ini_set_bool(ini, "menu", "use_saves_folder", settings->use_saves_folder);
    ini_set_bool(ini, "menu", "show_saves_folder", settings->show_saves_folder);
    ini_set_bool(ini, "menu", "show_save_files", settings->show_save_files);
    ini_set_bool(ini, "menu", "show_cheat_files", settings->show_cheat_files);
    ini_set_bool(ini, "menu", "show_rom_configuration_files", settings->show_rom_configuration_files);

    ini_set_bool(ini, "menu", "soundfx_enabled", settings->soundfx_enabled);
    ini_set_int(ini, "menu", "bgm_mode", (int)settings->bgm_mode);
    ini_set_bool(ini, "menu", "bgm_enabled", settings->bgm_mode != BGM_MODE_OFF);
    ini_set_string(ini, "menu", "bgm_file", settings->bgm_file);
    ini_set_bool(ini, "menu", "preview_enabled", settings->preview_enabled);
    ini_set_string(ini, "menu", "font_file", settings->font_file);

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    ini_set_bool(ini, "menu", "autoload_rom_enabled", settings->rom_autoload_enabled);
    ini_set_string(ini, "autoload", "rom_path", settings->rom_autoload_path);
    ini_set_string(ini, "autoload", "rom_filename", settings->rom_autoload_filename);
    ini_set_bool(ini, "menu", "loading_progress_bar_enabled", settings->loading_progress_bar_enabled);
#else
    ini_set_bool(ini, "menu", "reboot_rom_enabled", settings->rom_fast_reboot_enabled);
#endif

    /* ===== Beta 功能（正式发布前不应保存）===== */
    // ini_set_bool(ini, "menu", "show_browser_file_extensions", settings->show_browser_file_extensions);
    // ini_set_bool(ini, "menu", "show_browser_rom_tags", settings->show_browser_rom_tags);
    ini_set_bool(ini, "menu", "wrap_file_list_scrolling", settings->wrap_file_list_scrolling);
    ini_set_bool(ini, "menu", "show_full_rom_descriptions", settings->show_full_rom_descriptions);
    ini_set_bool(ini, "menu", "shadow_cpak_enabled", settings->shadow_cpak_enabled);
    ini_set_bool(ini, "menu", "hook_enabled", settings->hook_enabled);
    ini_set_bool(ini, "menu", "hook_savestates_enabled", settings->hook_savestates_enabled);
    ini_set_bool(ini, "menu", "hook_vpak_enabled", settings->hook_vpak_enabled);
    ini_set_bool(ini, "menu", "hook_screenshots_enabled", settings->hook_screenshots_enabled);
    ini_set_bool(ini, "menu", "hook_speed_enabled", settings->hook_speed_enabled);
    // ini_set_bool(ini, "menu_beta_flag", "rumble_enabled", settings->rumble_enabled);

    /* SC64SS: 存档状态快捷键 */
    ini_set_string(ini, "savestates", "hotkey_save", settings->ss_key_save);
    ini_set_string(ini, "savestates", "hotkey_load", settings->ss_key_load);
    ini_set_string(ini, "savestates", "hotkey_panel", settings->ss_key_panel);
    ini_set_string(ini, "savestates", "hotkey_step", settings->ss_key_step);
    ini_set_int(ini, "savestates", "hotkey_save_set", settings->ss_key_set_save);
    ini_set_int(ini, "savestates", "hotkey_load_set", settings->ss_key_set_load);
    ini_set_int(ini, "savestates", "hotkey_panel_set", settings->ss_key_set_panel);
    ini_set_int(ini, "savestates", "hotkey_step_set", settings->ss_key_set_step);
    ini_set_bool(ini, "menu", "reset_restarts_rom", settings->reset_restarts_rom);   /* SC64SS: 重置按钮 */
    ini_set_string(ini, "reset", "rom_path", settings->reset_rom_path);
    ini_set_string(ini, "savestates", "screenshot_button", settings->ss_key_shot);
    ini_set_int(ini, "savestates", "screenshot_button_set", settings->ss_key_set_shot);

    if (!ini_save(ini, settings_path)) {
        debugf("[SETTINGS] 无法将设置保存到 %s\n", settings_path);
    }

    ini_free(ini);
}

/** @brief 重置所有设置为默认值（删除配置文件） */
void settings_reset_to_defaults() {
    if (settings_path) remove(settings_path);
}
