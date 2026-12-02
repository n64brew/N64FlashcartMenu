#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "rom_patch_info.h"
#include "../flashcart/flashcart.h"

#define PATCH_COPY_CHUNK_SIZE (4 * 1024)

static bool read_exact(FILE *file, void *buffer, size_t size) {
    return fread(buffer, 1, size, file) == size;
}

static bool read_be16(FILE *file, uint16_t *value) {
    uint8_t bytes[2];
    if (!read_exact(file, bytes, sizeof(bytes))) return false;
    *value = ((uint16_t)bytes[0] << 8) | bytes[1];
    return true;
}

rom_patch_err_t rom_patch_apply_ips(path_t *rom_path, path_t *patch_path) {
    FILE *rom = fopen(path_get(rom_path), "rb");
    if (!rom) return ROM_PATCH_ERR_NO_FILE;

    struct stat rom_stat;
    if (fstat(fileno(rom), &rom_stat) != 0 || rom_stat.st_size <= 0) {
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (rom_stat.st_size > (off_t)(78 * 1024 * 1024)) {
        fclose(rom);
        return ROM_PATCH_ERR_TOO_LARGE;
    }
    fclose(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) return ROM_PATCH_ERR_NO_FILE;

    uint8_t header[5];
    if (!read_exact(patch, header, sizeof(header)) || memcmp(header, "PATCH", 5) != 0) {
        fclose(patch);
        return ROM_PATCH_ERR_INVALID;
    }

    uint8_t record_offset[3];
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    while (read_exact(patch, record_offset, sizeof(record_offset))) {
        if (memcmp(record_offset, "EOF", 3) == 0) {
            fclose(patch);
            return ROM_PATCH_OK;
        }

        uint32_t offset = ((uint32_t)record_offset[0] << 16) |
                          ((uint32_t)record_offset[1] << 8) |
                          record_offset[2];
        uint16_t size;
        if (!read_be16(patch, &size)) {
            fclose(patch);
            return ROM_PATCH_ERR_INVALID;
        }
        if (size == 0) {
            uint16_t rle_size;
            if (!read_be16(patch, &rle_size)) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            uint8_t rle_byte;
            if (rle_size == 0 || !read_exact(patch, &rle_byte, 1) ||
                (uint64_t)offset + rle_size > (uint64_t)rom_stat.st_size) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            memset(data, rle_byte, sizeof(data));
            uint32_t remaining = rle_size;
            uint32_t write_offset = offset;
            while (remaining > 0) {
                uint32_t chunk = remaining < sizeof(data) ? remaining : sizeof(data);
                if (flashcart_overwrite_rom(write_offset, data, chunk) != FLASHCART_OK) {
                    fclose(patch);
                    return ROM_PATCH_ERR_IO;
                }
                write_offset += chunk;
                remaining -= chunk;
            }
        } else {
            if ((uint64_t)offset + size > (uint64_t)rom_stat.st_size) {
                fclose(patch);
                return ROM_PATCH_ERR_INVALID;
            }
            uint32_t remaining = size;
            uint32_t write_offset = offset;
            while (remaining > 0) {
                uint32_t chunk = remaining < sizeof(data) ? remaining : sizeof(data);
                if (!read_exact(patch, data, chunk)) {
                    fclose(patch);
                    return ROM_PATCH_ERR_INVALID;
                }
                if (flashcart_overwrite_rom(write_offset, data, chunk) != FLASHCART_OK) {
                    fclose(patch);
                    return ROM_PATCH_ERR_IO;
                }
                write_offset += chunk;
                remaining -= chunk;
            }
        }
    }

    fclose(patch);
    return ROM_PATCH_ERR_INVALID;
}
