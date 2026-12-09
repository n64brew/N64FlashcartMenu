#include <string.h>
#include <sys/stat.h>

#include "internal.h"

static bool bps_crc_read_exact(FILE *patch, uint8_t *data, size_t size, mz_ulong *crc) {
    if (!rom_patch_read_exact(patch, data, size)) return false;
    *crc = mz_crc32(*crc, data, size);
    return true;
}

static bool bps_crc_read_varint(FILE *patch, uint64_t *value, mz_ulong *crc) {
    uint64_t result = 0;
    for (uint64_t shift = 1, i = 0; i < 10; i++, shift <<= 7) {
        uint8_t byte;
        if (!bps_crc_read_exact(patch, &byte, 1, crc)) return false;
        result += (uint64_t)(byte & 0x7F) * shift;
        if (byte & 0x80) {
            *value = result;
            return true;
        }
    }
    return false;
}

static bool bps_crc_relative_offset(FILE *patch, uint64_t *offset, mz_ulong *crc) {
    uint64_t data;
    if (!bps_crc_read_varint(patch, &data, crc)) return false;
    uint64_t distance = data >> 1;
    if (data & 1) {
        if (*offset < distance) return false;
        *offset -= distance;
    } else {
        if (*offset > UINT64_MAX - distance) return false;
        *offset += distance;
    }
    return true;
}

static bool validate_bps_commands(
    FILE *patch,
    long patch_end,
    uint64_t source_size,
    uint64_t target_size,
    mz_ulong *patch_crc
) {
    uint64_t output_offset = 0;
    uint64_t source_relative = 0;
    uint64_t target_relative = 0;

    while (output_offset < target_size) {
        uint64_t command;
        if (!bps_crc_read_varint(patch, &command, patch_crc) || ftell(patch) > patch_end) {
            return false;
        }

        uint64_t length = (command >> 2) + 1;
        unsigned int mode = command & 3;
        if (length > target_size - output_offset) return false;

        if (mode == 2) {
            if (!bps_crc_relative_offset(patch, &source_relative, patch_crc) ||
                source_relative > source_size ||
                length > source_size - source_relative) {
                return false;
            }
            source_relative += length;
        } else if (mode == 3) {
            if (!bps_crc_relative_offset(patch, &target_relative, patch_crc) ||
                target_relative >= output_offset) {
                return false;
            }
            target_relative += length;
        } else if (mode == 1) {
            uint64_t remaining = length;
            uint8_t data[PATCH_COPY_CHUNK_SIZE];
            if (remaining > (uint64_t)(patch_end - ftell(patch))) {
                return false;
            }
            while (remaining > 0) {
                size_t chunk = remaining < sizeof(data) ? (size_t)remaining : sizeof(data);
                if (!bps_crc_read_exact(patch, data, chunk, patch_crc)) return false;
                remaining -= chunk;
            }
        } else if (mode == 0 &&
                   (output_offset > source_size || length > source_size - output_offset)) {
            return false;
        }

        output_offset += length;
    }

    return output_offset == target_size && ftell(patch) == patch_end;
}

