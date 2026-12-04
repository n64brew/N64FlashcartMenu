#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <miniz.h>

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

static bool read_le32(FILE *file, uint32_t *value) {
    uint8_t bytes[4];
    if (!read_exact(file, bytes, sizeof(bytes))) return false;
    *value = (uint32_t)bytes[0] |
             ((uint32_t)bytes[1] << 8) |
             ((uint32_t)bytes[2] << 16) |
             ((uint32_t)bytes[3] << 24);
    return true;
}

static bool read_varint(FILE *file, uint64_t *value) {
    uint64_t result = 0;
    uint64_t shift = 1;

    for (unsigned int i = 0; i < 10; i++) {
        int byte = fgetc(file);
        if (byte == EOF) return false;

        uint64_t payload = (uint64_t)(byte & 0x7F);
        if (payload > (UINT64_MAX - result) / shift) return false;
        result += payload * shift;

        if (byte & 0x80) {
            *value = result;
            return true;
        }

        if (shift > UINT64_MAX / 128) return false;
        shift *= 128;
        if (shift > UINT64_MAX - result) return false;
        result += shift;
    }

    return false;
}

static bool calculate_crc32(FILE *file, uint64_t size, uint32_t *crc) {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    mz_ulong value = mz_crc32(0, NULL, 0);

    if (fseek(file, 0, SEEK_SET) != 0) return false;
    while (size > 0) {
        size_t chunk = (size_t)(size < sizeof(data) ? size : sizeof(data));
        if (!read_exact(file, data, chunk)) return false;
        value = mz_crc32(value, data, chunk);
        size -= chunk;
    }

    *crc = (uint32_t)value;
    return true;
}

static bool relative_offset(FILE *patch, uint64_t *offset) {
    uint64_t encoded;
    if (!read_varint(patch, &encoded)) return false;

    uint64_t distance = encoded >> 1;
    if (encoded & 1) {
        if (distance > *offset) return false;
        *offset -= distance;
    } else {
        if (*offset > UINT64_MAX - distance) return false;
        *offset += distance;
    }
    return true;
}

static void bps_report_progress(rom_patch_progress_callback_t *progress, float *last_progress, float value) {
    if (!progress || ((value < 1.0f) && (value - *last_progress < 0.01f))) return;
    *last_progress = value;
    progress(value);
}

static bool is_byte_swapped_rom(FILE *rom) {
    uint8_t header[4];
    if (fseek(rom, 0, SEEK_SET) != 0 || !read_exact(rom, header, sizeof(header))) return false;
    return header[0] == 0x37 && header[1] == 0x80 &&
           header[2] == 0x40 && header[3] == 0x12;
}

static bool read_bps_source_bytes(FILE *rom, uint32_t offset, uint8_t *data, uint32_t data_size, bool byte_swap) {
    if (!byte_swap) {
        return fseek(rom, (long)offset, SEEK_SET) == 0 && read_exact(rom, data, data_size);
    }

    if (offset & 1) {
        if (fseek(rom, (long)(offset - 1), SEEK_SET) != 0 || !read_exact(rom, data, 1)) return false;
        offset++;
        data++;
        data_size--;
    }

    uint32_t pair_bytes = data_size & ~1u;
    if (pair_bytes > 0) {
        if (fseek(rom, (long)offset, SEEK_SET) != 0 || !read_exact(rom, data, pair_bytes)) return false;
        for (uint32_t i = 0; i < pair_bytes; i += 2) {
            uint8_t byte = data[i];
            data[i] = data[i + 1];
            data[i + 1] = byte;
        }
        offset += pair_bytes;
        data += pair_bytes;
        data_size -= pair_bytes;
    }

    return data_size == 0 ||
           (fseek(rom, (long)(offset + 1), SEEK_SET) == 0 && read_exact(rom, data, 1));
}

