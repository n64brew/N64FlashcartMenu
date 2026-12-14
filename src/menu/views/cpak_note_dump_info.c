/**
 * @file view_controller_pak_note_dump_info.c
 * @brief 手柄记忆卡 单个存档项恢复界面
 */

#include <stdbool.h>
#include <stdio.h>
#include <libdragon.h>

#include "views.h"
#include "../sound.h"
#include "../fonts.h"
#include "../lang.h"
#include "utils/cpakfs_utils.h"

/* =========================
   全局状态
   ========================= */

/** @brief 手柄记忆卡存档项镜像文件路径 */
static char cpak_note_path[255];

/** @brief 当前选中的控制器端口（0–3） */
static int16_t controller_selected = 0;

/** @brief 错误信息或状态提示 */
static char failure_message_note[255];

/** @brief 是否开始执行存档项恢复 */
static bool start_note_restore = false;

/* =========================
   手柄记忆卡存档项恢复逻辑
   ========================= */

/**
 * @brief 将单个手柄记忆卡存档项恢复到实体控制器
 *
 * @param controller 控制器端口号（0–3）
 * @return true 成功，false 失败
 */
static bool restore_controller_pak_note(int controller) {
    snprintf(failure_message_note,
             sizeof(failure_message_note), " ");

    /* 检查手柄记忆卡是否存在 */
    if (!has_cpak(controller)) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 _T(STR_CPAK_NOTE_DUMP_ERR_NO_CPAK),
                 controller + 1);
        return false;
    }

    char title[256];
    char filename_note[256];
    FILE *fSource = NULL;
    FILE *fDestination = NULL;

    static cpakfs_stats_t cpakfs_stats;

    /* 从路径中提取存档项标题 */
    extract_title_from_absolute_path(
        cpak_note_path, title, sizeof(title));

    /* Always decode: the old code could not create backups for notes with FAT-invalid chars
     * so any usable legacy backup contains only FAT-safe chars and no %XX sequences.
     * A legacy note name that literally contains %XX (e.g. "save%2A") would be decoded
     * incorrectly; that is an accepted limitation without a separate metadata store. */
    char decoded_title[256];
    cpakfs_decode_fat_filename(decoded_title, title, sizeof(decoded_title));


    unmount_all_cpakfs();

    /* 挂载目标手柄记忆卡 */
    if (mount_cpakfs(controller) < 0) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 _T(STR_CPAK_NOTE_DUMP_ERR_MOUNT),
                 controller + 1);
        return false;
    }

    /* 获取剩余空间信息 */
    cpakfs_get_stats(controller, &cpakfs_stats);

    int free_blocks =
        cpakfs_stats.pages.total - cpakfs_stats.pages.used;
    int free_notes =
        cpakfs_stats.notes.total - cpakfs_stats.notes.used;

    /* 检查是否有可用的存档项槽位 */
    if (free_notes <= 0) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 _T(STR_CPAK_NOTE_DUMP_ERR_FULL),
                 controller + 1);
        cpakfs_unmount(controller);
        return false;
    }

    /* 打开源存档项文件 */
    fSource = fopen(cpak_note_path, "rb");
    if (!fSource) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 _T(STR_CPAK_NOTE_DUMP_ERR_OPEN_SOURCE),
                 cpak_note_path);
        cpakfs_unmount(controller);
        return false;
    }

    /* 获取存档项所需的区块数量 */
    int size = get_block_size_from_fs_path(cpak_note_path);
    if (size > free_blocks) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 _T(STR_CPAK_NOTE_DUMP_ERR_NO_SPACE),
                 controller + 1, size, free_blocks);
        fclose(fSource);
        cpakfs_unmount(controller);
        return false;
    }

    /* 构造目标文件路径 */
    snprintf(filename_note, sizeof(filename_note),
             "%s%s", CPAK_MOUNT_ARRAY[controller], title);

    snprintf(filename_note, sizeof(filename_note), "%s%s", CPAK_MOUNT_ARRAY[controller], decoded_title);
    
    //debugf("Dest. filename: %s\n", filename_note);

    //Check if the file already exists, and if so, pick a unique name
    if (file_exists_full(filename_note)) {
        char unique_full[256];

        if (pick_unique_fullname_with_mount(CPAK_MOUNT_ARRAY[controller],
                                            decoded_title,
                                            unique_full, sizeof unique_full,
                                            file_exists_full) == 0)
        {
            snprintf(filename_note, sizeof(filename_note), "%s", unique_full);
            //debugf("File exists, new name picked: %s\n", filename_note);
        } else {
            cpakfs_unmount(controller);
            fclose(fSource);
            snprintf(failure_message_note, sizeof failure_message_note,
                     "Unable to pick a unique destination name for %s", title);
            return false;
        }
    }

    /* 打开目标文件 */
    fDestination = fopen(filename_note, "wb");
    if (!fDestination) {
        fclose(fSource);
        cpakfs_unmount(controller);
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 _T(STR_CPAK_NOTE_DUMP_ERR_CREATE_DEST),
                 filename_note);
        return false;
    }

    /* 显示恢复进度 */
    surface_t *d = display_try_get();
    rdpq_attach(d, NULL);
    ui_components_layout_draw();
    ui_components_loader_draw(
        0.0f, _T(STR_CPAK_NOTE_DUMP_WRITING));
    rdpq_detach_show();

    char buffer[4096];
    size_t bytesRead;

    while ((bytesRead = fread(buffer, 1, sizeof(buffer), fSource)) > 0) {
        size_t bytesWritten = fwrite(buffer, 1, bytesRead, fDestination);
        if (bytesWritten < bytesRead) {
            //debugf("Write error while copying to destination!\n");
            fclose(fSource);
            fclose(fDestination);
            cpakfs_unmount(controller);
            return false;
        }
    }

    fclose(fSource);
    fclose(fDestination);

    cpakfs_unmount(controller);

    snprintf(failure_message_note,
             sizeof(failure_message_note),
             _T(STR_CPAK_NOTE_DUMP_SUCCESS),
             controller + 1);

    return true;
}

