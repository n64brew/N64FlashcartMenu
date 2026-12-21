/**
 * @file menu.c
 * @brief 菜单系统实现
 * @ingroup menu
 */

#include <stdbool.h>
#include <stdlib.h>
#include <time.h>

#include <libdragon.h>

#include "actions.h"
#include "boot/boot.h"
#include "flashcart/flashcart.h"
#include "fonts.h"
#include "background_music.h"
#include "hdmi.h"
#include "menu_state.h"
#include "menu.h"
#include "audio_player.h"
#include "jpeg_decoder.h"
#include "png_decoder.h"
#include "settings.h"
#include "gameinfo.h"
#include "labels_db.h"
#include "shadow_cpak.h"
#include "sound.h"
#include "usb_comm.h"
#include "utils/fs.h"
#include "views/views.h"

#define MENU_DIRECTORY              "/menu"
#define MENU_SETTINGS_FILE          "config.ini"
#define MENU_CUSTOM_FONT_FILE       "custom.font64"
#define MENU_CUSTOM_BGM_FILE        "custom.wav64"
#define MENU_ROM_LOAD_HISTORY_FILE  "history.ini"

#define MENU_CACHE_DIRECTORY        "cache"
#define BACKGROUND_CACHE_FILE       "background.data"

#define FPS_LIMIT                   (30.0f)

static menu_t *menu;

static bool interlaced = true;

/**
 * @brief 初始化菜单系统。
 * 
 * @param boot_params 指向启动参数结构体的指针。
 */
static void menu_init (boot_params_t *boot_params) {
    menu = calloc(1, sizeof(menu_t));
    assert(menu != NULL);

    menu->boot_params = boot_params;
    menu->boot_params->hook_blob = NULL;
    menu->boot_params->hook_size = 0;
    menu->boot_params->hook_borrowed = false;
    menu->boot_params->watch_reads = true;
    menu->boot_params->boot_patches = NULL;
    menu->boot_params->boot_patch_count = 0;

    menu->mode = MENU_MODE_NONE;
    menu->next_mode = MENU_MODE_STARTUP;

    menu->flashcart_err = flashcart_init(&menu->storage_prefix);
    if (menu->flashcart_err != FLASHCART_OK) {
        menu->next_mode = MENU_MODE_FAULT;
    }

    // SC64SS: 事后分析。RDRAM 的前一千字节在复位后仍会保留（IPL3 会
    // 清除其上方的所有内容），因此卡死游戏遗留的向量页会被
    // 复制到卡带缓冲区 +0x1400 处，PC 可通过 USB 读取它。
    if (menu->flashcart_err == FLASHCART_OK) {
        static uint32_t sc64ss_lowpage[0x100] __attribute__((aligned(16)));
        for (uint32_t i = 0; i < 0x100; i++) {
            sc64ss_lowpage[i] = *(volatile uint32_t *)(0xA0000000UL + 4 * i);
        }
        data_cache_hit_writeback(sc64ss_lowpage, sizeof(sc64ss_lowpage));
        dma_write(sc64ss_lowpage, 0x1FFE1400UL, sizeof(sc64ss_lowpage));
        // SC64SS: 该例程的“退出到菜单”（以及挂起）会以在 +0x1EF8 留下 'EXIT' 作为最后
        // 动作：这次启动是主动请求的，而不是复位键触发的（两者都属于热启动）
        menu->exit_start = (io_read(0x1FFE1EF8UL) == 0x45584954UL);
        io_write(0x1FFE1EF8UL, 0);
        // SC64SS: 当在带有该例程的游戏中按下复位键时，会在 +0x1EFC 留下 'RSET'
        // （它会监视主机的复位前中断）：菜单启动时的复位类型在上电后同样也是热启动，
        // 因此无法区分这两种情况
        menu->reset_start = (io_read(0x1FFE1EFCUL) == 0x52534554UL);
        io_write(0x1FFE1EFCUL, 0);
    }

    joypad_init();
    timer_init();
    rtc_init();
    rspq_init();
    rdpq_init();
    dfs_init(DFS_DEFAULT_LOCATION);

    actions_init();
    sound_init_default();
    sound_init_sfx();

    hdmi_clear_game_id();

    path_t *path = path_init(menu->storage_prefix, MENU_DIRECTORY);

    directory_create(path_get(path));

    path_t *bgm_dir = path_init(menu->storage_prefix, MENU_BGM_DIRECTORY);
    directory_create(path_get(bgm_dir));
    path_free(bgm_dir);

    path_push(path, MENU_SETTINGS_FILE);
    settings_init(path_get(path));
    settings_load(&menu->settings);
    path_pop(path);
    gameinfo_init();
    path_t *labels_path = path_init(menu->storage_prefix, "/menu/labels.db");
    if (labels_path) {
        labels_db_init(path_get(labels_path));
        path_free(labels_path);
    }
    sc64ss_shots_finish(menu->storage_prefix);   // SC64SS: 上一款游戏中的截图，复制到其文件夹

    path_push(path, MENU_ROM_LOAD_HISTORY_FILE);
    bookkeeping_init(path_get(path));
    bookkeeping_load(&menu->bookkeeping);
    menu->load.load_history_id = -1;
    menu->load.load_favorite_id = -1;
    path_pop(path);

    // 在 VI 设置中强制关闭隔行扫描，以兼容难以处理隔行视频输入的电视和其他设备。
    interlaced = !menu->settings.force_progressive_scan;

    resolution_t resolution = {
        .width = 640,
        .height = 480,
        .interlaced = interlaced ? INTERLACE_HALF : INTERLACE_OFF,
    };

    display_init(resolution, DEPTH_16_BPP, 2, GAMMA_NONE, interlaced ? FILTERS_DISABLED : FILTERS_RESAMPLE);
    
    if (menu->settings.pal60_enabled) { // 不能保证硬件 VI 改装能理解此输出
        tv_type_t tv_type = get_tv_type();
        if (tv_type == TV_PAL) {
            // 设置 VI 时序，使其使用 60Hz 信号。
            vi_set_timing_preset(&VI_TIMING_PAL60);

            // FIXME: 如果未显示，则超时并恢复为 PAL 50Hz，
            // 应将其添加为按键确认或复位组合键，而不是通过手动编辑 INI 来重新设置？
            //vi_set_timing_preset(&VI_TIMING_PAL);
        }
    }
    
    display_set_fps_limit(FPS_LIMIT);

    /* 字体初始化 */
    path_push(path, menu->settings.font_file);
    fonts_init(path_get(path));
    path_pop(path);

    // path_push(path, MENU_CUSTOM_BGM_FILE);
    // bgm_init(path_get(path));
    // path_pop(path);

    path_push(path, MENU_CACHE_DIRECTORY);
    directory_create(path_get(path));

    path_push(path, BACKGROUND_CACHE_FILE);
    ui_components_background_init(path_get(path));
    path_pop(path);
    path_pop(path);

    //path_push(path, MENU_CUSTOM_FONT_FILE);
    //fonts_init(path_get(path));
    //path_pop(path);

    // path_push(path, MENU_CUSTOM_BGM_FILE);
    // bgm_init(path_get(path));
    // path_pop(path);

    path_free(path);

    sound_use_sfx(menu->settings.soundfx_enabled);
    sound_set_bgm_file(menu->storage_prefix, menu->settings.bgm_file);
    sound_use_bgm(menu->settings.bgm_mode);

    menu->browser.directory = path_init(menu->storage_prefix, menu->settings.default_directory);
    if (!directory_exists(path_get(menu->browser.directory))) {
        path_free(menu->browser.directory);
        menu->browser.directory = path_init(menu->storage_prefix, "/");
    }

    debugf("N64FlashcartMenu debugging...\n");
}

