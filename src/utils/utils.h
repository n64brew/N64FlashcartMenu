#ifndef UTILS_H__
#define UTILS_H__

/**
 * @file utils.h
 * @brief 对齐、最小值/最大值及容量单位转换的实用宏
 * @ingroup utils
 */

/**
 * @def ALIGN(x, a)
 * @brief 将数值按指定边界对齐
 *
 * 该宏用于将给定数值 @p x 向上对齐到指定的对齐边界 @p a。
 *
 * @param x 需要对齐的数值
 * @param a 对齐边界（必须是 2 的幂）
 * @return 对齐后的数值
 */
#define ALIGN(x, a) \
    (((x) + ((typeof(x))(a) - 1)) & ~((typeof(x))(a) - 1))

/**
 * @def MAX(a, b)
 * @brief 返回两个数值中的较大值
 *
 * 该宏用于比较并返回两个数值 @p a 和 @p b 中的较大者。
 *
 * @param a 第一个数值
 * @param b 第二个数值
 * @return 较大的数值
 */
#define MAX(a, b) \
    ({ typeof(a) _a = a; typeof(b) _b = b; _a > _b ? _a : _b; })

/**
 * @def MIN(a, b)
 * @brief 返回两个数值中的较小值
 *
 * 该宏用于比较并返回两个数值 @p a 和 @p b 中的较小者。
 *
 * @param a 第一个数值
 * @param b 第二个数值
 * @return 较小的数值
 */
#define MIN(a, b) \
    ({ typeof(a) _a = a; typeof(b) _b = b; _a < _b ? _a : _b; })

/**
 * @def KiB(x)
 * @brief 将数值转换为 Kibibyte（KiB）
 *
 * 该宏将给定的数值 @p x 转换为 Kibibyte，
 * 即乘以 1024。
 *
 * @param x 需要转换的数值
 * @return 转换后的 KiB 数值
 */
#define KiB(x) ((x) * 1024)

/**
 * @def MiB(x)
 * @brief 将数值转换为 Mebibyte（MiB）
 *
 * 该宏将给定的数值 @p x 转换为 Mebibyte，
 * 即乘以 1024 × 1024。
 *
 * @param x 需要转换的数值
 * @return 转换后的 MiB 数值
 */
#define MiB(x) ((x) * 1024 * 1024)

#endif // UTILS_H__