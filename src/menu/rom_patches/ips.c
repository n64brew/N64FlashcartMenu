#include <string.h>
#include <sys/stat.h>

#include "internal.h"

rom_patch_err_t rom_patch_preflight_ips(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    uint32_t *target_size
) {
    FILE *rom = fopen(path_get(rom_path), "rb");
    if (!rom) return ROM_PATCH_ERR_NO_FILE;
    struct stat rom_stat;
    if (fstat(fileno(rom), &rom_stat) != 0 || rom_stat.st_size <= 0) {
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    bool byte_swap = rom_patch_is_byte_swapped_rom(rom);
    uint64_t output_size = (uint64_t)rom_stat.st_size;
    fclose(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) return ROM_PATCH_ERR_NO_FILE;
    struct stat patch_stat;
    if (fstat(fileno(patch), &patch_stat) != 0) {
        fclose(patch);
        return ROM_PATCH_ERR_INVALID;
    }

    uint8_t header[5];
    if (!rom_patch_read_exact(patch, header, sizeof(header)) ||
        memcmp(header, "PATCH", sizeof(header)) != 0) {
        fclose(patch);
        return ROM_PATCH_ERR_INVALID;
    }
    if (progress) progress(0.05f);

    uint32_t capacity = flashcart_get_rom_write_capacity();
    uint8_t offset_bytes[3];
    while (rom_patch_read_exact(patch, offset_bytes, sizeof(offset_bytes))) {
        if (memcmp(offset_bytes, "EOF", sizeof(offset_bytes)) == 0) {
            int trailing = fgetc(patch);
            if (ferror(patch) || trailing != EOF) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            if (byte_swap && (output_size & 1)) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            if (target_size) *target_size = (uint32_t)output_size;
            if (progress) progress(0.25f);
            fclose(patch);
            return ROM_PATCH_OK;
        }
        uint32_t offset = ((uint32_t)offset_bytes[0] << 16) |
                          ((uint32_t)offset_bytes[1] << 8) |
                          offset_bytes[2];
        uint16_t size;
        if (!rom_patch_read_be16(patch, &size)) {
            fclose(patch);
            return ROM_PATCH_ERR_INVALID;
        }
        if (size == 0) {
            uint16_t length;
            uint8_t byte;
            if (!rom_patch_read_be16(patch, &length) ||
                length == 0 ||
                !rom_patch_read_exact(patch, &byte, 1)) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            if ((uint64_t)offset + length > capacity) {
                fclose(patch);
                return ROM_PATCH_ERR_TOO_LARGE;
            }
            if ((uint64_t)offset + length > output_size) {
                output_size = (uint64_t)offset + length;
            }
        } else {
            if ((uint64_t)offset + size > capacity ||
                fseek(patch, size, SEEK_CUR) != 0) {
                fclose(patch);
                return ((uint64_t)offset + size > capacity)
                    ? ROM_PATCH_ERR_TOO_LARGE
                    : ROM_PATCH_ERR_INVALID;
            }
            if ((uint64_t)offset + size > output_size) {
                output_size = (uint64_t)offset + size;
            }
        }
    }
    fclose(patch);
    return ROM_PATCH_ERR_INVALID;
}

rom_patch_err_t rom_patch_apply_ips(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    uint32_t *target_size
) {
    FILE *rom = fopen(path_get(rom_path), "rb");
    if (!rom) return ROM_PATCH_ERR_NO_FILE;

    struct stat rom_stat;
    if (fstat(fileno(rom), &rom_stat) != 0 || rom_stat.st_size <= 0) {
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    uint32_t rom_write_capacity = flashcart_get_rom_write_capacity();
    if (rom_write_capacity == 0) {
        fclose(rom);
        return ROM_PATCH_ERR_TOO_LARGE;
    }
    bool byte_swap = rom_patch_is_byte_swapped_rom(rom);
    fclose(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) return ROM_PATCH_ERR_NO_FILE;

    uint8_t header[5];
    if (!rom_patch_read_exact(patch, header, sizeof(header)) || memcmp(header, "PATCH", sizeof(header)) != 0) {
        fclose(patch);
        return ROM_PATCH_ERR_INVALID;
    }

    uint8_t record_offset[3];
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    uint64_t output_size = (uint64_t)rom_stat.st_size;
    float last_progress = 0.05f;
    if (progress) progress(0.05f);

    struct stat patch_stat;
    if (fstat(fileno(patch), &patch_stat) != 0 || patch_stat.st_size <= 5) {
        fclose(patch);
        return ROM_PATCH_ERR_INVALID;
    }

    while (rom_patch_read_exact(patch, record_offset, sizeof(record_offset))) {
        if (memcmp(record_offset, "EOF", sizeof(record_offset)) == 0) {
            int trailing = fgetc(patch);
            if (ferror(patch)) {
                fclose(patch);
                return ROM_PATCH_ERR_IO;
            }
            if (trailing != EOF) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            if (byte_swap && (output_size & 1)) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            fclose(patch);
            if (target_size) *target_size = (uint32_t)output_size;
            rom_patch_report_progress(progress, &last_progress, 1.0f);
            return ROM_PATCH_OK;
        }

        uint32_t offset = ((uint32_t)record_offset[0] << 16) |
                          ((uint32_t)record_offset[1] << 8) |
                          record_offset[2];
        uint16_t size;
        if (!rom_patch_read_be16(patch, &size)) {
            fclose(patch);
            return ROM_PATCH_ERR_INVALID;
        }
        if (size == 0) {
            uint16_t rle_size;
            if (!rom_patch_read_be16(patch, &rle_size)) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            uint8_t rle_byte;
            if (rle_size == 0 || !rom_patch_read_exact(patch, &rle_byte, 1) ||
                (uint64_t)offset + rle_size > rom_write_capacity) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            memset(data, rle_byte, sizeof(data));
            if (offset > output_size) {
                uint8_t zero[sizeof(data)] = { 0 };
                uint32_t gap = (uint32_t)(offset - output_size);
                uint32_t zero_offset = (uint32_t)output_size;
                while (gap > 0) {
                    uint32_t chunk = gap < sizeof(zero) ? gap : sizeof(zero);
                    if (!rom_patch_write_source_order_bytes(
                            zero_offset,
                            zero,
                            chunk,
                            byte_swap
                        )) {
                        fclose(patch);
                        return ROM_PATCH_ERR_IO;
                    }
                    zero_offset += chunk;
                    gap -= chunk;
                }
                output_size = offset;
            }
            uint32_t remaining = rle_size;
            uint32_t write_offset = offset;
            while (remaining > 0) {
                uint32_t chunk = remaining < sizeof(data) ? remaining : sizeof(data);
                if (!rom_patch_write_source_order_bytes(
                        write_offset,
                        data,
                        chunk,
                        byte_swap
                    )) {
                    fclose(patch);
                    return ROM_PATCH_ERR_IO;
                }
                write_offset += chunk;
                remaining -= chunk;
            }
            if (offset + rle_size > output_size) output_size = offset + rle_size;
        } else {
            if ((uint64_t)offset + size > rom_write_capacity) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            if (offset > output_size) {
                uint8_t zero[sizeof(data)] = { 0 };
                uint32_t gap = (uint32_t)(offset - output_size);
                uint32_t zero_offset = (uint32_t)output_size;
                while (gap > 0) {
                    uint32_t chunk = gap < sizeof(zero) ? gap : sizeof(zero);
                    if (!rom_patch_write_source_order_bytes(
                            zero_offset,
                            zero,
                            chunk,
                            byte_swap
                        )) {
                        fclose(patch);
                        return ROM_PATCH_ERR_IO;
                    }
                    zero_offset += chunk;
                    gap -= chunk;
                }
                output_size = offset;
            }
            uint32_t remaining = size;
            uint32_t write_offset = offset;
            while (remaining > 0) {
                uint32_t chunk = remaining < sizeof(data) ? remaining : sizeof(data);
                if (!rom_patch_read_exact(patch, data, chunk) ||
                    !rom_patch_write_source_order_bytes(
                        write_offset,
                        data,
                        chunk,
                        byte_swap
                    )) {
                    fclose(patch);
                    return ROM_PATCH_ERR_IO;
                }
                write_offset += chunk;
                remaining -= chunk;
            }
            if (offset + size > output_size) output_size = offset + size;
        }
        long position = ftell(patch);
        if (position >= 0) {
            rom_patch_report_progress(progress, &last_progress, position / (float)patch_stat.st_size);
        }
    }

    fclose(patch);
    rom_patch_report_progress(progress, &last_progress, 1.0f);
    return ROM_PATCH_ERR_INVALID;
}
