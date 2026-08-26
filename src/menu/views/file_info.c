/**
 * @file view_file_info.c
 * @brief 文件信息查看界面（全 _T() 多语言版）
 */

#include <sys/stat.h>
#include "../sound.h"
#include "../lang.h"
#include "views.h"

/* =========================
   静态状态
   ========================= */

static struct stat st;
static file_info_t info;

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    /* 手柄记忆卡完整镜像 */
    if (info.pak_file_attributes.is_controller_pak_dump &&
        menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        menu->next_mode =
            MENU_MODE_CONTROLLER_PAK_DUMP_INFO;
    }
    /* 手柄记忆卡存档项镜像 */
    else if (info.pak_file_attributes.is_controller_pak_dump_note &&
             menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        menu->next_mode =
            MENU_MODE_CONTROLLER_PAK_DUMP_NOTE_INFO;
    }
    /* 返回浏览器 */
    else if (menu->actions.back) {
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
    ui_components_layout_draw();

    /* 显示文件详细信息 */
    ui_components_file_info_draw(
        menu->browser.entry->name, &info);

    /* 根据文件类型显示不同操作提示 */
    if (info.pak_file_attributes.is_controller_pak_dump) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            _T(STR_FILE_INFO_ACT_RESTORE_FULL)
        );
    } else if (info.pak_file_attributes.is_controller_pak_dump_note) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            _T(STR_FILE_INFO_ACT_RESTORE_NOTE)
        );
    } else {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n%s",
            _T(STR_FILE_INFO_ACT_EXIT)
        );
    }

    rdpq_detach_show();
}

/* =========================
   视图初始化
   ========================= */

void view_file_info_init(menu_t *menu) {
    path_t *path = path_clone_push(
        menu->browser.directory,
        menu->browser.entry->name);

    if (stat(path_get(path), &st)) {
        menu_show_error(menu,
            (char *)_T(STR_FILE_INFO_ERR_STAT));
        info = (file_info_t){0};
    } else {
        info = (file_info_t){
            .directory = S_ISDIR(st.st_mode),
            .mtime = st.st_mtime,
            .size = st.st_size,
            .fat_file_attributes = {
                .is_read_only = FAT_ATTR_IS_RDO(&st),
                .is_hidden    = FAT_ATTR_IS_HID(&st),
                .is_system    = FAT_ATTR_IS_SYS(&st),
                .is_archive   = FAT_ATTR_IS_ARC(&st)
            },
            .zip_file_attributes = {
                .writeable      = (st.st_mode & S_IWUSR),
                .encrypted      = false,
                .compressed_size = 0,
                .crc32          = 0
            },
            .pak_file_attributes = {
                .is_controller_pak_dump      = false,
                .is_controller_pak_dump_note = false
            }
        };
    }

    path_free(path);
}

/* =========================
   视图显示
   ========================= */

void view_file_info_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}