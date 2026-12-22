/**
 * @file png_decoder.c
 * @brief PNG 解码器组件实现
 * @ingroup ui_components
 */

#include <stdio.h>
#include <libdragon.h>
#include <libspng/spng/spng.h>
#include "png_decoder.h"
#include "sound.h"
#include "utils/fs.h"

/** @brief PNG 文件信息结构体。 */
typedef struct {
    FILE *f; /**< 文件指针 */
    uint8_t *mem_buf; /**< 用于内存内解码的堆缓冲区（反初始化时释放） */
    size_t mem_buf_size; /**< mem_buf 的大小 */
    spng_ctx *ctx; /**< SPNG 上下文 */
    struct spng_ihdr ihdr; /**< SPNG 图像头 */
    surface_t *image; /**< 图像表面 */
    uint8_t *row_buffer; /**< 行缓冲区 */
    int dst_w, dst_h; /**< 输出尺寸（可能被缩小） */
    int decoded_rows; /**< 已解码的行数 */
    png_callback_t *callback; /**< 回调函数 */
    void *callback_data; /**< 回调数据 */
} png_decoder_t;

static png_decoder_t *decoder;

/**
 * @brief 反初始化 PNG 解码器。
 * 
 * @param free_image 指示是否释放图像的标志。
 */
static void png_decoder_deinit (bool free_image) {
    if (decoder != NULL) {
        if (decoder->f) fclose(decoder->f);
        free(decoder->mem_buf);
        if (decoder->ctx != NULL) {
            spng_ctx_free(decoder->ctx);
        }
        if ((decoder->image != NULL) && free_image) {
            surface_free(decoder->image);
            free(decoder->image);
        }
        if (decoder->row_buffer != NULL) {
            free(decoder->row_buffer);
        }
        free(decoder);
        decoder = NULL;
    }
}

/** 配置完 PNG 源后的共享设置。
 *  解析头部，选择输出尺寸，并分配表面。 */
static png_err_t png_decoder_setup (int max_width, int max_height) {
    if (spng_set_crc_action(decoder->ctx, SPNG_CRC_USE, SPNG_CRC_USE) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_INT;
    }

    /* 允许较大的源 PNG——我们会缩小以适应可用内存。
     * 上限为 4096，以拒绝损坏的头部而不会阻止真实图像。 */
    if (spng_set_image_limits(decoder->ctx, 4096, 4096) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_INT;
    }

    if (decoder->f) {
        if (spng_set_png_file(decoder->ctx, decoder->f) != SPNG_OK) {
            png_decoder_deinit(false);
            return PNG_ERR_INT;
        }
    } else {
        if (spng_set_png_buffer(decoder->ctx, decoder->mem_buf, decoder->mem_buf_size) != SPNG_OK) {
            png_decoder_deinit(false);
            return PNG_ERR_INT;
        }
    }

    size_t image_size;

    if (spng_decoded_image_size(decoder->ctx, SPNG_FMT_RGB8, &image_size) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_BAD_FILE;
    }

    if (spng_decode_image(decoder->ctx, NULL, image_size, SPNG_FMT_RGB8, SPNG_DECODE_PROGRESSIVE) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_BAD_FILE;
    }

    if (spng_get_ihdr(decoder->ctx, &decoder->ihdr) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_BAD_FILE;
    }

    /* 从调用者的最大尺寸开始（若源尺寸更小则用源尺寸），
     * 然后按 2 的幂次缩小，直到能放入可用内存。 */
    int src_w = decoder->ihdr.width;
    int src_h = decoder->ihdr.height;
    decoder->dst_w = (src_w < max_width) ? src_w : max_width;
    decoder->dst_h = (src_h < max_height) ? src_h : max_height;

    /* 保持宽高比 */
    if (src_w * decoder->dst_h > src_h * decoder->dst_w) {
        decoder->dst_h = (src_h * decoder->dst_w) / src_w;
    } else {
        decoder->dst_w = (src_w * decoder->dst_h) / src_h;
    }

    while (decoder->dst_w > 1 && decoder->dst_h > 1) {
        size_t row_size  = (size_t)src_w * 3;
        size_t surf_size = (size_t)decoder->dst_w * decoder->dst_h * 2;

        heap_stats_t heap;
        sys_get_heap_stats(&heap);
        size_t available = heap.total - heap.used;

        if (row_size + surf_size + 64 * 1024 <= available) break;

        decoder->dst_w /= 2;
        decoder->dst_h /= 2;
    }
    if (decoder->dst_w < 1) decoder->dst_w = 1;
    if (decoder->dst_h < 1) decoder->dst_h = 1;

    decoder->image = calloc(1, sizeof(surface_t));
    if (decoder->image == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_OUT_OF_MEM;
    }

    *decoder->image = surface_alloc(FMT_RGBA16, decoder->dst_w, decoder->dst_h);
    if (decoder->image->buffer == NULL) {
        png_decoder_deinit(true);
        return PNG_ERR_OUT_OF_MEM;
    }

    if ((decoder->row_buffer = malloc(src_w * 3)) == NULL) {
        png_decoder_deinit(true);
        return PNG_ERR_OUT_OF_MEM;
    }

    decoder->decoded_rows = 0;
    return PNG_OK;
}

