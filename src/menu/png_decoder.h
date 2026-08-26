/**
 * @file png_decoder.h
 * @brief PNG 图片解码器
 * @ingroup menu
 */

#ifndef PNG_DECODER_H__
#define PNG_DECODER_H__

#include <surface.h>

/**
 * @brief PNG 解码器错误码
 */
typedef enum {
    PNG_OK,               /**< 解码成功，无错误 */
    PNG_ERR_INT,          /**< 解码器内部错误 */
    PNG_ERR_BUSY,         /**< 解码器正忙 */
    PNG_ERR_OUT_OF_MEM,   /**< 内存不足 */
    PNG_ERR_NO_FILE,      /**< 未找到文件 */
    PNG_ERR_BAD_FILE,     /**< 文件格式损坏或无效 */
    PNG_ERR_ABORTED,     /**< 解码中断 */
} png_err_t;

/**
 * @brief PNG 解码完成回调函数类型
 *
 * @param err 解码结果错误码
 * @param decoded_image 解码完成后的图像缓冲区
 * @param callback_data 用户自定义数据
 */
typedef void png_callback_t (png_err_t err, surface_t *decoded_image, void *callback_data);

/**
 * @brief 启动 PNG 异步解码
 *
 * @param path PNG 文件路径
 * @param max_width 最大宽度（超出会缩放）
 * @param max_height 最大高度（超出会缩放）
 * @param callback 解码完成回调函数
 * @param callback_data 回调自定义数据
 * @return png_err_t 启动结果错误码
 */
png_err_t png_decoder_start (char *path, int max_width, int max_height, png_callback_t *callback, void *callback_data);

/**
 * @brief Start decoding a PNG from an in-memory buffer.
 *
 * Same as png_decoder_start but reads from a heap buffer instead of a file.
 * Ownership of @p buf transfers to the decoder only when PNG_OK is returned;
 * on PNG_ERR_BUSY or PNG_ERR_OUT_OF_MEM the caller retains ownership and must
 * free the buffer.
 *
 * @param buf            Heap-allocated PNG data; ownership transferred on PNG_OK.
 * @param buf_size       Size of the buffer in bytes.
 * @param max_width      Maximum width of the decoded image.
 * @param max_height     Maximum height of the decoded image.
 * @param callback       Callback invoked when decoding completes or fails.
 * @param callback_data  User-defined data passed to the callback.
 * @return PNG_OK on success (buf ownership transferred), PNG_ERR_BUSY if a
 *         decode is already in progress, or PNG_ERR_OUT_OF_MEM on allocation
 *         failure (caller must free buf in both error cases).
 */
png_err_t png_decoder_start_mem (void *buf, size_t buf_size, int max_width, int max_height, png_callback_t *callback, void *callback_data);

/**
 * @brief Abort the PNG decoding process.
 * 
 * This function aborts the ongoing PNG decoding process.
 */
void png_decoder_abort (void);

/**
 * @brief 获取解码进度
 *
 * @return float 进度 0.0 ~ 100.0
 */
float png_decoder_get_progress (void);

/**
 * @brief 轮询解码器（驱动解码流程）
 */
void png_decoder_poll (void);

#endif /* PNG_DECODER_H__ */