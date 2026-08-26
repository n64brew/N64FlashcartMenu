/**
 * @file view_extract_file.c
 * @brief ZIP 内文件解压界面
 */

#include <miniz.h>
#include <miniz_zip.h>
#include <sys/utime.h>

#include "../sound.h"
#include "../lang.h"
#include "utils/fs.h"
#include "views.h"

/* =========================
   静态状态
   ========================= */

/** @brief 当前选中文件在 ZIP 中的统计信息 */
static mz_zip_archive_file_stat st;

/* =========================
   ZIP 解压回调（带进度显示）
   ========================= */

static size_t mz_zip_file_write_callback(
    void *pOpaque, mz_uint64 ofs,
    const void *pBuf, size_t n) {

    float progress =
        ofs / (float)st.m_uncomp_size;

    surface_t *d =
        (progress >= 1.0f)
            ? display_get()
            : display_try_get();

    n = fwrite(pBuf, 1, n, (FILE *)pOpaque);

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();
        ui_components_loader_draw(
            progress, _T(STR_EXTRACT_EXTRACTING));
        rdpq_detach_show();
    }

    return n;
}

/* =========================
   执行解压
   ========================= */

static void extract(menu_t *menu) {
    path_t *path = path_clone(menu->browser.directory);
    path_pop(path);
    path_push(path, st.m_filename);

    path_t *dir = path_clone(path);
    path_pop(dir);

    /* 文件已存在 */
    if (file_exists(path_get(path))) {
        menu->browser.select_file = path_clone(path);
        menu_show_error(menu, _T(STR_EXTRACT_ERR_EXISTS));
    }
    /* 创建目录失败 */
    else if (directory_create(path_get(dir))) {
        menu_show_error(menu, _T(STR_EXTRACT_ERR_MKDIR));
    }
    /* 正常解压 */
    else {
        FILE *file = fopen(path_get(path), "wb");
        if (file) {
            struct utimbuf mtime = {
                st.m_time, st.m_time
            };

            if (!mz_zip_reader_extract_to_callback(
                    &menu->browser.zip,
                    st.m_file_index,
                    mz_zip_file_write_callback,
                    file, 0)) {
                menu_show_error(menu, _T(STR_EXTRACT_ERR_EXTRACT));
            }

            fclose(file);
            utime(path_get(path), &mtime);
            menu->browser.select_file = path_clone(path);
            menu->next_mode = MENU_MODE_BROWSER;
        } else {
            menu_show_error(menu, _T(STR_EXTRACT_ERR_CREATE));
        }
    }

    path_free(path);
    path_free(dir);
}

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    /* A 键：解压文件 */
    if (menu->actions.enter &&
        !st.m_is_directory &&
        st.m_is_supported) {

        sound_play_effect(SFX_ENTER);
        menu->load_pending.extract_file = true;
    }
    /* B 键：返回浏览器 */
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

    /* 解压中显示进度条 */
    if (menu->load_pending.extract_file) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
        ui_components_layout_draw();

        zip_file_attributes_t zip_info = {
            true,
            st.m_is_encrypted,
            .compressed_size = st.m_comp_size,
            .crc32 = st.m_crc32
        };

        file_info_t info = {
            st.m_is_directory,
            st.m_time,
            st.m_uncomp_size,
            {0},
            zip_info,
            {0}
        };

        ui_components_file_info_draw(
            st.m_filename, &info);

        /* 显示 ZIP 内文件注释 */
        if (st.m_comment_size > 0) {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT, VALIGN_BOTTOM,
                _T(STR_EXTRACT_COMMENT),
                st.m_comment
            );
        }

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            st.m_is_supported
                ? _T(STR_EXTRACT_ACT_EXTRACT)
                : _T(STR_EXTRACT_ACT_EXIT)
        );
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_extract_file_init(menu_t *menu) {
    if (!mz_zip_reader_file_stat(
            &menu->browser.zip,
            menu->browser.entry->index,
            &st)) {
        menu_show_error(menu, _T(STR_EXTRACT_ERR_STAT));
    }
}

void view_extract_file_display(
    menu_t *menu, surface_t *display) {

    process(menu);
    draw(menu, display);

    if (menu->load_pending.extract_file) {
        menu->load_pending.extract_file = false;
        extract(menu);
    }
}