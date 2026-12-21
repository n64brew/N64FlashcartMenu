/**
 * @file mpegps.h
 * @brief 直接播放 MPEG-PS(.mpg/.mpeg/.dat/.dv64) 视频
 */

#ifndef MPEGPS_H__
#define MPEGPS_H__

#include <stdbool.h>

/** 注册 MPEG-PS 视频解码器扩展名（无需转码，直接使用 libdragon 的 MPEG-1 解码器）。 */
void mpegps_register_codecs(void);

/** 判断扩展名是否由 MPEG-PS 播放器处理（含大小写）。 */
bool mpegps_is_extension(const char *ext);

#endif
