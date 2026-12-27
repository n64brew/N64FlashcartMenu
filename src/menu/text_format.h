/** @brief Bounded formatting of menu labels and Controller Pak backup timestamps. */
#ifndef MENU_TEXT_FORMAT_H__
#define MENU_TEXT_FORMAT_H__

#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define MENU_DATETIME_CAPACITY 32

/** Return actual bytes written, or -1 if the destination cannot hold the text. */
static inline int menu_format_file_size(char *buffer, size_t capacity, int64_t size) {
    if (!capacity) return -1;
    int length;
    if (size < 0) {
        length = snprintf(buffer, capacity, "unknown");
    } else if (size == 0) {
        length = snprintf(buffer, capacity, "empty");
    } else if (size < 8 * 1024) {
        length = snprintf(buffer, capacity, "%lld B", (long long)size);
    } else if (size < 4 * 1024 * 1024) {
        length = snprintf(buffer, capacity, "%lld kB", (long long)(size / 1024));
    } else if (size < 1024 * 1024 * 1024) {
        length = snprintf(buffer, capacity, "%lld MB", (long long)(size / 1024 / 1024));
    } else {
        length = snprintf(buffer, capacity, "%lld GB", (long long)(size / 1024 / 1024 / 1024));
    }
    return length < 0 || (size_t)length >= capacity ? -1 : length;
}

/** Generate a timestamp for a backup filename, or -1 if the clock is invalid. */
static inline int menu_format_cpak_timestamp(char *buffer, size_t capacity, time_t timestamp) {
    if (!capacity) return -1;
    buffer[0] = '\0';
    struct tm tm;
    if (timestamp == (time_t)-1 || !localtime_r(&timestamp, &tm) ||
        tm.tm_year < -1900 || tm.tm_year > 8099) return -1;
    int length = snprintf(buffer, capacity, "%04d-%02d-%02d_%02d%02d%02d",
        tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return length < 0 || (size_t)length >= capacity ? -1 : length;
}

/** Format a display timestamp without using ctime's shared buffer. */
static inline const char *menu_format_datetime(char *buffer, size_t capacity, time_t timestamp) {
    struct tm tm;
    if (!capacity || timestamp == (time_t)-1 || !localtime_r(&timestamp, &tm) ||
        tm.tm_year < -1900 || tm.tm_year > 8099 ||
        strftime(buffer, capacity, "%a %b %e %H:%M:%S %Y\n", &tm) == 0) {
        if (capacity) buffer[0] = '\0';
        return "Unknown\n";
    }
    return buffer;
}

#endif
