/**
 * @file settings.h
 * @brief 菜单设置（Menu Settings）
 * @ingroup menu 
 */

 #include "lang.h"  // 放在文件顶部已有 include 的区域

#ifndef SETTINGS_H__
#define SETTINGS_H__

/* Reserve space for up to four built-in tracks. */
#define BGM_TRACK_CAPACITY 4

typedef enum {
    BGM_TRACK_FLYING_DREAMS,
    BGM_TRACK_WARM_WAVES,
    BGM_TRACK_BLUE_HORIZON,
    BGM_TRACK_WHITE_STONES,
    BGM_TRACK_AVAILABLE_COUNT,
} bgm_track_t;

/** @brief 设置结构体定义 */
typedef struct {
    /** @brief 设置架构版本（用于兼容性判断） */
    int schema_revision;

    /** @brief 当前界面语言 */
    lang_id_t language;

    /** @brief 是否为菜单首次运行 */
    bool first_run;

    /** @brief 在 PAL 主机上强制使用 60Hz 刷新率 */
    bool pal60_enabled;

    /** @brief 强制 VI 输出逐行扫描（240p），适用于无法正确显示隔行信号的电视或设备 */
    bool force_progressive_scan;

    /** @brief 在文件浏览器中显示被过滤/保护的文件或目录 */
    bool show_protected_entries;

    /** @brief 菜单启动时默认进入的目录路径 */
    char *default_directory;

    /** @brief 将存档文件放入单独的 saves 子目录中 */
    bool use_saves_folder;

    /** @brief 在文件浏览器中显示 saves 文件夹 */
    bool show_saves_folder;

    /** @brief 在文件浏览器中显示存档文件（.sav） */
    bool show_save_files;

    /** @brief 在文件浏览器中显示金手指文件（.cht） */
    bool show_cheat_files;

    /** @brief 在文件浏览器中显示 ROM 配置文件 */
    bool show_rom_configuration_files;

    /** @brief 在文件浏览器中显示 ROM 文件扩展名 */
    bool show_browser_file_extensions;

    /** @brief 在文件浏览器中显示 ROM 标签（如 [!]、(U)、(E) 等） */
    bool show_browser_rom_tags;

    /** @brief Wrap file list scrolling (infinite/circular navigation) */
    bool wrap_file_list_scrolling;

    /** @brief 是否启用背景音乐 */
    bool bgm_enabled;

    /** @brief Selected built-in background music track */
    bgm_track_t bgm_track;

    /** @brief 是否启用菜单音效 */
    bool soundfx_enabled;

    /** @brief 是否启用菜单震动反馈 */
    bool rumble_enabled;

    /** @brief 是否启用自定义预览图 */
    bool preview_enabled;

    /** @brief 预览图来源：0 = 原封面图（boxart），1 = A3D 标签（labels.db / /menu/labels PNG） */
    int preview_type;

    /** @brief 使用的字库 */
    char *font_file;
    /** @brief Enable viewing the full ROM description (when available) via a dedicated scrollable screen */
    bool show_full_rom_descriptions;

    /** @brief 启动 ROM 时保持 Joybus RTC 运行（仅运行时有效，不保存到配置文件） */
    bool joybus_rtc_enabled;

    /** @brief SC64SS: the save state hotkeys every game gets unless its own ini says otherwise ("L+R+Up") */
    char *ss_key_save;
    char *ss_key_load;
    char *ss_key_panel;
    char *ss_key_step;
    /** @brief SC64SS: how many times each of those was set for every game. A game's own key
     *  set before the last such set of that key no longer counts (hotkey_*_set in its ini). */
    int ss_key_set_save;
    int ss_key_set_load;
    int ss_key_set_panel;
    int ss_key_set_step;
    /** @brief SC64SS: the screenshot button every game gets (empty: none), and its count */
    char *ss_key_shot;
    int ss_key_set_shot;

    /** @brief SC64SS: the reset button starts the game that was running again, instead of the menu */
    bool reset_restarts_rom;

    /** @brief SC64SS: the game a reset starts again (noted at each launch while the above is on, taken away at every start) */
    char *reset_rom_path;

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    /** @brief 是否允许跳过菜单，在开机或按下 RESET 时直接加载 ROM */
    bool rom_autoload_enabled;

    /** @brief 自动加载 ROM 的路径 */
    char *rom_autoload_path;

    /** @brief 自动加载 ROM 的文件名 */
    char *rom_autoload_filename;
    
    /** @brief 加载 ROM 时是否显示进度条 */
    bool loading_progress_bar_enabled;
#else
    /** @brief 是否允许通过 RESET 键快速重启 ROM（不返回菜单） */
    bool rom_fast_reboot_enabled;
#endif

} settings_t;


/** @brief 初始化设置文件路径 */
void settings_init (char *path);

/** @brief 从存储设备加载设置到结构体 */
void settings_load (settings_t *settings);

/** @brief 将当前设置保存到存储设备 */
void settings_save (settings_t *settings);

/** @brief 重置所有设置为默认值 */
void settings_reset_to_defaults();

#endif