/**
 * @file view_load_disk.c
 * @brief 64DD 磁盘加载界面
 */

#include <stdlib.h>
#include <string.h>
#include "../cart_load.h"
#include "../disk_info.h"
#include "../gameinfo.h"
#include "boot/boot.h"
#include "../sound.h"
#include "views.h"
#include "../bookkeeping.h"

/* =========================
   常量定义
   ========================= */

/** @brief 最大换盘槽位数量（不含主盘） */
#define DISK_SLOTS_MAX 3

/* =========================
   静态状态
   ========================= */

/** @brief 封面图资源 */
static component_boxart_t *boxart;

/** @brief 当前磁盘文件名（不含路径） */
static char *disk_filename;

/** @brief 扫描到的换盘数量 */
static uint16_t swap_disk_count = 0;

/* =========================
   错误转换
   ========================= */

/** @brief 磁盘错误信息 */
static char *convert_disk_error_message(disk_err_t err) {
    switch (err) {
        case DISK_ERR_IO:
            return "加载 64DD 磁盘信息时发生 I/O 错误";
        case DISK_ERR_NO_FILE:
            return "无法打开 64DD 磁盘文件";
        case DISK_ERR_INVALID:
            return "无效的 64DD 磁盘文件";
        default:
            return "未知的磁盘加载错误";
    }
}

/** @brief ROM 错误信息 */
static char *convert_rom_error_message(rom_err_t err) {
    switch (err) {
        case ROM_ERR_LOAD_IO:
            return "加载 ROM 信息或配置时发生 I/O 错误";
        case ROM_ERR_SAVE_IO:
            return "保存 ROM 配置时发生 I/O 错误";
        case ROM_ERR_NO_FILE:
            return "无法打开 ROM 文件";
        default:
            return "未知的 ROM 加载错误";
    }
}

/** @brief 磁盘区域格式化 */
static char *format_disk_region(disk_region_t region) {
    switch (region) {
        case DISK_REGION_DEVELOPMENT:
            return "开发版";
        case DISK_REGION_JAPANESE:
            return "日本";
        case DISK_REGION_USA:
            return "美国";
        default:
            return "未知";
    }
}

/* =========================
   上下文菜单动作
   ========================= */

static void add_favorite(menu_t *menu, void *arg) {
    bookkeeping_favorite_add(
        &menu->bookkeeping,
        menu->load.disk_slots.primary.disk_path,
        menu->load.rom_path,
        BOOKKEEPING_TYPE_DISK
    );
}

/* =========================
   上下文菜单定义
   ========================= */

