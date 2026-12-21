/**
 * @file cic.h
 * @brief CIC（防拷贝芯片）相关函数与定义。
 * @ingroup boot
 */

#ifndef CIC_H__
#define CIC_H__

#include <stdint.h>

#define IPL3_LENGTH     (4032)

/**
 * @enum cic_type_t
 * @brief CIC 类型枚举。
 */
typedef enum {
    CIC_5101,   /**< CIC 5101 */
    CIC_5167,   /**< CIC 5167 */
    CIC_6101,   /**< CIC 6101 */
    CIC_7102,   /**< CIC 7102 */
    CIC_x102,   /**< CIC x102 */
    CIC_x103,   /**< CIC x103 */
    CIC_x105,   /**< CIC x105 */
    CIC_x106,   /**< CIC x106 */
    CIC_8301,   /**< CIC 8301 */
    CIC_8302,   /**< CIC 8302 */
    CIC_8303,   /**< CIC 8303 */
    CIC_8401,   /**< CIC 8401 */
    CIC_8501,   /**< CIC 8501 */
    CIC_UNKNOWN /**< 未知 CIC 类型 */
} cic_type_t;

/**
 * @brief 根据给定的 IPL3 数据检测 CIC 类型。
 *
 * 分析给定的 IPL3 数据以确定 CIC 类型。
 *
 * @param ipl3 IPL3 数据指针。
 * @return 检测到的 CIC 类型。
 */
cic_type_t cic_detect(uint8_t *ipl3);

/**
 * @brief 获取指定 CIC 类型对应的种子值。
 *
 * 返回给定 CIC 类型对应的种子值。
 *
 * @param cic_type CIC 类型。
 * @return 对应的种子值。
 */
uint8_t cic_get_seed(cic_type_t cic_type);

#endif // CIC_H__
