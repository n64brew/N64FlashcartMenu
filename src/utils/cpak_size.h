/** @brief Validate raw Controller Pak dump and note sizes before restoring. */
#ifndef CPAK_SIZE_H__
#define CPAK_SIZE_H__

#include <limits.h>


/** Raw dumps contain whole blocks. Empty, partial and unrepresentable sizes are invalid. */
static inline int cpak_block_count(long size, unsigned block_size) {
    if (size <= 0 || block_size == 0 || (unsigned long)size % block_size != 0) return -1;
    unsigned long blocks = (unsigned long)size / block_size;
    if (blocks > INT_MAX) return -1;
    return (int)blocks;
}

#endif
