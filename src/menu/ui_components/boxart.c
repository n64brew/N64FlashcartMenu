/**
 * @file boxart.c
 * @brief Implementation of the boxart UI component.
 * @ingroup ui_components
 */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "../ui_components.h"
#include "../path.h"
#include "../png_decoder.h"
#include "../rom_info.h"
#include "constants.h"
#include "utils/fs.h"

#define OLD_BOXART_DIRECTORY       "menu/boxart"

/**
 * @brief PNG decoder callback for boxart image loading.
 *
 * Sets the loading flag to false and assigns the decoded image to the boxart component.
 *
 * @param err PNG decoder error code.
 * @param decoded_image Pointer to the decoded image surface.
 * @param callback_data Pointer to the boxart component (component_boxart_t *).
 */
static void png_decoder_callback(png_err_t err, surface_t *decoded_image, void *callback_data) {
    component_boxart_t *b = (component_boxart_t *)(callback_data);
    if (err == PNG_OK && decoded_image) {
        b->image = decoded_image;
        free(b->fallback_image_path);
        b->fallback_image_path = NULL;
        b->state = BOXART_STATE_COMPLETED;
    } else {
        if (decoded_image) {
            surface_free(decoded_image);
            free(decoded_image);
        }
        b->image = NULL;
        b->state = (err == PNG_ERR_ABORTED) ? BOXART_STATE_ABORTED : BOXART_STATE_FAILED;
    }
}

static component_boxart_t *ui_components_boxart_init_png_path(char *image_path) {
    if (!image_path || !file_exists(image_path)) {
        return NULL;
    }

    component_boxart_t *b = calloc(1, sizeof(*b));
    if (!b) {
        return NULL;
    }
    b->state = BOXART_STATE_LOADING;
    if (png_decoder_start(image_path, BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX,
                          png_decoder_callback, b) != PNG_OK) {
        free(b);
        return NULL;
    }
    return b;
}

static path_t *ui_components_boxart_art_image_path(
    const char *storage_prefix,
    const char *game_code,
    const char *rom_title,
    file_image_type_t current_image_view) {
    path_t *path = rom_info_resolve_art_directory(
        storage_prefix, ROM_ART_BASE_DIRECTORY, game_code, rom_title, NULL);
    if (!path) return NULL;

    bool is_homebrew = game_code && game_code[1] == 'E' && game_code[2] == 'D';
    if (!is_homebrew && !directory_exists(path_get(path))) {
        path_free(path);
        path = rom_info_resolve_art_directory(
            storage_prefix, OLD_BOXART_DIRECTORY, game_code, rom_title, NULL);
        if (!path) return NULL;
    }

    switch (current_image_view) {
        case IMAGE_GAMEPAK_FRONT: path_push(path, "gamepak_front.png"); break;
        case IMAGE_GAMEPAK_BACK: path_push(path, "gamepak_back.png"); break;
        case IMAGE_BOXART_BACK: path_push(path, "boxart_back.png"); break;
        case IMAGE_BOXART_LEFT: path_push(path, "boxart_left.png"); break;
        case IMAGE_BOXART_RIGHT: path_push(path, "boxart_right.png"); break;
        case IMAGE_BOXART_BOTTOM: path_push(path, "boxart_bottom.png"); break;
        case IMAGE_BOXART_TOP: path_push(path, "boxart_top.png"); break;
        default: path_push(path, "boxart_front.png"); break;
    }

    if (!file_exists(path_get(path))) {
        path_free(path);
        return NULL;
    }
    return path;
}

/**
 * @brief Initialize and load the boxart component for a game.
 *
 * Attempts to locate and load the appropriate boxart image for the given game code and ROM title.
 *
 * @param storage_prefix The storage prefix (e.g., SD card root).
 * @param game_code The 4-character game code.
 * @param rom_title Title of the ROM (may be NULL). If used, it is sanitized for filesystem safety.
 * @param current_image_view The current image view type (front, back, etc.).
 * @return Pointer to the initialized boxart component, or NULL on failure.
 */
component_boxart_t *ui_components_boxart_init(const char *storage_prefix, const char *game_code, const char *rom_title, file_image_type_t current_image_view) {
    path_t *path = ui_components_boxart_art_image_path(
        storage_prefix, game_code, rom_title, current_image_view);
    if (!path) return NULL;

    debugf("Boxart: Using path %s\n", path_get(path));
    component_boxart_t *boxart = ui_components_boxart_init_png_path(path_get(path));
    path_free(path);
    return boxart;
}