/**
 * @brief 反初始化菜单系统。
 * 
 * @param menu 指向菜单结构体的指针。
 */
static void menu_deinit (menu_t *menu) {

    labels_db_free();
    gameinfo_free();
    sound_bgm_shutdown();
    sound_deinit();
    
    ui_components_background_free();
    ui_components_file_list_free();
    rspq_wait();  // 在关闭 RSPQ 之前执行延迟回调（例如释放显示列表）

    hdmi_send_game_id(menu->boot_params);

    path_free(menu->load.disk_slots.primary.disk_path);
    path_free(menu->load.rom_path);
    path_free(menu->load.rom_patch_path);
    for (int i = 0; i < menu->browser.entries; i++) {
        free(menu->browser.list[i].name);
    }
    free(menu->browser.list);
    path_free(menu->browser.directory);
    free(menu);

    display_close();

    rspq_wait();
    rdpq_close();
    rspq_close();
    rtc_close();
    timer_close();
    joypad_close();

    flashcart_deinit();
}

/**
 * @brief 包含初始化和显示函数的视图结构体。
 */
typedef const struct {
    menu_mode_t id; /**< 视图 ID */
    void (*init) (menu_t *menu); /**< 初始化函数 */
    void (*show) (menu_t *menu, surface_t *display); /**< 显示函数 */
} view_t;

