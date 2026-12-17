/**
 * @file background.c
 * @brief 背景 UI 组件的实现。
 * @ingroup ui_components
 */

#include <stdio.h>
#include <stdlib.h>

#include "../ui_components.h"
#include "constants.h"
#include "utils/fs.h"

#define CACHE_METADATA_MAGIC    (0x424B4731)

/**
 * @brief 表示背景组件的结构体。
 */
typedef struct {
    char *cache_location;      /**< 缓存文件位置的路径。 */
    surface_t *image;          /**< 指向已加载图像表面的指针。 */
    rspq_block_t *image_display_list; /**< 用于渲染图像的显示列表。 */
} component_background_t;

/**
 * @brief 背景图像缓存元数据的结构体。
 */
typedef struct {
    uint32_t magic;    /**< 用于缓存校验的魔数。 */
    uint32_t width;    /**< 图像宽度（像素）。 */
    uint32_t height;   /**< 图像高度（像素）。 */
    uint32_t size;     /**< 图像缓冲区大小（字节）。 */
} cache_metadata_t;

static component_background_t *background = NULL;

/**
 * @brief 从缓存文件加载背景图像（若可用）。
 *
 * @param c 指向背景组件结构的指针。
 */
static void load_from_cache(component_background_t *c) {
    if (!c->cache_location) {
        return;
    }

    FILE *f;

    if ((f = fopen(c->cache_location, "rb")) == NULL) {
        return;
    }

    cache_metadata_t cache_metadata;

    if (fread(&cache_metadata, sizeof(cache_metadata), 1, f) != 1) {
        fclose(f);
        return;
    }

    if (cache_metadata.magic != CACHE_METADATA_MAGIC || cache_metadata.width > DISPLAY_WIDTH || cache_metadata.height > DISPLAY_HEIGHT) {
        fclose(f);
        return;
    }

    c->image = calloc(1, sizeof(surface_t));
    *c->image = surface_alloc(FMT_RGBA16, cache_metadata.width, cache_metadata.height);

    if (cache_metadata.size != (c->image->height * c->image->stride)) {
        surface_free(c->image);
        free(c->image);
        c->image = NULL;
        fclose(f);
        return;
    }

    if (fread(c->image->buffer, cache_metadata.size, 1, f) != 1) {
        surface_free(c->image);
        free(c->image);
        c->image = NULL;
    }

    fclose(f);
}

/**
 * @brief 将背景图像保存到缓存文件。
 *
 * @param c 指向背景组件结构的指针。
 */
static void save_to_cache(component_background_t *c) {
    if (!c->cache_location || !c->image) {
        return;
    }

    FILE *f;

    if ((f = fopen(c->cache_location, "wb")) == NULL) {
        return;
    }

    cache_metadata_t cache_metadata = {
        .magic = CACHE_METADATA_MAGIC,
        .width = c->image->width,
        .height = c->image->height,
        .size = (c->image->height * c->image->stride),
    };

    fwrite(&cache_metadata, sizeof(cache_metadata), 1, f);
    fwrite(c->image->buffer, cache_metadata.size, 1, f);

    fclose(f);
}

/**
 * @brief 准备背景图像以供显示（变暗并居中）。
 *
 * @param c 指向背景组件结构的指针。
 */
static void prepare_background(component_background_t *c) {
    if (!c->image || c->image->width == 0 || c->image->height == 0) {
        return;
    }

    // 使图像变暗
    rdpq_attach(c->image, NULL);
    rdpq_mode_push();
        rdpq_set_mode_standard();
        rdpq_set_prim_color(BACKGROUND_OVERLAY_COLOR);
        rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
        rdpq_fill_rectangle(0, 0, c->image->width, c->image->height);
    rdpq_mode_pop();
    rdpq_detach();

    // SC64SS：图像按比例缩放以适应屏幕并保持宽高比（320x240 的截图
    // 可填满 640x480 的菜单；整数倍时清晰绘制，其余情况则过滤），其旁侧
    // 或上方的边带会被填充
    float scale_x = (float) DISPLAY_WIDTH / c->image->width;
    float scale_y = (float) DISPLAY_HEIGHT / c->image->height;
    float scale = (scale_x < scale_y) ? scale_x : scale_y;
    int disp_w = (int) (c->image->width * scale);
    int disp_h = (int) (c->image->height * scale);
    int x0 = (DISPLAY_WIDTH - disp_w) / 2;
    int y0 = (DISPLAY_HEIGHT - disp_h) / 2;
    bool whole = (scale == (float) (int) scale);

    // 准备显示列表
    rspq_block_begin();
    rdpq_mode_push();
        if ((disp_w != DISPLAY_WIDTH) || (disp_h != DISPLAY_HEIGHT)) {
            rdpq_set_mode_fill(BACKGROUND_EMPTY_COLOR);
        }
        if (disp_w != DISPLAY_WIDTH) {
            rdpq_fill_rectangle(0, y0, x0, y0 + disp_h);
            rdpq_fill_rectangle(x0 + disp_w, y0, DISPLAY_WIDTH, y0 + disp_h);
        }
        if (disp_h != DISPLAY_HEIGHT) {
            rdpq_fill_rectangle(0, 0, DISPLAY_WIDTH, y0);
            rdpq_fill_rectangle(0, y0 + disp_h, DISPLAY_WIDTH, DISPLAY_HEIGHT);
        }
        if (scale == 1.0f) {
            rdpq_set_mode_copy(false);
            rdpq_tex_blit(c->image, x0, y0, NULL);
        } else {
            rdpq_set_mode_standard();
            rdpq_mode_filter(whole ? FILTER_POINT : FILTER_BILINEAR);
            rdpq_mode_combiner(RDPQ_COMBINER_TEX);
            rdpq_tex_blit(c->image, x0, y0, &(rdpq_blitparms_t) {
                .scale_x = scale,
                .scale_y = scale,
                .filtering = !whole,
            });
        }
    rdpq_mode_pop();
    c->image_display_list = rspq_block_end();
}