png_err_t png_decoder_start (char *path, int max_width, int max_height, png_callback_t *callback, void *callback_data) {
    if (decoder != NULL) return PNG_ERR_BUSY;

    decoder = calloc(1, sizeof(png_decoder_t));
    if (decoder == NULL) return PNG_ERR_OUT_OF_MEM;

    decoder->callback = callback;
    decoder->callback_data = callback_data;

    if ((decoder->f = fopen(path, "rb")) == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_NO_FILE;
    }
    setbuf(decoder->f, NULL);

    if ((decoder->ctx = spng_ctx_new(SPNG_CTX_IGNORE_ADLER32)) == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_OUT_OF_MEM;
    }

    return png_decoder_setup(max_width, max_height);
}

png_err_t png_decoder_start_mem (void *buf, size_t buf_size, int max_width, int max_height, png_callback_t *callback, void *callback_data) {
    if (decoder != NULL) return PNG_ERR_BUSY;

    decoder = calloc(1, sizeof(png_decoder_t));
    if (decoder == NULL) return PNG_ERR_OUT_OF_MEM;

    decoder->callback = callback;
    decoder->callback_data = callback_data;

    decoder->mem_buf = buf;
    decoder->mem_buf_size = buf_size;

    if ((decoder->ctx = spng_ctx_new(SPNG_CTX_IGNORE_ADLER32)) == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_OUT_OF_MEM;
    }

    return png_decoder_setup(max_width, max_height);
}

/**
 * @brief 中止 PNG 解码过程。
 */
void png_decoder_abort (void) {
    png_decoder_deinit(true);
}

/**
 * @brief 获取 PNG 解码过程的进度。
 * 
 * @return float 以百分比表示的进度。
 */
float png_decoder_get_progress (void) {
    if (!decoder) {
        return 0.0f;
    }

    return (float) (decoder->decoded_rows) / (decoder->ihdr.height);
}

/* SC64SS：一行；解码结束后（回调已运行）为 false */
static bool png_decoder_row (void) {
    if (!decoder) {
        return false;
    }

    enum spng_errno err;
    struct spng_row_info row_info;

    if ((err = spng_get_row_info(decoder->ctx, &row_info)) != SPNG_OK) {
        png_callback_t *callback = decoder->callback;
        void *callback_data = decoder->callback_data;
        png_decoder_deinit(true);
        callback(PNG_ERR_BAD_FILE, NULL, callback_data);
        return false;
    }

    err = spng_decode_row(decoder->ctx, decoder->row_buffer, decoder->ihdr.width * 3);

    if (err == SPNG_OK || err == SPNG_EOI) {
        decoder->decoded_rows += 1;

        int src_w = decoder->ihdr.width;
        int src_h = decoder->ihdr.height;
        int dst_y = (row_info.row_num * decoder->dst_h) / src_h;

        if (dst_y < decoder->dst_h) {
            uint16_t *dst_row = (uint16_t *)((uint8_t *)decoder->image->buffer
                                             + dst_y * decoder->image->stride);
            for (int dx = 0; dx < decoder->dst_w; dx++) {
                int sx = (dx * src_w) / decoder->dst_w;
                uint8_t *p = decoder->row_buffer + sx * 3;
                uint8_t r = p[0] >> 3;
                uint8_t g = p[1] >> 3;
                uint8_t b = p[2] >> 3;
                dst_row[dx] = (r << 11) | (g << 6) | (b << 1) | 1;
            }
        }
    }

    if (err == SPNG_EOI) {
        decoder->callback(PNG_OK, decoder->image, decoder->callback_data);
        png_decoder_deinit(false);
    } else if (err != SPNG_OK) {
        png_callback_t *callback = decoder->callback;
        void *callback_data = decoder->callback_data;
        png_decoder_deinit(true);
        callback(PNG_ERR_BAD_FILE, NULL, callback_data);
    }
    return (decoder != NULL);
}

/**
 * @brief 轮询 PNG 解码器：本帧最多用九毫秒处理行。
 * SC64SS：每帧一行会让 320x240 的图片需要四秒才能显示，640x480 的则需要八秒；
 * 该预算可让菜单在此期间继续绘制。
 */
void png_decoder_poll (void) {
    if (!decoder) {
        return;
    }
    uint32_t t0 = get_ticks();
    // 背景音乐解码同样在 CPU 上运行；播放时给图片解码更小的每帧预算，避免列表操作掉帧。
    uint32_t budget_ms = sound_bgm_is_active() ? 3u : 9u;
    while (png_decoder_row()) {
        if (TICKS_DISTANCE(t0, get_ticks()) > TICKS_FROM_MS(budget_ms)) {
            break;
        }
    }
}
