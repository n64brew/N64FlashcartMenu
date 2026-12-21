/**
 * @file menu_state.h
 * @brief 菜单状态
 * @ingroup menu 
 */

#ifndef MENU_STRUCT_H__
#define MENU_STRUCT_H__


#include <miniz.h>
#include <miniz_zip.h>
#include <time.h>

#include "boot/boot.h"
#include "disk_info.h"
#include "flashcart/flashcart.h"
#include "path.h"
#include "rom_info.h"
#include "settings.h"
#include "bookkeeping.h"


/** @brief 菜单模式枚举 */
typedef enum {
    MENU_MODE_NONE,
    MENU_MODE_STARTUP,
    MENU_MODE_BROWSER,
    MENU_MODE_FILE_INFO,
    MENU_MODE_SYSTEM_INFO,
    MENU_MODE_IMAGE_VIEWER,
    MENU_MODE_TEXT_VIEWER,
    MENU_MODE_MUSIC_PLAYER,
    MENU_MODE_VIDEO_PLAYER,
    MENU_MODE_CREDITS,
    MENU_MODE_SETTINGS_EDITOR,
    MENU_MODE_RTC,
    MENU_MODE_CONTROLLER_PAKFS,
    MENU_MODE_CONTROLLER_PAK_DUMP_INFO,
    MENU_MODE_CONTROLLER_PAK_DUMP_NOTE_INFO,
    MENU_MODE_FLASHCART,
    MENU_MODE_LOAD_ROM,
    MENU_MODE_LOAD_ROM_PATCH,
    MENU_MODE_LOAD_DISK,
    MENU_MODE_LOAD_EMULATOR,
    MENU_MODE_ERROR,
    MENU_MODE_FAULT,
    MENU_MODE_BOOT,
    MENU_MODE_FAVORITE,
    MENU_MODE_HISTORY,
    MENU_MODE_DATEL_CODE_EDITOR,
    MENU_MODE_EXTRACT_FILE,
    MENU_MODE_HOTKEYS,          /**< SC64SS：存档状态热键 */
    MENU_MODE_VIRTUAL_PAK,      /**< SC64SS：虚拟控制器包，以及与真实控制器包之间的复制 */
} menu_mode_t;

/** @brief 文件条目类型枚举 */
typedef enum {
    ENTRY_TYPE_DIR,
    ENTRY_TYPE_DISK,
    ENTRY_TYPE_EMULATOR,  
    ENTRY_TYPE_IMAGE,
    ENTRY_TYPE_MUSIC,
    ENTRY_TYPE_VIDEO,
    ENTRY_TYPE_OTHER,
    ENTRY_TYPE_ROM,
    ENTRY_TYPE_ROM_CHEAT,
    ENTRY_TYPE_ROM_PATCH,
    ENTRY_TYPE_SAVE,
    ENTRY_TYPE_TEXT,
    ENTRY_TYPE_ARCHIVE,
    ENTRY_TYPE_ARCHIVED,
    ENTRY_TYPE_ROM_META
} entry_type_t;

/** @brief 文件条目结构体 */
typedef struct {
    char *name;
    entry_type_t type;
    int64_t size;
    int32_t index;
} entry_t;

typedef struct {
    path_t *disk_path;
    disk_info_t disk_info;
} disk_slot_entry_t;

/** @brief 用于多磁盘 64DD 游戏的磁盘槽结构体。 */
typedef struct {
    disk_slot_entry_t primary; // 主磁盘槽
    disk_slot_entry_t swap_slot[3]; // 3 个交换槽
} disk_slot_t;

/** @brief 菜单结构体 */
typedef struct {
    menu_mode_t mode;
    menu_mode_t next_mode;

    const char *storage_prefix;
    settings_t settings;
    bookkeeping_t bookkeeping;
    boot_params_t *boot_params;

    char *error_message;
    flashcart_err_t flashcart_err;

    time_t current_time;

    struct {
        bool go_up;
        bool go_down;
        bool go_left;
        bool go_right;
        bool go_fast;

        bool enter;
        bool back;
        bool options;
        bool settings;
        bool lz_context;
    } actions;

    struct {
        bool valid;
        bool reload;
        bool archive;
        mz_zip_archive zip;
        path_t *directory;
        entry_t *list;
        int32_t list_capacity;
        int32_t entries;
        entry_t *entry;
        int32_t selected;
        path_t* select_file;
    } browser;

    struct {
        path_t *rom_path;
        rom_info_t rom_info;
        disk_slot_t disk_slots;
        int32_t load_history_id;
        int32_t load_favorite_id;
        bool combined_disk_rom;
        bool shadow_cpak_prepared;
        path_t *rom_patch_path;
        bool rom_patch_selecting_rom;
        bool rom_patch_rom_selected;
    } load;

    struct {
        bool rom_file;
        bool disk_file;
        bool emulator_file;
        bool extract_file;
    } load_pending;

    struct {
        /** @brief 关闭文本查看器时要切换到的模式（返回）。 */
        menu_mode_t return_mode;
        /** @brief 可选：预加载要显示的内容，而非从浏览器读取文件。
         * 设置后，所有权转移给文本查看器，查看器关闭时
         * 释放。留为 NULL 则像以前一样显示当前选中的
         * 浏览器文件。 */
        char *content;
    } text_viewer;

    struct {
        menu_mode_t return_mode;
        path_t *standalone_path;
    } datel_editor;

    bool hotkeys_for_rom;       /**< SC64SS：热键视图编辑已加载 ROM 自己的（否则为菜单的） */
    bool exit_start;            /**< SC64SS：此次启动是由程序（退出到菜单、挂起）请求的，而非复位按钮 */
    bool reset_start;           /**< SC64SS：程序在此次启动前检测到复位按钮被按下 */
    struct {
        int64_t check_code;     /**< SC64SS：虚拟控制器包视图为其打开的游戏的 pak（0：所有 pak 的列表） */
        bool from_rom;          /**< SC64SS：从游戏选项中打开，因此返回会回到那里 */
    } vpak_view;
} menu_t;


#endif