static view_t menu_views[] = {
    { MENU_MODE_STARTUP, view_startup_init, view_startup_display },
    { MENU_MODE_BROWSER, view_browser_init, view_browser_display },
    { MENU_MODE_FILE_INFO, view_file_info_init, view_file_info_display },
    { MENU_MODE_SYSTEM_INFO, view_system_info_init, view_system_info_display },
    { MENU_MODE_IMAGE_VIEWER, view_image_viewer_init, view_image_viewer_display },
    { MENU_MODE_TEXT_VIEWER, view_text_viewer_init, view_text_viewer_display },
    { MENU_MODE_MUSIC_PLAYER, view_music_player_init, view_music_player_display },
    { MENU_MODE_VIDEO_PLAYER, view_video_player_init, view_video_player_display },
    { MENU_MODE_CREDITS, view_credits_init, view_credits_display },
    { MENU_MODE_SETTINGS_EDITOR, view_settings_init, view_settings_display },
    { MENU_MODE_RTC, view_rtc_init, view_rtc_display },
    { MENU_MODE_CONTROLLER_PAKFS, view_controller_pakfs_init, view_controller_pakfs_display },
    { MENU_MODE_CONTROLLER_PAK_DUMP_INFO, view_controller_pak_dump_info_init, view_controller_pak_dump_info_display },
    { MENU_MODE_CONTROLLER_PAK_DUMP_NOTE_INFO, view_controller_pak_note_dump_info_init, view_controller_pak_note_dump_info_display },
    { MENU_MODE_FLASHCART, view_flashcart_info_init, view_flashcart_info_display },
    { MENU_MODE_LOAD_ROM, view_load_rom_init, view_load_rom_display },
    { MENU_MODE_LOAD_ROM_PATCH, view_load_rom_patch_init, view_load_rom_patch_display },
    { MENU_MODE_LOAD_DISK, view_load_disk_init, view_load_disk_display },
    { MENU_MODE_LOAD_EMULATOR, view_load_emulator_init, view_load_emulator_display },
    { MENU_MODE_ERROR, view_error_init, view_error_display },
    { MENU_MODE_FAULT, view_fault_init, view_fault_display },
    { MENU_MODE_FAVORITE, view_favorite_init, view_favorite_display },
    { MENU_MODE_HISTORY, view_history_init, view_history_display },
    { MENU_MODE_DATEL_CODE_EDITOR, view_datel_code_editor_init, view_datel_code_editor_display },
    { MENU_MODE_EXTRACT_FILE, view_extract_file_init, view_extract_file_display },
    { MENU_MODE_HOTKEYS, view_hotkeys_init, view_hotkeys_display },
    { MENU_MODE_VIRTUAL_PAK, view_virtual_pak_init, view_virtual_pak_display },
};

/**
 * @brief 获取指定菜单模式的视图结构体。
 * 
 * @param id 菜单模式 ID。
 * @return view_t* 指向视图结构体的指针。
 */
static view_t *menu_get_view (menu_mode_t id) {
    for (int i = 0; i < sizeof(menu_views) / sizeof(view_t); i++) {
        if (menu_views[i].id == id) {
            return &menu_views[i];
        }
    }
    return NULL;
}

/**
 * @brief 运行菜单系统。
 * 
 * @param boot_params 指向启动参数结构体的指针。
 */
void menu_run (boot_params_t *boot_params) {
    menu_init(boot_params);

    while (true) {
        surface_t *display = display_try_get();

        if (display != NULL) {
            actions_update(menu);

            view_t *view = menu_get_view(menu->mode);
            if (view && view->show) {
                view->show(menu, display);
            } else {
                rdpq_attach_clear(display, NULL);
                rdpq_detach_wait();
                display_show(display);
            }

            if (menu->mode == MENU_MODE_BOOT) {
                break;
            }

            while (menu->mode != menu->next_mode) {
                bool pak_owned =
                    menu->next_mode == MENU_MODE_BOOT ||
                    menu->next_mode == MENU_MODE_CONTROLLER_PAKFS ||
                    menu->next_mode == MENU_MODE_CONTROLLER_PAK_DUMP_INFO ||
                    menu->next_mode == MENU_MODE_CONTROLLER_PAK_DUMP_NOTE_INFO;
                bool owned_shadow_launch =
                    menu->next_mode == MENU_MODE_BOOT &&
                    menu->load.shadow_cpak_prepared;
                if (pak_owned && !owned_shadow_launch &&
                    shadow_cpak_recovery_pending(menu->storage_prefix)) {
                    menu_show_error(
                        menu,
                        "手柄记忆卡恢复尚未完成\n\n"
                        "请插入原始手柄记忆卡并重启菜单。"
                    );
                    continue;
                }
                menu->mode = menu->next_mode;

                bool audio_player_view =
                    (menu->mode == MENU_MODE_MUSIC_PLAYER) ||
                    (menu->mode == MENU_MODE_VIDEO_PLAYER);
                if (audio_player_view) {
                    sound_bgm_suspend();
                }

                view_t *next_view = menu_get_view(menu->next_mode);
                if (next_view && next_view->init) {
                    next_view->init(menu);
                }

                if (!audio_player_view &&
                    menu->mode != MENU_MODE_BOOT &&
                    menu->mode != MENU_MODE_NONE) {
                    sound_bgm_resume();
                }
            }

            time(&menu->current_time);
        }

        sound_poll();

        png_decoder_poll();
        jpeg_decoder_poll();

        usb_comm_poll(menu);
    }

    menu_deinit(menu);

    while (exception_reset_time() > 0) {
        // 如果按下了复位键，则不做任何事
    }
}