static component_context_menu_t options_context_menu = {
    .list = {
        { "添加到收藏夹", add_favorite },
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

    /* A 键：加载磁盘 */
    if (menu->actions.enter) {
        menu->load_pending.disk_file = true;
        menu->load.combined_disk_rom = false;

    /* L / Z：与 ROM 一起加载 */
    } else if (menu->actions.lz_context &&
               menu->load.rom_path) {
        menu->load_pending.disk_file = true;
        menu->load.combined_disk_rom = true;
        sound_play_effect(SFX_SETTING);

    /* B 键：返回 */
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;

    /* R 键：选项 */
    } else if (menu->actions.options) {
        ui_components_context_menu_show(
            &options_context_menu);
        sound_play_effect(SFX_SETTING);
    }
}

/* =========================
   换盘扫描
   ========================= */

static void scan_for_swap_disks(menu_t *menu) {
    uint16_t result;
    dir_t info;

    /* 重置换盘计数 */
    swap_disk_count = 0;

    for (uint16_t i = 0; i < DISK_SLOTS_MAX; i++) {
        if (menu->load.disk_slots.swap_slot[i].disk_path) {
            path_free(
                menu->load.disk_slots.swap_slot[i].disk_path);
            menu->load.disk_slots.swap_slot[i].disk_path =
                NULL;
        }
    }

    /* 获取主盘所在目录 */
    path_t *dir_path = path_clone(
        menu->load.disk_slots.primary.disk_path);
    path_pop(dir_path);

    result = dir_findfirst(path_get(dir_path), &info);

    while (result == 0) {
        if (swap_disk_count >= DISK_SLOTS_MAX) {
            break;
        }

        /* 跳过目录 */
        if (info.d_type == DT_DIR) {
            result = dir_findnext(
                path_get(dir_path), &info);
            continue;
        }

        /* 检查 .ndd 扩展名 */
        size_t name_len = strlen(info.d_name);
        if (name_len < 4 ||
            strcasecmp(info.d_name + name_len - 4,
                       ".ndd") != 0) {
            result = dir_findnext(
                path_get(dir_path), &info);
            continue;
        }

        /* 跳过主盘自身 */
        if (strcmp(
                info.d_name,
                path_last_get(
                    menu->load.disk_slots.primary.disk_path)) == 0) {
            result = dir_findnext(
                path_get(dir_path), &info);
            continue;
        }

        /* 构造候选路径 */
        path_t *candidate_path =
            path_clone_push(dir_path, info.d_name);

        /* 验证是否为合法磁盘 */
        disk_err_t err = disk_info_load(
            candidate_path,
            &menu->load.disk_slots.swap_slot[swap_disk_count]
                 .disk_info);

        if (err == DISK_OK) {
            menu->load.disk_slots.swap_slot[swap_disk_count]
                .disk_path = candidate_path;
            swap_disk_count++;
        } else {
            path_free(candidate_path);
        }

        result = dir_findnext(path_get(dir_path), &info);
    }

    path_free(dir_path);
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    if (menu->load_pending.disk_file) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
        ui_components_layout_draw();

        const gameinfo_t *database_info = gameinfo_find(
            menu->load.disk_slots.primary.disk_info.id, NULL);
        const char *developers = database_info && database_info->developers &&
            database_info->developers[0] ? database_info->developers : "未知";
        const char *publishers = database_info && database_info->publishers &&
            database_info->publishers[0] ? database_info->publishers : "未知";
        const char *release = database_info && database_info->release &&
            database_info->release[0] ? database_info->release : "未知";
        const char *genre = database_info && database_info->genre &&
            database_info->genre[0] ? database_info->genre : "未知";
        char players[16];
        if (database_info && database_info->players > 0) {
            snprintf(players, sizeof(players), "%d", database_info->players);
        } else {
            snprintf(players, sizeof(players), "未知");
        }

        /* 标题 */
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "64DD 磁盘信息\n%s",
            disk_filename
        );

        /* 描述（无描述时的占位文字） */
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\t开发商：%.32s\n\t发行商：%.32s\n\t发行日期：%.10s\n\t玩家数：%s\n\t类型：%.24s\n",
            developers,
            publishers,
            release,
            players,
            genre
        );

        /* 关联 ROM 信息 */
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n\n\n\n\n%s%s\n",
            menu->load.rom_path
                ? "使用 Game Pak：\t"
                : "",
            menu->load.rom_path
                ? path_last_get(menu->load.rom_path)
                : ""
        );

        /* 磁盘信息 */
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n\n\n\n\n\n%s%s\n",
            format_disk_region(
                menu->load.disk_slots.primary.disk_info.region),
            menu->load.disk_slots.primary.disk_info.id,
            menu->load.disk_slots.primary.disk_info.version,
            menu->load.disk_slots.primary.disk_info.disk_type,
            swap_disk_count
        );

        /* 换盘槽位 */
        if (swap_disk_count > 0) {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT, VALIGN_TOP,
                "\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\t\t1：%s\n\t\t2：%s\n\t\t3：%s\n",
                swap_disk_count > 0
                    ? path_last_get(
                          menu->load.disk_slots.swap_slot[0]
                              .disk_path)
                    : "空",
                swap_disk_count > 1
                    ? path_last_get(
                          menu->load.disk_slots.swap_slot[1]
                              .disk_path)
                    : "空",
                swap_disk_count > 2
                    ? path_last_get(
                          menu->load.disk_slots.swap_slot[2]
                              .disk_path)
                    : "空"
            );
        }

        /* 操作栏 */
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            "A：加载并运行 64DD 磁盘\nB：退出\n"
        );

        if (menu->load.rom_path) {
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT, VALIGN_TOP,
                "%s",
                "L｜Z：与 ROM 一起加载\n  R：选项\n"
            );
        } else {
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT, VALIGN_TOP,
                "%s",
                "\nR：选项\n"
            );
        }

        if (boxart != NULL) {
            ui_components_boxart_draw(boxart, -1, -1);
        }

        ui_components_context_menu_draw(
            &options_context_menu);
    }

    rdpq_detach_show();
}

/* =========================
   进度回调
   ========================= */

static void draw_progress(float progress) {
    surface_t *d =
        (progress >= 1.0f) ? display_get() : display_try_get();

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();
        ui_components_loader_draw(
            progress, "正在加载 64DD 磁盘...");
        rdpq_detach_show();
    }
}

/* =========================
   执行加载
   ========================= */

