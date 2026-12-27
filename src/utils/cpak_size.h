/** @brief Validate raw Controller Pak dump and note sizes before restoring. */
#ifndef CPAK_SIZE_H__
#define CPAK_SIZE_H__

#include <limits.h>
#include <stdio.h>

/** Measure a file and return it to its start, or return -1 on a seek error. */
static inline long cpak_measure_file(FILE *file) {
    if (!file || fseek(file, 0, SEEK_END) != 0) return -1;
    long size = ftell(file);
    if (fseek(file, 0, SEEK_SET) != 0 || size < 0) return -1;
    return size;
}

/** Raw dumps contain whole blocks. Empty, partial and unrepresentable sizes are invalid. */
static inline int cpak_block_count(long size, unsigned block_size) {
    if (size <= 0 || block_size == 0 || (unsigned long)size % block_size != 0) return -1;
    unsigned long blocks = (unsigned long)size / block_size;
    if (blocks > INT_MAX) return -1;
    return (int)blocks;
}

#endif
