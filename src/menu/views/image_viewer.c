/**
 * @file view_image_viewer.c
 * @brief PNG 图片查看器界面
 */

#include <stdlib.h>
#include <math.h>
#include <libdragon.h>
#include "../sound.h"
#include "../lang.h"

#include "../png_decoder.h"
#include "views.h"

/* =========================
   静态状态
   ========================= */

/** @brief 是否显示确认提示框 */
static bool show_message = false;

/** @brief 是否正在加载图片 */
static bool image_loading = false;

/** @brief 是否将图片设为背景 */
static bool image_set_as_background = false;

/** @brief 解码后的图片表面 */
static surface_t *image = NULL;

/* =========================
   错误处理
   ========================= */

/** @brief 将 PNG 解码错误码转换为可读字符串 */
static char *convert_error_message(png_err_t err) {
    switch (err) {
        case PNG_ERR_INT:
            return _T(STR_IMAGE_ERR_INTERNAL);
        case PNG_ERR_BUSY:
            return _T(STR_IMAGE_ERR_BUSY);
        case PNG_ERR_OUT_OF_MEM:
            return _T(STR_IMAGE_ERR_OOM);
        case PNG_ERR_NO_FILE:
            return _T(STR_IMAGE_ERR_NO_FILE);
        case PNG_ERR_BAD_FILE:
            return _T(STR_IMAGE_ERR_BAD_FILE);
        default:
            return _T(STR_IMAGE_ERR_UNKNOWN);
    }
}

/* =========================
   PNG 解码回调
   ========================= */

static void image_callback(
    png_err_t err,
    surface_t *decoded_image,
    void *callback_data) {

    menu_t *menu = (menu_t *)callback_data;

    image_loading = false;
    if (image) {                    // SC64SS: the previous picture stayed up through the decode
        surface_free(image);
        free(image);
    }
    image = decoded_image;

    if (err != PNG_OK) {
        // Restore background before handing off to error view — deinit may not run
        ui_components_background_reload();
        menu_show_error(menu, convert_error_message(err));
    }
}

// SC64SS: the decode of the browser's current entry (the view's init, and a move to a neighbour)
static void image_start (menu_t *menu) {
    show_message = false;
    image_loading = true;
    int max_w = display_get_width();
    int max_h = display_get_height();

    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);

    png_err_t err = png_decoder_start(path_get(path), max_w, max_h, image_callback, menu);
    if (err != PNG_OK) {
        image_loading = false;
        ui_components_background_reload();
        menu_show_error(menu, convert_error_message(err));
    }

    path_free(path);
}

// SC64SS: the next image in the folder in one direction (-1 back, +1 on), or -1 when there is none
static int image_neighbour (menu_t *menu, int dir) {
    for (int i = menu->browser.selected + dir; (i >= 0) && (i < menu->browser.entries); i += dir) {
        if (menu->browser.list[i].type == ENTRY_TYPE_IMAGE) {
            return i;
        }
    }
    return -1;
}

// SC64SS: L, R, C-Left, C-Right and the D-pad move to the previous or next image in the folder
static void image_move (menu_t *menu, int dir) {
    int i = image_neighbour(menu, dir);
    if (i < 0) {
        sound_play_effect(SFX_ERROR);
        return;
    }
    if (image_loading) {
        png_decoder_abort();
        image_loading = false;
    }
    menu->browser.selected = i;
    menu->browser.entry = &menu->browser.list[i];
    sound_play_effect(SFX_CURSOR);
    image_start(menu);
}

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    /* B 键：退出或关闭提示 */
    if (menu->actions.back) {
        if (show_message) {
            show_message = false;
        } else {
            menu->next_mode = MENU_MODE_BROWSER;
        }
        sound_play_effect(SFX_EXIT);

    /* A 键：确认或设置背景 */
    } else if (menu->actions.enter && image) {
        if (show_message) {
            show_message = false;
            image_set_as_background = true;
            menu->next_mode = MENU_MODE_BROWSER;
        } else {
            show_message = true;
        }
        sound_play_effect(SFX_ENTER);
    } else if (!show_message && (menu->actions.go_left || menu->actions.lz_context)) {
        image_move(menu, -1);
    } else if (!show_message && (menu->actions.go_right || menu->actions.options)) {
        image_move(menu, 1);
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    /* 图片尚未解码完成 */
    if (!image) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();
        ui_components_loader_draw(
            png_decoder_get_progress(),
            _T(STR_IMAGE_LOADING)
        );

    /* 图片已解码完成 */
    } else {
        rdpq_attach_clear(d, NULL);

        /* Scale image to fit screen, preserving aspect ratio */
        float scale_x = (float)d->width / image->width;
        float scale_y = (float)d->height / image->height;
        float scale = (scale_x < scale_y) ? scale_x : scale_y;
        int disp_w = (int)(image->width * scale);
        int disp_h = (int)(image->height * scale);
        int x = (d->width - disp_w) / 2;
        int y = (d->height - disp_h) / 2;

        rdpq_set_mode_standard();
        rdpq_mode_filter(FILTER_BILINEAR);
        rdpq_mode_combiner(RDPQ_COMBINER_TEX);
        rdpq_tex_blit(image, x, y, &(rdpq_blitparms_t) {
            .scale_x = scale,
            .scale_y = scale,
            .filtering = true,
        });

        /* 确认是否设为背景 */
        if (show_message) {
            ui_components_messagebox_draw(
                _T(STR_IMAGE_SET_BG_CONFIRM),
                menu->browser.entry->name
            );

        /* 正在应用为背景 */
        } else if (image_set_as_background) {
            ui_components_messagebox_draw(
                _T(STR_IMAGE_SET_BG_PREPARING)
            );
        }
    }

    rdpq_detach_show();
}

/* =========================
   资源清理
   ========================= */

static void deinit(menu_t *menu) {
    /* 中止正在进行的 PNG 解码 */
    if (image_loading) {
        png_decoder_abort();
    }

    /* 释放图片资源 */
    if (image) {
        if (image_set_as_background) {
            ui_components_background_replace_image(image);
        } else {
            surface_free(image);
            free(image);
            // Restore the background that was freed at init to give the decoder more memory
            ui_components_background_reload();
        }
    } else {
        // Decode failed or was aborted — still restore the background
        ui_components_background_reload();
    }
    image = NULL;
}

/* =========================
   视图生命周期
   ========================= */

void view_image_viewer_init (menu_t *menu) {
    image_set_as_background = false;
    // Free the background image temporarily so the PNG decoder has its full memory budget;
    // ui_components_background_reload() restores it unless a new one is set
    ui_components_background_image_free_only();
    image_start(menu);
}

void view_image_viewer_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->next_mode != MENU_MODE_IMAGE_VIEWER) {
        deinit(menu);
    }
}
