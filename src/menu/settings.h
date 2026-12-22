/**
 * @file settings.h
 * @brief 菜单设置（Menu Settings）
 * @ingroup menu 
 */

#ifndef SETTINGS_H__
#define SETTINGS_H__

/** @brief 背景音乐文件所在目录（相对 SD 卡存储前缀） */
#define MENU_BGM_DIRECTORY "menu/bgm"

/** @brief 可选字体文件所在目录（相对 SD 卡存储前缀） */
#define MENU_FONT_DIRECTORY "menu/fonts"

/** @brief 背景音乐播放模式 */
typedef enum {
    BGM_MODE_OFF = 0,       /**< 关闭 */
    BGM_MODE_LOOP_ONE = 1,  /**< 打开（循环单首） */
    BGM_MODE_LOOP_ALL = 2,  /**< 打开（循环全部） */
} bgm_mode_t;

/** @brief 设置结构体定义 */
typedef struct {
    /** @brief 设置架构版本（用于兼容性判断） */
    int schema_revision;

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

    /** @brief 文件列表滚动是否循环（无限/环形导航） */
    bool wrap_file_list_scrolling;

    /** @brief 背景音乐播放模式（关闭/循环单首/循环全部） */
    bgm_mode_t bgm_mode;

    /** @brief 选中的背景音乐文件名（位于 SD:/menu/bgm 目录下） */
    char *bgm_file;

    /** @brief 是否启用菜单音效 */
    bool soundfx_enabled;

    /** @brief 是否启用菜单震动反馈 */
    bool rumble_enabled;

    /** @brief 是否启用自定义预览图 */
    bool preview_enabled;

    /** @brief 使用的字库 */
    char *font_file;
    /** @brief 允许通过专用的可滚动界面查看完整的 ROM 描述（若有） */
    bool show_full_rom_descriptions;
    /** @brief 为实体手柄记忆卡启用按游戏自动映射的 SD 卡镜像 */
    bool shadow_cpak_enabled;

    /** @brief SC64SS：所有游戏的 Hook 全局总控与三个子功能的全局开关 */
    bool hook_enabled;
    bool hook_savestates_enabled;
    bool hook_vpak_enabled;
    bool hook_screenshots_enabled;
    bool hook_speed_enabled;

    /** @brief 启动 ROM 时保持 Joybus RTC 运行（保存到配置文件） */
    bool joybus_rtc_enabled;

    /** @brief SC64SS：除非游戏自己的 ini 另有说明，否则每个游戏都会得到的存档状态热键（"L+R+Up"） */
    char *ss_key_save;
    char *ss_key_load;
    char *ss_key_panel;
    char *ss_key_step;
    /** @brief SC64SS：上述各项分别为每个游戏设置的次数。若某游戏自己的按键
     *  在该按键最后一次此类设置之前设置，则不再计入（其 ini 中的 hotkey_*_set）。 */
    int ss_key_set_save;
    int ss_key_set_load;
    int ss_key_set_panel;
    int ss_key_set_step;
    /** @brief SC64SS：每个游戏都会得到的截图按键（留空：无）及其次数 */
    char *ss_key_shot;
    int ss_key_set_shot;

    /** @brief SC64SS：复位按钮会重新启动之前运行的游戏，而不是返回菜单 */
    bool reset_restarts_rom;

    /** @brief SC64SS：复位时重新启动的游戏（在上方选项开启期间每次启动时记录，每次启动开始时清除） */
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