/* =========================
   输入处理
   ========================= */

static void process (menu_t *menu) {
    if (menu->actions.go_left) {
        sound_play_effect(SFX_CURSOR);
        controller_selected = ((controller_selected - 1) + 4) % 4;
    } else if (menu->actions.go_right) {
        sound_play_effect(SFX_CURSOR);
        controller_selected = ((controller_selected + 1) + 4) % 4;
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        start_note_restore = true;
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    /* 标题 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s\n",
        _T(STR_CPAK_NOTE_DUMP_TITLE)
    );

    /* 镜像路径 */
    ui_components_main_text_draw(
        STL_GREEN,
        ALIGN_CENTER, VALIGN_TOP,
        "\n"
        "%s\n"
        "\n"
        "\n"
        "\n",
        cpak_note_path
    );

    /* 状态 / 错误信息 */
    ui_components_main_text_draw(
        STL_ORANGE,
        ALIGN_CENTER, VALIGN_TOP,
        "\n"
        "\n"
        "\n"
        "\n"
        "%s\n",
        failure_message_note
    );

    /* 确认对话框 */
    ui_components_messagebox_draw(
        _T(STR_CPAK_NOTE_DUMP_RESTORE_CONFIRM),
        controller_selected + 1
    );

    /* 执行恢复 */
    if (start_note_restore) {
        rdpq_detach_show();
        if (restore_controller_pak_note(controller_selected) && !failure_message_note[0]) {
            menu->next_mode = MENU_MODE_BROWSER;
        } 
        start_note_restore = false;
        return;
        
    }

    rdpq_detach_show();
}

void view_controller_pak_note_dump_info_init (menu_t *menu) {

    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);

    snprintf(cpak_note_path, sizeof(cpak_note_path), "%s", path_get(path));
    start_note_restore = false;
    snprintf(failure_message_note, sizeof(failure_message_note), " ");

    path_free(path);

}

void view_controller_pak_note_dump_info_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
