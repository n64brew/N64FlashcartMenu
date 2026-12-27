/** @brief Checked file positioning for bounded file readers. */
#ifndef FILE_POSITION_H__
#define FILE_POSITION_H__

#include <stdio.h>

/** Measure an open file and return it to its start; -1 on any seek/tell failure. */
static inline long file_measure_and_rewind(FILE *file) {
    if (!file || fseek(file, 0, SEEK_END) != 0) return -1;
    long size = ftell(file);
    if (fseek(file, 0, SEEK_SET) != 0 || size < 0) return -1;
    return size;
}

#endif
