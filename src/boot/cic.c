/**
 * @file cic.c
 * @brief CIC（复制保护）函数实现
 * @ingroup boot
 */

#include "cic.h"

/**
 * @brief 从字节数组中指定索引处获取 32 位值。
 * 
 * @param p 指向字节数组的指针。
 * @param index 要获取值的索引。
 * @return uint32_t 32 位值。
 */
static inline uint32_t _get (uint8_t *p, int index) {
    int i = index * 4;
    return ((uint32_t)p[i] << 24 | (uint32_t)p[i + 1] << 16 | (uint32_t)p[i + 2] << 8 | (uint32_t)p[i + 3]);
}

/**
 * @brief 将两个 32 位值相加。
 * 
 * @param a1 第一个值。
 * @param a2 第二个值。
 * @return uint32_t 相加的结果。
 */
static inline uint32_t _add (uint32_t a1, uint32_t a2) {
    return a1 + a2;
}

/**
 * @brief 从一个 32 位值中减去另一个。
 * 
 * @param a1 第一个值。
 * @param a2 第二个值。
 * @return uint32_t 相减的结果。
 */
static inline uint32_t _sub (uint32_t a1, uint32_t a2) {
    return a1 - a2;
}

/**
 * @brief 将两个 32 位值相乘。
 * 
 * @param a1 第一个值。
 * @param a2 第二个值。
 * @return uint32_t 相乘的结果。
 */
static inline uint32_t _mul (uint32_t a1, uint32_t a2) {
    return a1 * a2;
}

/**
 * @brief 将 32 位值循环左移指定位数。
 * 
 * @param a 要循环移位的值。
 * @param s 要循环移位的位数。
 * @return uint32_t 循环移位的结果。
 */
static inline uint32_t _rol (uint32_t a, uint32_t s) {
    return ((a) << (s)) | ((a) >> (-(s) & 31));
}

/**
 * @brief 将 32 位值循环右移指定位数。
 * 
 * @param a 要循环移位的值。
 * @param s 要循环移位的位数。
 * @return uint32_t 循环移位的结果。
 */
static inline uint32_t _ror (uint32_t a, uint32_t s) {
    return ((a) >> (s)) | ((a) << (-(s) & 31));
}

/**
 * @brief 计算三个 32 位值之和。
 * 
 * @param a0 第一个值。
 * @param a1 第二个值。
 * @param a2 第三个值。
 * @return uint32_t 求和的结果。
 */
static uint32_t _sum (uint32_t a0, uint32_t a1, uint32_t a2) {
    uint64_t prod = ((uint64_t) (a0)) * (a1 == 0 ? a2 : a1);
    uint32_t hi = (prod >> 32) & 0xFFFFFFFF;
    uint32_t lo = prod & 0xFFFFFFFF;
    uint32_t diff = hi - lo;
    return (diff == 0) ? a0 : diff;
}

/**
 * @brief 计算 CIC 的 IPL3 校验和。
 * 
 * @param ipl3 指向 IPL3 数据的指针。
 * @param seed 种子值。
 * @return uint64_t 计算得到的校验和。
 */