rom_patch_err_t rom_patch_preflight_bps(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    rom_patch_bps_validation_t *validation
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
        !rom_patch_read_exact(patch, header, sizeof(header)) || memcmp(header, "BPS1", sizeof(header)) != 0 ||
        !rom_patch_read_varint(patch, &source_size) ||
        !rom_patch_read_varint(patch, &target_size) ||
        !rom_patch_read_varint(patch, &metadata_size) ||
        source_size != (uint64_t)rom_stat.st_size ||
        target_size == 0 ||
        target_size > rom_write_capacity) {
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
        !rom_patch_read_le32(patch, &source_crc) ||
        !rom_patch_read_le32(patch, &target_crc) ||
        !rom_patch_read_le32(patch, &patch_crc)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    if (progress) progress(0.05f);
    uint32_t actual_crc;
    if (!rom_patch_calculate_source_crc32(
            rom,
            source_size,
            byte_swap,
            &actual_crc,
            0.05f,
            0.20f,
            progress
        )) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_IO;
    }
    if (actual_crc != source_crc) {
        uint32_t raw_crc;
        if (byte_swap &&
            rom_patch_calculate_crc32(rom, source_size, &raw_crc) &&
            raw_crc == source_crc) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_UNSUPPORTED;
        }
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_MISMATCH;
    }

    long commands_position = header_end + (long)metadata_size;
    if (fseek(patch, 0, SEEK_SET) != 0 ||
        !rom_patch_read_exact(patch, header, sizeof(header)) ||
        !rom_patch_read_varint(patch, &source_size) ||
        !rom_patch_read_varint(patch, &target_size) ||
        !rom_patch_read_varint(patch, &metadata_size) ||
        fseek(patch, (long)metadata_size, SEEK_CUR) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    mz_ulong calculated_patch_crc = mz_crc32(0, NULL, 0);
    uint8_t crc_data[PATCH_COPY_CHUNK_SIZE];
    if (fseek(patch, 0, SEEK_SET) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    uint64_t prefix_remaining = (uint64_t)commands_position;
    while (prefix_remaining > 0) {
        size_t chunk = prefix_remaining < sizeof(crc_data) ? (size_t)prefix_remaining : sizeof(crc_data);
        if (!bps_crc_read_exact(patch, crc_data, chunk, &calculated_patch_crc)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_IO;
        }
        prefix_remaining -= chunk;
    }
    if (!validate_bps_commands(
            patch,
            (long)patch_stat.st_size - 12,
            source_size,
            target_size,
            &calculated_patch_crc
        ) ||
        !bps_crc_read_exact(patch, crc_data, 8, &calculated_patch_crc) ||
        (uint32_t)calculated_patch_crc != patch_crc) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    if (validation) {
        *validation = (rom_patch_bps_validation_t) {
            .source_size = source_size,
            .target_size = target_size,
            .patch_size = (uint64_t)patch_stat.st_size,
            .metadata_size = metadata_size,
            .commands_position = commands_position,
            .target_crc = target_crc,
            .patch_crc = patch_crc,
            .byte_swap = byte_swap,
        };
    }

    fclose(patch);
    fclose(rom);
    return ROM_PATCH_OK;
}

rom_patch_err_t rom_patch_apply_bps(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    const rom_patch_bps_validation_t *validation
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
        !rom_patch_read_exact(patch, header, sizeof(header)) || memcmp(header, "BPS1", sizeof(header)) != 0 ||
        !rom_patch_read_varint(patch, &source_size) ||
        !rom_patch_read_varint(patch, &target_size) ||
        !rom_patch_read_varint(patch, &metadata_size) ||
        source_size != (uint64_t)rom_stat.st_size ||
        target_size == 0 ||
        target_size > rom_write_capacity) {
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
        !rom_patch_read_le32(patch, &source_crc) ||
        !rom_patch_read_le32(patch, &target_crc) ||
        !rom_patch_read_le32(patch, &patch_crc)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint32_t actual_crc;
    if (validation) {
        if (validation->source_size != source_size ||
            validation->target_size != target_size ||
            validation->patch_size != (uint64_t)patch_stat.st_size ||
            validation->metadata_size != metadata_size ||
            validation->commands_position != header_end + (long)metadata_size ||
            validation->target_crc != target_crc ||
            validation->patch_crc != patch_crc) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        byte_swap = validation->byte_swap;
    } else {
        if (progress) progress(0.05f);
        if (!rom_patch_calculate_crc32(patch, (uint64_t)patch_stat.st_size - 4, &actual_crc) ||
            actual_crc != patch_crc) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        if (!rom_patch_calculate_source_crc32(
                rom,
                source_size,
                byte_swap,
                &actual_crc,
                0.05f,
                0.20f,
                progress
            )) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_IO;
        }
        if (actual_crc != source_crc) {
            uint32_t raw_crc;
            if (byte_swap &&
                rom_patch_calculate_crc32(rom, source_size, &raw_crc) &&
                raw_crc == source_crc) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_UNSUPPORTED;
            }
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_MISMATCH;
        }
    }

    if (fseek(
            patch,
            validation ? validation->commands_position : header_end + (long)metadata_size,
            SEEK_SET
        ) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    rom_patch_output_t output = {
        .crc = mz_crc32(0, NULL, 0),
        .calculate_crc = true,
        .detect_target_order = true,
        .target_size = target_size,
    };
    float last_progress = 0.25f;
    uint64_t source_relative = 0;
    uint64_t target_relative = 0;

    while (output.offset + output.size < target_size) {
        uint64_t command;
        if (!rom_patch_read_varint(patch, &command) || ftell(patch) > patch_stat.st_size - 12) {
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
            if (!rom_patch_relative_offset(patch, &source_relative) ||
                source_relative > source_size ||
                length64 > source_size - source_relative) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            copy_source = source_relative;
            source_relative += length64;
        } else if (mode == 3) {
            if (!rom_patch_relative_offset(patch, &target_relative) ||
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
                if (!rom_patch_read_source_bytes(
                        rom,
                        (uint32_t)copy_source,
                        data,
                        chunk,
                        byte_swap
                    )) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
            } else if (mode == 1) {
                if (!rom_patch_read_exact(patch, data, chunk)) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
            } else {
                if (!rom_patch_output_target_copy(&output, copy_source, remaining, data)) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_IO;
                }
                copy_source += remaining;
                remaining = 0;
                continue;
            }

            if (!rom_patch_output_write(&output, data, chunk)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }

            copy_source += chunk;
            remaining -= chunk;
        }
        rom_patch_report_progress(
            progress,
            &last_progress,
            0.25f + ((output.offset + output.size) / (float)target_size) * 0.75f
        );
    }

    if (!rom_patch_output_flush(&output) ||
        ftell(patch) != patch_stat.st_size - 12 ||
        (uint32_t)output.crc != target_crc) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    fclose(patch);
    fclose(rom);
    rom_patch_report_progress(progress, &last_progress, 1.0f);
    return ROM_PATCH_OK;
}