static bool calculate_bps_source_crc32(FILE *rom, uint64_t size, bool byte_swap, uint32_t *crc, rom_patch_progress_callback_t *progress) {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    mz_ulong value = mz_crc32(0, NULL, 0);
    uint64_t offset = 0;
    float last_progress = 0.05f;

    while (offset < size) {
        uint32_t chunk = (uint32_t)(size - offset < sizeof(data) ? size - offset : sizeof(data));
        if (!read_bps_source_bytes(rom, (uint32_t)offset, data, chunk, byte_swap)) return false;
        value = mz_crc32(value, data, chunk);
        offset += chunk;
        bps_report_progress(progress, &last_progress, 0.05f + (offset / (float)size) * 0.20f);
    }

    *crc = (uint32_t)value;
    return true;
}

typedef struct {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    uint64_t offset;
    uint32_t size;
    mz_ulong crc;
} bps_output_t;

static bool bps_output_flush(bps_output_t *output) {
    if (output->size == 0) return true;
    if (flashcart_overwrite_rom((uint32_t)output->offset, output->data, output->size) != FLASHCART_OK) {
        return false;
    }
    output->offset += output->size;
    output->size = 0;
    return true;
}

static bool bps_output_write(bps_output_t *output, const uint8_t *data, uint32_t data_size) {
    while (data_size > 0) {
        uint32_t space = sizeof(output->data) - output->size;
        uint32_t chunk = data_size < space ? data_size : space;
        output->crc = mz_crc32(output->crc, data, chunk);
        memmove(output->data + output->size, data, chunk);
        output->size += chunk;
        data += chunk;
        data_size -= chunk;
        if (output->size == sizeof(output->data) && !bps_output_flush(output)) return false;
    }
    return true;
}

