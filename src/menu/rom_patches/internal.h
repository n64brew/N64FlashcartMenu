#ifndef ROM_PATCH_INTERNAL_H
#define ROM_PATCH_INTERNAL_H

#include <stdio.h>
#include <stdint.h>

#include <miniz.h>

#include "../rom_patch_info.h"
#include "../../flashcart/flashcart.h"

#define PATCH_COPY_CHUNK_SIZE   (4 * 1024)

typedef struct {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    uint64_t offset;
    uint32_t size;
    mz_ulong crc;
    bool calculate_crc;
    mz_ulong window_adler;
    bool calculate_window_adler;
    bool byte_swap;
    bool detect_target_order;
    bool io_error;
    uint64_t target_size;
} rom_patch_output_t;

bool rom_patch_read_exact(FILE *file, void *buffer, size_t size);
bool rom_patch_read_be16(FILE *file, uint16_t *value);
bool rom_patch_read_le32(FILE *file, uint32_t *value);
bool rom_patch_read_varint(FILE *file, uint64_t *value);
bool rom_patch_read_be_varint(FILE *file, uint64_t *value);
bool rom_patch_relative_offset(FILE *patch, uint64_t *offset);

bool rom_patch_is_byte_swapped_rom(FILE *rom);
bool rom_patch_read_source_bytes(
    FILE *rom,
    uint32_t offset,
    uint8_t *data,
    uint32_t data_size,
    bool byte_swap
);
bool rom_patch_calculate_crc32(FILE *file, uint64_t size, uint32_t *crc);
bool rom_patch_calculate_source_crc32(
    FILE *rom,
    uint64_t size,
    bool byte_swap,
    uint32_t *crc,
    float progress_start,
    float progress_range,
    rom_patch_progress_callback_t *progress
);
void rom_patch_report_progress(
    rom_patch_progress_callback_t *progress,
    float *last_progress,
    float value
);

bool rom_patch_output_flush(rom_patch_output_t *output);
bool rom_patch_output_write(rom_patch_output_t *output, const uint8_t *data, uint32_t data_size);
bool rom_patch_output_target_copy(
    rom_patch_output_t *output,
    uint64_t source_offset,
    uint32_t data_size,
    uint8_t *scratch
);
bool rom_patch_write_source_order_bytes(
    uint32_t offset,
    const uint8_t *data,
    uint32_t data_size,
    bool byte_swap
);
bool rom_patch_read_cart_order_bytes(
    uint32_t offset,
    uint8_t *data,
    uint32_t data_size,
    bool byte_swap
);

#endif