component_boxart_t *ui_components_boxart_init_local_for_rom_path(const char *rom_path) {
    if (!rom_path || !*rom_path) return NULL;
    path_t *source = path_create(rom_path);
    if (!source) return NULL;
    char *filename = strdup(path_last_get(source));
    path_t *candidate = path_clone(source);
    if (!filename || !candidate) {
        free(filename);
        path_free(candidate);
        path_free(source);
        return NULL;
    }
    path_pop(candidate);
    path_push(candidate, (char *)"boxart");
    path_push(candidate, filename);
    path_ext_replace(candidate, (char *)"png");
    component_boxart_t *b = ui_components_boxart_init_png_path(path_get(candidate));
    free(filename);
    path_free(candidate);
    path_free(source);
    if (b && b->state == BOXART_STATE_FAILED) {
        ui_components_boxart_free(b);
        return NULL;
    }
    return b;
}

component_boxart_t *ui_components_boxart_init_for_rom_path(
    const char *rom_path, const char *storage_prefix, const char *game_code,
    const char *rom_title, file_image_type_t current_image_view, bool preview_enabled) {
    if (preview_enabled && rom_path && *rom_path &&
        current_image_view == IMAGE_BOXART_FRONT) {
        component_boxart_t *b = ui_components_boxart_init_local_for_rom_path(rom_path);
        if (b) {
            path_t *fallback = ui_components_boxart_art_image_path(
                storage_prefix, game_code, rom_title, current_image_view);
            if (fallback) {
                b->fallback_image_path = strdup(path_get(fallback));
                path_free(fallback);
            }
            return b;
        }
    }

    return ui_components_boxart_init(storage_prefix, game_code, rom_title, current_image_view);
}

/**
 * @brief Free the boxart component and its resources.
 *
 * @param b Pointer to the boxart component.
 */
void ui_components_boxart_free(component_boxart_t *b) {
    if (b) {
        if (b->state == BOXART_STATE_LOADING) {
            png_decoder_abort();
        }
        if (b->image) {
            // Wait for any queued RDP draw commands referencing this surface (e.g. from
            // ui_components_boxart_draw()) to finish before freeing it, since the pending
            // double-buffering swap can free the previously-displayed image.
            rspq_wait();
            surface_free(b->image);
            free(b->image);
        }
        free(b->fallback_image_path);
        free(b);
    }
}

/**
 * @brief Draw the boxart image or a loading placeholder.
 *
 * Draws the loaded boxart image at the appropriate position, or a placeholder if not loaded.
 *
 * @param b Pointer to the boxart component.
 */
void ui_components_boxart_draw(component_boxart_t *b, int opt_x, int opt_y) {
    if (b && b->state == BOXART_STATE_FAILED && b->fallback_image_path) {
        char *fallback_path = b->fallback_image_path;
        png_err_t err = png_decoder_start(
            fallback_path, BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX,
            png_decoder_callback, b);
        if (err == PNG_OK) {
            b->fallback_image_path = NULL;
            b->state = BOXART_STATE_LOADING;
            free(fallback_path);
        } else if (err != PNG_ERR_BUSY) {
            b->fallback_image_path = NULL;
            b->state = BOXART_STATE_FAILED;
            free(fallback_path);
        }
    }
    int box_x = opt_x < 0 ? BOXART_X : opt_x;
    int box_y = opt_y < 0 ? BOXART_Y : opt_y;
    if (b && b->image && b->image->width <= BOXART_WIDTH_MAX && b->image->height <= BOXART_HEIGHT_MAX) {
        if (opt_x < 0 && opt_y < 0) {
            if (b->image->height == BOXART_HEIGHT_MAX) {
                box_x = BOXART_X_JP;
                box_y = BOXART_Y_JP;
            } else if (b->image->width == BOXART_WIDTH_DD && b->image->height == BOXART_HEIGHT_DD) {
                box_x = BOXART_X_DD;
                box_y = BOXART_Y_DD;
            }
        }
        rdpq_mode_push();
            rdpq_set_mode_copy(true);
            rdpq_tex_blit(b->image, box_x, box_y, NULL);
        rdpq_mode_pop();
    }
}

void ui_components_boxart_draw_bottom_center(surface_t *img, int center_x, int opt_y) {
    if (!img || img->width == 0 || img->height == 0) {
        return;
    }

    float scale = (float)BOXART_WIDTH_MAX / img->width;
    int scaled_height = (int)(img->height * scale + 0.5f);
    int bottom_y = opt_y < 0 ? BOXART_Y + BOXART_HEIGHT : opt_y;
    int x = center_x - BOXART_WIDTH_MAX / 2;
    int y = bottom_y - scaled_height;

    rdpq_mode_push();
    rdpq_set_mode_copy(false);
    rdpq_tex_blit(img, x, y, &(rdpq_blitparms_t) {
        .scale_x = scale,
        .scale_y = scale,
    });
    rdpq_mode_pop();
}
