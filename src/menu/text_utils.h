#ifndef TEXT_UTILS_H
#define TEXT_UTILS_H

#include <stdbool.h>
#include <time.h>

/** @brief 将时间戳格式化为中文日期时间字符串 */
char *format_datetime(const time_t *timestamp);

/** @brief 将开关状态格式化为中文文本 */
static inline const char *format_switch(bool state) {
    return state ? "开启" : "关闭";
}

#endif