static bool bps_output_target_copy(bps_output_t *output, uint64_t source_offset, uint32_t data_size, uint8_t *scratch) {
    while (data_size > 0) {
        uint64_t output_offset = output->offset + output->size;
        uint64_t buffered_end = output->offset + output->size;
        uint32_t chunk;

        if (source_offset >= output->offset && source_offset < buffered_end) {
            chunk = (uint32_t)(data_size < buffered_end - source_offset
                ? data_size
                : buffered_end - source_offset);
            uint32_t available = sizeof(output->data) - output->size;
            if (chunk > available) chunk = available;
            if (!bps_output_write(output, output->data + (source_offset - output->offset), chunk)) return false;
        } else {
            chunk = data_size < PATCH_COPY_CHUNK_SIZE ? data_size : PATCH_COPY_CHUNK_SIZE;
            uint64_t distance = output_offset - source_offset;
            if (chunk > distance) chunk = (uint32_t)distance;
            if (source_offset < output->offset && chunk > output->offset - source_offset) {
                chunk = (uint32_t)(output->offset - source_offset);
            }
            if (chunk == 0 ||
                flashcart_read_rom((uint32_t)source_offset, scratch, chunk) != FLASHCART_OK ||
                !bps_output_write(output, scratch, chunk)) {
                return false;
            }
        }

        source_offset += chunk;
        data_size -= chunk;
    }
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

rom_patch_err_t rom_patch_apply_bps(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress) {
    FILE *rom = fopen(path_get(rom_path), "rb");
    if (!rom) {
        return ROM_PATCH_ERR_NO_FILE;
    }

    struct stat rom_stat;
    if (fstat(fileno(rom), &rom_stat) != 0 || rom_stat.st_size <= 0) {
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (rom_stat.st_size > (off_t)(78 * 1024 * 1024)) {
        fclose(rom);
        return ROM_PATCH_ERR_TOO_LARGE;
    }
    bool byte_swap = is_byte_swapped_rom(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) {
        fclose(rom);
        return ROM_PATCH_ERR_NO_FILE;
    }

    struct stat patch_stat;
    uint8_t header[4];
    uint64_t source_size;
    uint64_t target_size;
    uint64_t metadata_size;
    if (fstat(fileno(patch), &patch_stat) != 0 || patch_stat.st_size < 16 ||
        !read_exact(patch, header, sizeof(header)) || memcmp(header, "BPS1", sizeof(header)) != 0 ||
        !read_varint(patch, &source_size) ||
        !read_varint(patch, &target_size) ||
        !read_varint(patch, &metadata_size) ||
        source_size != (uint64_t)rom_stat.st_size ||
        target_size == 0 ||
        target_size > (78 * 1024 * 1024)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    long header_end = ftell(patch);
    if (header_end < 0 ||
        metadata_size > (uint64_t)(patch_stat.st_size - header_end - 12) ||
        fseek(patch, (long)metadata_size, SEEK_CUR) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint32_t source_crc;
    uint32_t target_crc;
    uint32_t patch_crc;
    if (fseek(patch, -12L, SEEK_END) != 0 ||
        !read_le32(patch, &source_crc) ||
        !read_le32(patch, &target_crc) ||
        !read_le32(patch, &patch_crc)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint32_t actual_crc;
    if (progress) progress(0.0f);
    if (!calculate_crc32(patch, (uint64_t)patch_stat.st_size - 4, &actual_crc) ||
        actual_crc != patch_crc ||
        !calculate_bps_source_crc32(rom, source_size, byte_swap, &actual_crc, progress) ||
        actual_crc != source_crc) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    if (fseek(patch, 0, SEEK_SET) != 0 ||
        !read_exact(patch, header, sizeof(header)) ||
        !read_varint(patch, &source_size) ||
        !read_varint(patch, &target_size) ||
        !read_varint(patch, &metadata_size) ||
        fseek(patch, (long)metadata_size, SEEK_CUR) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    bps_output_t output = {
        .crc = mz_crc32(0, NULL, 0),
    };
    float last_progress = 0.25f;
    uint64_t source_relative = 0;
    uint64_t target_relative = 0;

    while (output.offset + output.size < target_size) {
        uint64_t command;
        if (!read_varint(patch, &command) || ftell(patch) > patch_stat.st_size - 12) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        uint64_t length64 = (command >> 2) + 1;
        unsigned int mode = command & 3;
        uint64_t output_offset = output.offset + output.size;
        if (length64 > target_size - output_offset) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        uint32_t remaining = (uint32_t)length64;
        uint64_t copy_source = output_offset;

        if (mode == 2) {
            if (!relative_offset(patch, &source_relative) ||
                source_relative > source_size ||
                length64 > source_size - source_relative) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            copy_source = source_relative;
            source_relative += length64;
        } else if (mode == 3) {
            if (!relative_offset(patch, &target_relative) ||
                target_relative >= output_offset) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            copy_source = target_relative;
            target_relative += length64;
        } else if (mode == 0 && (copy_source > source_size || length64 > source_size - copy_source)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        while (remaining > 0) {
            uint32_t chunk = remaining < sizeof(data) ? remaining : sizeof(data);
            if (mode == 3) {
                uint32_t distance = (uint32_t)(output_offset - copy_source);
                if (chunk > distance) chunk = distance;
            }

            if (mode == 0 || mode == 2) {
                if (!read_bps_source_bytes(rom, (uint32_t)copy_source, data, chunk, byte_swap)) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
            } else if (mode == 1) {
                if (!read_exact(patch, data, chunk)) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
            } else {
                if (!bps_output_target_copy(&output, copy_source, remaining, data)) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_IO;
                }
                copy_source += remaining;
                remaining = 0;
                continue;
            }

            if (!bps_output_write(&output, data, chunk)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }

            copy_source += chunk;
            remaining -= chunk;
        }
        bps_report_progress(
            progress,
            &last_progress,
            0.25f + ((output.offset + output.size) / (float)target_size) * 0.75f
        );
    }
    if (!bps_output_flush(&output) ||
        ftell(patch) != patch_stat.st_size - 12 ||
        (uint32_t)output.crc != target_crc) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    fclose(patch);
    fclose(rom);
    bps_report_progress(progress, &last_progress, 1.0f);
    return ROM_PATCH_OK;
}
