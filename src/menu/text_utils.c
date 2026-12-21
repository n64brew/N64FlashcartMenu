#include <stdio.h>
#include <time.h>

#include "text_utils.h"

/** @brief 将时间戳格式化为中文日期时间字符串 */
char *format_datetime(const time_t *timestamp) {
    static char buf[128];
    struct tm *tm = localtime(timestamp);
    if (tm == NULL) {
        buf[0] = '\0';
        return buf;
    }

    static const char *week[] = {
        "星期日", "星期一", "星期二", "星期三",
        "星期四", "星期五", "星期六"
    };

    snprintf(buf, sizeof(buf),
        "%04d年%02d月%02d日 %s %02d:%02d",
        tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
        week[tm->tm_wday], tm->tm_hour, tm->tm_min);

    return buf;
}