/**
 * @brief 释放背景图像的显示列表。
 *
 * @param arg 指向显示列表的指针（rspq_block_t *）。
 */
static void display_list_free(void *arg) {
    rspq_block_free((rspq_block_t *) (arg));
}

static void surface_image_free(void *arg) {
    surface_t *image = (surface_t *)(arg);
    surface_free(image);
    free(image);
}

/**
 * @brief 初始化背景组件并从缓存加载。
 *
 * @param cache_location 缓存文件位置的路径。
 */
void ui_components_background_init(char *cache_location) {
    if (!background) {
        background = calloc(1, sizeof(component_background_t));
        background->cache_location = strdup(cache_location);
        load_from_cache(background);
        prepare_background(background);
    }
}

/**
 * @brief 释放背景组件及其资源。
 */
void ui_components_background_free(void) {
    if (background) {
        rspq_wait();
        if (background->image) {
            surface_free(background->image);
            free(background->image);
            background->image = NULL;
        }
        if (background->image_display_list) {
            rspq_block_free(background->image_display_list);
            background->image_display_list = NULL;
        }
        if (background->cache_location) {
            free(background->cache_location);
        }
        free(background);
        background = NULL;
    }
}

void ui_components_background_clear(void) {
    if (!background) {
        return;
    }
    if (background->cache_location) {
        remove(background->cache_location);
    }
    // 释放图像和显示列表，但保留结构体和 cache_location，以便
    // 无需重启即可设置新的背景
    rspq_wait();
    if (background->image) {
        surface_free(background->image);
        free(background->image);
        background->image = NULL;
    }
    if (background->image_display_list) {
        rspq_block_free(background->image_display_list);
        background->image_display_list = NULL;
    }
}

/**
 * @brief 替换背景图像并更新缓存/显示列表。
 *
 * @param image 指向新背景图像表面的指针。
 */
void ui_components_background_replace_image(surface_t *image) {
    if (!background) {
        return;
    }

    if (background->image) {
        rdpq_call_deferred(surface_image_free, background->image);
        background->image = NULL;
    }

    if (background->image_display_list) {
        rdpq_call_deferred(display_list_free, background->image_display_list);
        background->image_display_list = NULL;
    }

    background->image = image;
    save_to_cache(background);
    prepare_background(background);
}

/**
 * @brief 绘制背景图像，若不可用则清屏。
 */
void ui_components_background_draw(void) {
    if (background && background->image_display_list) {
        rspq_block_run(background->image_display_list);
    } else {
        rdpq_clear(BACKGROUND_EMPTY_COLOR);
    }
}

surface_t *ui_components_background_get_image(void) {
    return background ? background->image : NULL;
}

void ui_components_background_reload(void) {
    if (!background || !background->cache_location) {
        return;
    }
    if (!background->image) {
        load_from_cache(background);
        prepare_background(background);
    }
}

void ui_components_background_image_free_only(void) {
    if (!background) {
        return;
    }
    // 释放图像和显示列表，保留 struct+cache_location 以便重新加载
    rspq_wait();
    if (background->image) {
        surface_free(background->image);
        free(background->image);
        background->image = NULL;
    }
    if (background->image_display_list) {
        rspq_block_free(background->image_display_list);
        background->image_display_list = NULL;
    }
}
