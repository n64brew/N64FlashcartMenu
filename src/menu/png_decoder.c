/**
 * @file png_decoder.c
 * @brief PNG 解码器组件实现
 * @ingroup ui_components
 */

#include <stdio.h>
#include <libdragon.h>
#include <libspng/spng/spng.h>
#include "png_decoder.h"
#include "utils/fs.h"

/**
 * @brief PNG 解码信息结构体
 */
typedef struct {
    FILE *f;               /**< 文件指针 */
    uint8_t *mem_buf; /**< Heap buffer for in-memory decode (freed on deinit) */
    size_t mem_buf_size; /**< Size of mem_buf */
    spng_ctx *ctx;         /**< SPNG 解码上下文 */
    struct spng_ihdr ihdr; /**< PNG 文件头信息 */
    surface_t *image;      /**< 输出图像缓冲区 */
    uint8_t *row_buffer;   /**< 单行图像缓冲 */
    int dst_w, dst_h; /**< Output dimensions (may be scaled down) */
    int decoded_rows;      /**< 已解码行数 */
    png_callback_t *callback;     /**< 完成回调函数 */
    void *callback_data;           /**< 回调自定义数据 */
} png_decoder_t;

static png_decoder_t *decoder;

/**
 * @brief 释放 PNG 解码器资源
 *
 * @param free_image 是否同时释放图像内存
 */
static void png_decoder_deinit(bool free_image) {
    png_decoder_t *d = decoder;
    decoder = NULL;   // 🔑 先置空
    if (!d) return;

    if (d->f) fclose(d->f);
    if (d->ctx != NULL) {
        spng_ctx_free(d->ctx);
    }
    if ((d->image != NULL) && free_image) {
        surface_free(d->image);
        free(d->image);
    }
    if (d->row_buffer != NULL) {
        free(d->row_buffer);
    }

    free(d);
}

/** Shared setup after the PNG source has been configured.
 *  Parses the header, picks output dimensions, allocates the surface. */
static png_err_t png_decoder_setup (int max_width, int max_height) {
    if (spng_set_crc_action(decoder->ctx, SPNG_CRC_USE, SPNG_CRC_USE) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_INT;
    }

    /* Allow large source PNGs — we scale down to fit available memory.
     * Cap at 4096 to reject corrupt headers without blocking real images. */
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

    /* Start at caller's max dimensions (or source size if smaller),
     * then scale down by powers of 2 until it fits in available memory. */
    int src_w = decoder->ihdr.width;
    int src_h = decoder->ihdr.height;
    decoder->dst_w = (src_w < max_width) ? src_w : max_width;
    decoder->dst_h = (src_h < max_height) ? src_h : max_height;

    /* Preserve aspect ratio */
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

/**
 * @brief 启动 PNG 异步解码
 *
 * @param path PNG 文件路径
 * @param max_width 最大宽度（超出会缩放）
 * @param max_height 最大高度（超出会缩放）
 * @param callback 解码完成回调
 * @param callback_data 回调自定义数据
 * @return png_err_t 错误码
 */
png_err_t png_decoder_start(char *path, int max_width, int max_height, png_callback_t *callback, void *callback_data) {
    if (decoder != NULL) 
    {
        //return PNG_ERR_BUSY;
        if (decoder->callback) {//通知结束当前
            decoder->callback(PNG_ERR_ABORTED, NULL, decoder->callback_data);
        }
        png_decoder_deinit(true);
    }

    decoder = calloc(1, sizeof(png_decoder_t));
    if (decoder == NULL) {
        return PNG_ERR_OUT_OF_MEM;
    }

    if ((decoder->f = fopen(path, "rb")) == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_NO_FILE;
    }

    setbuf(decoder->f, NULL);

    if ((decoder->ctx = spng_ctx_new(SPNG_CTX_IGNORE_ADLER32)) == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_OUT_OF_MEM;
    }

    if (spng_set_crc_action(decoder->ctx, SPNG_CRC_USE, SPNG_CRC_USE) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_INT;
    }

    if (spng_set_image_limits(decoder->ctx, max_width, max_height) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_INT;
    }

    if (spng_set_png_file(decoder->ctx, decoder->f) != SPNG_OK) {
        png_decoder_deinit(false);
        return PNG_ERR_INT;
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

    decoder->image = calloc(1, sizeof(surface_t));
    if (decoder->image == NULL) {
        png_decoder_deinit(false);
        return PNG_ERR_OUT_OF_MEM;
    }

    *decoder->image = surface_alloc(FMT_RGBA16, decoder->ihdr.width, decoder->ihdr.height);
    if (decoder->image->buffer == NULL) {
        png_decoder_deinit(true);
        return PNG_ERR_OUT_OF_MEM;
    }

    if ((decoder->row_buffer = malloc(decoder->ihdr.width * 3)) == NULL) {
        png_decoder_deinit(true);
        return PNG_ERR_OUT_OF_MEM;
    }

    decoder->decoded_rows = 0;

    decoder->callback = callback;
    decoder->callback_data = callback_data;

    return PNG_OK;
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
 * @brief 中止当前 PNG 解码
 */
void png_decoder_abort(void) {
    png_decoder_deinit(true);
}

/**
 * @brief 获取解码进度
 *
 * @return float 0.0 ~ 1.0
 */
float png_decoder_get_progress(void) {
    if (!decoder) {
        return 0.0f;
    }

    return (float)(decoder->decoded_rows) / (decoder->ihdr.height);
}

/**
 * @brief 轮询解码（逐行处理）
 */
void png_decoder_poll(void) {
    if (!decoder) {
        return;
    }

    enum spng_errno err;
    struct spng_row_info row_info;

    if ((err = spng_get_row_info(decoder->ctx, &row_info)) != SPNG_OK) {
        decoder->callback(PNG_ERR_BAD_FILE, NULL, decoder->callback_data);
        png_decoder_deinit(true);
        return;
    }

    err = spng_decode_row(decoder->ctx, decoder->row_buffer, decoder->ihdr.width * 3);

    if (err == SPNG_OK || err == SPNG_EOI) {
        decoder->decoded_rows += 1;
        uint16_t *image_buffer = decoder->image->buffer + (row_info.row_num * decoder->image->stride);
        for (int i = 0; i < decoder->ihdr.width * 3; i += 3) {
            uint8_t r = decoder->row_buffer[i + 0] >> 3;
            uint8_t g = decoder->row_buffer[i + 1] >> 3;
            uint8_t b = decoder->row_buffer[i + 2] >> 3;
            *image_buffer++ = (r << 11) | (g << 6) | (b << 1) | 1;
        }
    }

    if (err == SPNG_EOI) {
        decoder->callback(PNG_OK, decoder->image, decoder->callback_data);
        png_decoder_deinit(false);
    } else if (err != SPNG_OK) {
        decoder->callback(PNG_ERR_BAD_FILE, NULL, decoder->callback_data);
        png_decoder_deinit(true);
    }
}