static void load(menu_t *menu) {
    cart_load_err_t err;

    /* 与 ROM 组合加载 */
    if (menu->load.rom_path &&
        menu->load.combined_disk_rom) {

        err = cart_load_n64_rom_and_save(menu, draw_progress, NULL, NULL);
        if (err != CART_LOAD_OK) {
            menu_show_error(
                menu,
                cart_load_convert_error_message(err));
            return;
        }
    }

    /* 加载 64DD IPL 与磁盘 */
    err = cart_load_64dd_ipl_and_disks(menu, draw_progress);
    if (err != CART_LOAD_OK) {
        menu_show_error(
            menu,
            cart_load_convert_error_message(err));
        return;
    }

    /* 记录历史 */
    bookkeeping_history_add(
        &menu->bookkeeping,
        menu->load.disk_slots.primary.disk_path,
        menu->load.rom_path,
        BOOKKEEPING_TYPE_DISK);

    menu->next_mode = MENU_MODE_BOOT;

    if (menu->load.combined_disk_rom) {
        menu->boot_params->device_type =
            BOOT_DEVICE_TYPE_ROM;
        menu->boot_params->detect_cic_seed =
            rom_info_get_cic_seed(
                &menu->load.rom_info,
                &menu->boot_params->cic_seed);

        switch (rom_info_get_tv_type(
                    &menu->load.rom_info)) {
            case ROM_TV_TYPE_PAL:
                menu->boot_params->tv_type =
                    BOOT_TV_TYPE_PAL;
                break;
            case ROM_TV_TYPE_NTSC:
                menu->boot_params->tv_type =
                    BOOT_TV_TYPE_NTSC;
                break;
            case ROM_TV_TYPE_MPAL:
                menu->boot_params->tv_type =
                    BOOT_TV_TYPE_MPAL;
                break;
            default:
                menu->boot_params->tv_type =
                    BOOT_TV_TYPE_PASSTHROUGH;
                break;
        }

        menu->boot_params->cheat_list = NULL;
        menu->boot_params->clear_rdram = false;
    } else {
        menu->boot_params->device_type = BOOT_DEVICE_TYPE_64DD;
        menu->boot_params->tv_type = BOOT_TV_TYPE_NTSC;
        menu->boot_params->detect_cic_seed = true;
        menu->boot_params->cheat_list = NULL;
        menu->boot_params->clear_rdram = false;
    }
}

/* =========================
   资源清理
   ========================= */

static void deinit(void) {
    ui_components_boxart_free(boxart);
}

/* =========================
   ROM 加载辅助
   ========================= */

static bool load_rom(menu_t *menu, path_t *rom_path) {
    if (path_has_value(rom_path)) {
        if (menu->load.rom_path) {
            path_free(menu->load.rom_path);
            menu->load.rom_path = NULL;
        }

        menu->load.rom_path = path_clone(rom_path);

        rom_err_t err = rom_config_load(
            rom_path, &menu->load.rom_info);
        if (err != ROM_OK) {
            path_free(menu->load.rom_path);
            menu->load.rom_path = NULL;
            menu_show_error(
                menu,
                convert_rom_error_message(err));
            return false;
        }
    }
    return true;
}

/* =========================
   视图初始化
   ========================= */

void view_load_disk_init(menu_t *menu) {
    if (menu->load.disk_slots.primary.disk_path) {
        path_free(menu->load.disk_slots.primary.disk_path);
        menu->load.disk_slots.primary.disk_path = NULL;
    }

    menu->load_pending.disk_file = false;

    /* 从历史 / 收藏夹加载 */
    if (menu->load.load_history_id != -1 ||
        menu->load.load_favorite_id != -1) {

        bookkeeping_item_t *items;
        int16_t item_id = -1;
        uint16_t max_count = 0;

        if (menu->load.load_history_id != -1) {
            item_id = menu->load.load_history_id;
            items = menu->bookkeeping.history_items;
            max_count = HISTORY_COUNT;
        } else {
            item_id = menu->load.load_favorite_id;
            items = menu->bookkeeping.favorite_items;
            max_count = FAVORITES_COUNT;
        }

        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;

        if (item_id < 0 || item_id >= max_count) {
            menu_show_error(menu, "无效的选中索引");
            return;
        }

        if (items[item_id].bookkeeping_type ==
                BOOKKEEPING_TYPE_EMPTY ||
            !path_has_value(
                items[item_id].primary_path)) {
            menu_show_error(menu, "选中项为空或没有磁盘路径");
            return;
        }

        menu->load.disk_slots.primary.disk_path =
            path_clone(items[item_id].primary_path);

        if (!load_rom(menu, items[item_id].secondary_path)) {
            return;
        }

    /* 从浏览器加载 */
    } else {
        menu->load.disk_slots.primary.disk_path =
            path_clone_push(
                menu->browser.directory,
                menu->browser.entry->name);
    }

    disk_filename = path_last_get(menu->load.disk_slots.primary.disk_path);
    disk_err_t err = disk_info_load(menu->load.disk_slots.primary.disk_path, &menu->load.disk_slots.primary.disk_info);
    if (err != DISK_OK) {
        menu_show_error(menu, convert_disk_error_message(err));
        return;
    }

    // Scan for swap disks in the same directory
    scan_for_swap_disks(menu);

    ui_components_context_menu_init(&options_context_menu);
    boxart = ui_components_boxart_init(menu->storage_prefix, menu->load.disk_slots.primary.disk_info.id, NULL, IMAGE_BOXART_FRONT);
}

void view_load_disk_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->load_pending.disk_file) {
        menu->load_pending.disk_file = false;
        load(menu);
    }

    if (menu->next_mode != MENU_MODE_LOAD_DISK) {
        deinit();
    }
}
