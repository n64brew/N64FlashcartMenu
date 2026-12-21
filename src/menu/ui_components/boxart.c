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
#include "../jpeg_decoder.h"
#include "../png_decoder.h"
#include "../rom_info.h"
#include "constants.h"
#include "utils/fs.h"

#define OLD_BOXART_DIRECTORY       "menu/boxart"

static bool boxart_set_decoded_image(component_boxart_t *b, surface_t *decoded_image) {
    if (!decoded_image) {
        return false;
    }

    if (!b->output_buffer) {
        b->image = decoded_image;
        b->image_uses_output_buffer = false;
        return true;
    }

    surface_t *output = b->output_buffer;
    uint16_t width = decoded_image->width;
    uint16_t height = decoded_image->height;
    size_t row_size = (size_t)width * 2;
    if (!output->buffer || surface_get_format(output) != FMT_RGBA16
            || surface_get_format(decoded_image) != FMT_RGBA16
            || width > output->width || height > output->height
            || output->stride < row_size) {
        return false;
    }

    for (uint16_t y = 0; y < height; y++) {
        memcpy((uint8_t *)output->buffer + y * output->stride,
               (uint8_t *)decoded_image->buffer + y * decoded_image->stride,
               row_size);
    }

    b->image = malloc(sizeof(*b->image));
    if (!b->image) {
        return false;
    }
    *b->image = surface_make(output->buffer, surface_get_format(decoded_image),
                             width, height, output->stride);
    b->output_buffer = NULL;
    b->image_uses_output_buffer = true;
    surface_free(decoded_image);
    free(decoded_image);
    return true;
}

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
    if (err == PNG_OK && boxart_set_decoded_image(b, decoded_image)) {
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

static void jpeg_decoder_callback(jpeg_err_t err, surface_t *decoded_image, void *callback_data) {
    component_boxart_t *b = (component_boxart_t *)(callback_data);
    if (err == JPEG_OK && boxart_set_decoded_image(b, decoded_image)) {
        b->state = BOXART_STATE_COMPLETED;
    } else {
        if (decoded_image) {
            surface_free(decoded_image);
            free(decoded_image);
        }
        b->image = NULL;
        b->state = BOXART_STATE_FAILED;
    }
}

/**
 * @brief Initialize a boxart component from an in-memory image buffer.
 *
 * Used to decode images (e.g. box/cart art, screenshots) extracted directly from a ROM's
 * embedded metadata ZIP, rather than loaded from an SD card file path.
 *
 * @note The image format is detected from the content signature, not the filename, since
 * an embedded ZIP entry's actual filename may not reflect its real content.
 *
 * @param filename Filename of the image within the ZIP; kept for API compatibility, not
 * used to decide the decoding format.
 * @param data Heap buffer containing the raw image data; ownership is transferred to this function.
 * @param size Size of `data` in bytes.
 * @param max_width Maximum width to decode the image to.
 * @param max_height Maximum height to decode the image to.
 * @return Pointer to the initialized boxart component, or NULL on failure (in which case `data` is freed).
 */
static component_boxart_t *ui_components_boxart_init_mem_internal(
    const char *filename, void *data, size_t size, int max_width, int max_height,
    surface_t *output_buffer) {
    component_boxart_t *b = calloc(1, sizeof(component_boxart_t));
    if (!b) {
        free(data);
        return NULL;
    }
    b->output_buffer = output_buffer;
    b->state = BOXART_STATE_LOADING;

    (void)filename;
    const uint8_t *image_data = data;
    bool is_jpeg = image_data != NULL && size >= 3 && image_data[0] == 0xFF &&
                   image_data[1] == 0xD8 && image_data[2] == 0xFF;
    bool is_png = image_data != NULL && size >= 8 && image_data[0] == 0x89 &&
                  image_data[1] == 0x50 && image_data[2] == 0x4E && image_data[3] == 0x47 &&
                  image_data[4] == 0x0D && image_data[5] == 0x0A && image_data[6] == 0x1A &&
                  image_data[7] == 0x0A;
    if (!is_jpeg && !is_png) {
        free(data);
        free(b);
        return NULL;
    }

    if (is_jpeg) {
        // The decoder returns a surface; the callback copies it into output_buffer when requested.
        jpeg_err_t jpeg_err = jpeg_decoder_start_mem(data, size, max_width, max_height,
                                                      jpeg_decoder_callback, b);
        if (jpeg_err == JPEG_OK) return b;
    } else {
        // The decoder returns a surface; the callback copies it into output_buffer when requested.
        png_err_t png_err = png_decoder_start_mem(data, size, max_width, max_height,
                                                   png_decoder_callback, b);
        if (png_err == PNG_OK) return b;
        if (png_err == PNG_ERR_BUSY) free(data);
    }

    free(b);
    return NULL;
}

component_boxart_t *ui_components_boxart_init_mem(const char *filename, void *data,
                                                  size_t size, int max_width,
                                                  int max_height) {
    return ui_components_boxart_init_mem_internal(filename, data, size, max_width,
                                                  max_height, NULL);
}

component_boxart_t *ui_components_boxart_init_mem_into(const char *filename, void *data,
                                                       size_t size, int max_width,
                                                       int max_height,
                                                       surface_t *output_buffer) {
    return ui_components_boxart_init_mem_internal(filename, data, size, max_width,
                                                  max_height, output_buffer);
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

static path_t *ui_components_boxart_metadata_image_path(
    const char *storage_prefix,
    const char *game_code,
    const char *rom_title,
    file_image_type_t current_image_view) {
    path_t *path = rom_info_resolve_metadata_directory(
        storage_prefix, METADATA_BASE_DIRECTORY, game_code, rom_title, NULL);
    if (!path) return NULL;

    bool is_homebrew = game_code && game_code[1] == 'E' && game_code[2] == 'D';
    if (!is_homebrew && !directory_exists(path_get(path))) {
        path_free(path);
        path = rom_info_resolve_metadata_directory(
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
    path_t *path = ui_components_boxart_metadata_image_path(
        storage_prefix, game_code, rom_title, current_image_view);
    if (!path) return NULL;

    debugf("Boxart: Using path %s\n", path_get(path));
    component_boxart_t *boxart = ui_components_boxart_init_png_path(path_get(path));
    path_free(path);
    return boxart;
}

component_boxart_t *ui_components_boxart_init_for_rom_path(
    const char *rom_path, const char *storage_prefix, const char *game_code,
    const char *rom_title, file_image_type_t current_image_view, bool preview_enabled) {
    if (preview_enabled && rom_path && *rom_path &&
        current_image_view == IMAGE_BOXART_FRONT) {
        path_t *source = path_create(rom_path);
        if (source) {
            char *filename = strdup(path_last_get(source));
            path_t *candidate = path_clone(source);
            if (filename && candidate) {
                path_pop(candidate);
                path_push(candidate, (char *)"boxart");
                path_push(candidate, filename);
                path_ext_replace(candidate, (char *)"png");
                component_boxart_t *b = ui_components_boxart_init_png_path(path_get(candidate));
                free(filename);
                path_free(candidate);
                path_free(source);
                if (b) {
                    path_t *fallback = ui_components_boxart_metadata_image_path(
                        storage_prefix, game_code, rom_title, current_image_view);
                    if (fallback) {
                        b->fallback_image_path = strdup(path_get(fallback));
                        path_free(fallback);
                    }
                    return b;
                }
                goto metadata_fallback;
            }
            free(filename);
            path_free(candidate);
            path_free(source);
        }
    }

metadata_fallback:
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
            jpeg_decoder_abort();
        }
        if (b->image) {
            // Wait for any queued RDP draw commands referencing this surface (e.g. from
            // ui_components_boxart_draw()) to finish before freeing it, since the pending
            // double-buffering swap can free the previously-displayed image.
            rspq_wait();
            if (!b->image_uses_output_buffer) {
                surface_free(b->image);
            }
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

void ui_components_boxart_draw_bottom_center(component_boxart_t *b, int center_x, int opt_y) {
    if (!b || !b->image || b->image->width == 0 || b->image->height == 0) {
        return;
    }

    float scale = (float)BOXART_WIDTH_MAX / b->image->width;
    int scaled_height = (int)(b->image->height * scale + 0.5f);
    int bottom_y = opt_y < 0 ? BOXART_Y + BOXART_HEIGHT : opt_y;
    int x = center_x - BOXART_WIDTH_MAX / 2;
    int y = bottom_y - scaled_height;

    rdpq_mode_push();
        rdpq_set_mode_copy(true);
        rdpq_tex_blit(b->image, x, y, &(rdpq_blitparms_t) {
            .scale_x = scale,
            .scale_y = scale,
        });
    rdpq_mode_pop();
}