static uint64_t cic_calculate_ipl3_checksum (uint8_t *ipl3, uint8_t seed) {
    const uint32_t MAGIC = 0x6C078965;

    uint32_t data, prev, next;
    data = prev = next = _get(ipl3, 0);

    uint32_t init = _add(_mul(MAGIC, seed), 1) ^ data;

    uint32_t buf[16];
    for (int i = 0; i < 16; i++) {
        buf[i] = init;
    }

    for (int i = 1; i <= 1008; i++) {
        prev = data;
        data = next;

        buf[0] = _add(buf[0], _sum(_sub(1007, i), data, i));
        buf[1] = _sum(buf[1], data, i);
        buf[2] = buf[2] ^ data;
        buf[3] = _add(buf[3], _sum(_add(data, 5), MAGIC, i));
        buf[4] = _add(buf[4], _ror(data, prev & 0x1F));
        buf[5] = _add(buf[5], _rol(data, prev >> 27));
        buf[6] = (data < buf[6]) ? (_add(buf[3], buf[6]) ^ _add(data, i)) : (_add(buf[4], data) ^ buf[6]);
        buf[7] = _sum(buf[7], _rol(data, prev & 0x1F), i);
        buf[8] = _sum(buf[8], _ror(data, prev >> 27), i);
        buf[9] = (prev < data) ? _sum(buf[9], data, i) : _add(buf[9], data);

        if (i == 1008) {
            break;
        }

        next = _get(ipl3, i);

        buf[10] = _sum(_add(buf[10], data), next, i);
        buf[11] = _sum(buf[11] ^ data, next, i);
        buf[12] = _add(buf[12], buf[8] ^ data);
        buf[13] = _add(buf[13], _add(_ror(data, data & 0x1F), _ror(next, next & 0x1F)));
        buf[14] = _sum(_sum(buf[14], _ror(data, prev & 0x1F), i), _ror(next, data & 0x1F), i);
        buf[15] = _sum(_sum(buf[15], _rol(data, prev >> 27), i), _rol(next, data >> 27), i);
    }

    uint32_t final_buf[4];
    for (int i = 0; i < 4; i++) {
        final_buf[i] = buf[0];
    }

    for (int i = 0; i < 16; i++) {
        uint32_t data = buf[i];
        final_buf[0] = _add(final_buf[0], _ror(data, data & 0x1F));
        final_buf[1] = (data < final_buf[0]) ? _add(final_buf[1], data) : _sum(final_buf[1], data, i);
        final_buf[2] = (((data & 0x02) >> 1) == (data & 0x01)) ? _add(final_buf[2], data) : _sum(final_buf[2], data, i);
        final_buf[3] = ((data & 0x01) == 0x01) ? (final_buf[3] ^ data) : _sum(final_buf[3], data, i);
    }

    uint32_t final_sum = _sum(final_buf[0], final_buf[1], 16);
    uint32_t final_xor = final_buf[3] ^ final_buf[2];

    uint64_t checksum = (((((uint64_t) (final_sum)) & 0xFFFF)) << 32) | (final_xor);

    return checksum;
}

/**
 * @brief 根据 IPL3 数据检测 CIC 类型。
 * 
 * @param ipl3 指向 IPL3 数据的指针。
 * @return cic_type_t 检测到的 CIC 类型。
 */
cic_type_t cic_detect (uint8_t *ipl3) {
    switch (cic_calculate_ipl3_checksum(ipl3, 0x3F)) {
        case 0x45CC73EE317AULL: return CIC_6101;        // 6101
        case 0x44160EC5D9AFULL: return CIC_7102;        // 7102
        case 0xA536C0F1D859ULL: return CIC_x102;        // 6102 / 7101
    }
    switch (cic_calculate_ipl3_checksum(ipl3, 0x78)) {
        case 0x586FD4709867ULL: return CIC_x103;        // 6103 / 7103
    }
    switch (cic_calculate_ipl3_checksum(ipl3, 0x85)) {
        case 0x2BBAD4E6EB74ULL: return CIC_x106;        // 6106 / 7106
    }
    switch (cic_calculate_ipl3_checksum(ipl3, 0x91)) {
        case 0x8618A45BC2D3ULL: return CIC_x105;        // 6105 / 7105
    }
    switch (cic_calculate_ipl3_checksum(ipl3, 0xAC)) {
        case 0x93E983A8F152ULL: return CIC_5101;        // 5101 / Aleck64 转换
    }
    switch (cic_calculate_ipl3_checksum(ipl3, 0xDD)) {
        case 0x6EE8D9E84970ULL: return CIC_8401;        // NDXJ0
        case 0x6C216495C8B9ULL: return CIC_8301;        // NDDJ0
        case 0xE27F43BA93ACULL: return CIC_8302;        // NDDJ1
        case 0x32B294E2AB90ULL: return CIC_8303;        // NDDJ2
        case 0x083C6C77E0B1ULL: return CIC_5167;        // 64DD 卡带转换
    }
    switch (cic_calculate_ipl3_checksum(ipl3, 0xDE)) {
        case 0x05BA2EF0A5F1ULL: return CIC_8501;        // NDDE0
    }

    return CIC_UNKNOWN;
}

/**
 * @brief 获取指定 CIC 类型的种子值。
 * 
 * @param cic_type CIC 类型。
 * @return uint8_t 种子值。
 */
uint8_t cic_get_seed (cic_type_t cic_type) {
    switch (cic_type) {
        case CIC_5101: return 0xAC;
        case CIC_5167: return 0xDD;
        case CIC_6101: return 0x3F;
        case CIC_7102: return 0x3F;
        case CIC_x102: return 0x3F;
        case CIC_x103: return 0x78;
        case CIC_x105: return 0x91;
        case CIC_x106: return 0x85;
        case CIC_8301: return 0xDD;
        case CIC_8302: return 0xDD;
        case CIC_8303: return 0xDD;
        case CIC_8401: return 0xDD;
        case CIC_8501: return 0xDE;
        default: return 0x3F;
    }
}
