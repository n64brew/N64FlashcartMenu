#include <string.h>
#include <sys/stat.h>

#include "internal.h"

static bool write_source_range(
    rom_patch_output_t *output,
    FILE *rom,
    uint64_t offset,
    uint64_t end,
    uint64_t source_size,
    bool byte_swap
) {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    uint8_t zero[sizeof(data)] = { 0 };

    while (offset < end) {
        uint32_t chunk = (uint32_t)(end - offset < sizeof(data) ? end - offset : sizeof(data));
        const uint8_t *source = zero;
        if (offset < source_size) {
            uint32_t source_chunk = (uint32_t)(chunk < source_size - offset ? chunk : source_size - offset);
            if (!rom_patch_read_source_bytes(rom, (uint32_t)offset, data, source_chunk, byte_swap)) {
                return false;
            }
            if (!rom_patch_output_write(output, data, source_chunk)) return false;
            offset += source_chunk;
            continue;
        }
        if (!rom_patch_output_write(output, source, chunk)) return false;
        offset += chunk;
    }
    return true;
}

rom_patch_err_t rom_patch_preflight_ups(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    rom_patch_ups_validation_t *validation,
    uint32_t *target_size_out
) {
    FILE *rom = fopen(path_get(rom_path), "rb");
    if (!rom) return ROM_PATCH_ERR_NO_FILE;
    struct stat rom_stat;
    if (fstat(fileno(rom), &rom_stat) != 0 || rom_stat.st_size <= 0) {
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    uint32_t capacity = flashcart_get_rom_write_capacity();
    bool byte_swap = rom_patch_is_byte_swapped_rom(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) {
        fclose(rom);
        return ROM_PATCH_ERR_NO_FILE;
    }
    struct stat patch_stat;
    uint8_t header[4];
    uint64_t input_size;
    uint64_t output_size;
    if (fstat(fileno(patch), &patch_stat) != 0 ||
        patch_stat.st_size < 20 ||
        !rom_patch_read_exact(patch, header, sizeof(header)) ||
        memcmp(header, "UPS1", sizeof(header)) != 0 ||
        !rom_patch_read_varint(patch, &input_size) ||
        !rom_patch_read_varint(patch, &output_size)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint32_t input_crc;
    uint32_t output_crc;
    uint32_t patch_crc;
    if (fseek(patch, -12L, SEEK_END) != 0 ||
        !rom_patch_read_le32(patch, &input_crc) ||
        !rom_patch_read_le32(patch, &output_crc) ||
        !rom_patch_read_le32(patch, &patch_crc)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if ((uint64_t)rom_stat.st_size != input_size &&
        (uint64_t)rom_stat.st_size != output_size) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_MISMATCH;
    }

    if (progress) progress(0.05f);
    uint32_t actual_crc;
    if (!rom_patch_calculate_crc32(patch, (uint64_t)patch_stat.st_size - 4, &actual_crc) ||
        actual_crc != patch_crc ||
        !rom_patch_calculate_source_crc32(
            rom,
            (uint64_t)rom_stat.st_size,
            byte_swap,
            &actual_crc,
            0.05f,
            0.20f,
            progress
        )) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint64_t target_size;
    uint32_t raw_source_crc = 0;
    bool raw_source_match = byte_swap &&
                            rom_patch_calculate_crc32(rom, (uint64_t)rom_stat.st_size, &raw_source_crc) &&
                            (((uint64_t)rom_stat.st_size == input_size && raw_source_crc == input_crc) ||
                             ((uint64_t)rom_stat.st_size == output_size && raw_source_crc == output_crc));
    if (raw_source_match) {
        actual_crc = raw_source_crc;
        byte_swap = false;
    }

    uint32_t expected_target_crc;
    if ((uint64_t)rom_stat.st_size == input_size && actual_crc == input_crc) {
        target_size = output_size;
        expected_target_crc = output_crc;
    } else if ((uint64_t)rom_stat.st_size == output_size && actual_crc == output_crc) {
        target_size = input_size;
        expected_target_crc = input_crc;
    } else {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_MISMATCH;
    }
    if (target_size == 0 || target_size > capacity) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_TOO_LARGE;
    }

    if (validation) {
        *validation = (rom_patch_ups_validation_t) {
            .source_size = (uint64_t)rom_stat.st_size,
            .target_size = target_size,
            .patch_size = (uint64_t)patch_stat.st_size,
            .input_size = input_size,
            .output_size = output_size,
            .expected_target_crc = expected_target_crc,
            .patch_crc = patch_crc,
            .byte_swap = byte_swap,
        };
    }
    if (target_size_out) *target_size_out = (uint32_t)target_size;

    fclose(patch);
    fclose(rom);
    return ROM_PATCH_OK;
}

rom_patch_err_t rom_patch_apply_ups(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    const rom_patch_ups_validation_t *validation,
    uint32_t *target_size_out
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
    uint64_t input_size;
    uint64_t output_size;
    if (fstat(fileno(patch), &patch_stat) != 0 || patch_stat.st_size < 20 ||
        !rom_patch_read_exact(patch, header, sizeof(header)) || memcmp(header, "UPS1", sizeof(header)) != 0 ||
        !rom_patch_read_varint(patch, &input_size) ||
        !rom_patch_read_varint(patch, &output_size)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint32_t input_crc;
    uint32_t output_crc;
    uint32_t patch_crc;
    if (fseek(patch, -12L, SEEK_END) != 0 ||
        !rom_patch_read_le32(patch, &input_crc) ||
        !rom_patch_read_le32(patch, &output_crc) ||
        !rom_patch_read_le32(patch, &patch_crc)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (validation &&
        validation->source_size != (uint64_t)rom_stat.st_size) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_MISMATCH;
    }
    if (!validation &&
        (uint64_t)rom_stat.st_size != input_size &&
        (uint64_t)rom_stat.st_size != output_size) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_MISMATCH;
    }

    uint32_t source_crc;

    uint32_t expected_target_crc = validation ? validation->expected_target_crc : 0;
    uint64_t source_size = (uint64_t)rom_stat.st_size;
    uint64_t target_size = validation ? validation->target_size : 0;
    if (validation) {
        if (validation->source_size != source_size ||
            validation->patch_size != (uint64_t)patch_stat.st_size ||
            validation->input_size != input_size ||
            validation->output_size != output_size ||
            validation->patch_crc != patch_crc ||
            validation->target_size == 0 ||
            validation->target_size > rom_write_capacity) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        byte_swap = validation->byte_swap;
    } else {
        if (progress) progress(0.05f);
        if (!rom_patch_calculate_crc32(patch, (uint64_t)patch_stat.st_size - 4, &source_crc) ||
            source_crc != patch_crc) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        if (!rom_patch_calculate_source_crc32(
                rom,
                source_size,
                byte_swap,
                &source_crc,
                0.05f,
                0.20f,
                progress
            )) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        uint32_t raw_source_crc = 0;
        bool raw_source_match = byte_swap &&
                                rom_patch_calculate_crc32(rom, source_size, &raw_source_crc) &&
                                ((source_size == input_size && raw_source_crc == input_crc) ||
                                 (source_size == output_size && raw_source_crc == output_crc));
        if (raw_source_match) {
            source_crc = raw_source_crc;
            byte_swap = false;
        }
        if (source_size == input_size && source_crc == input_crc) {
            target_size = output_size;
            expected_target_crc = output_crc;
        } else if (source_size == output_size && source_crc == output_crc) {
            target_size = input_size;
            expected_target_crc = input_crc;
        } else {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_MISMATCH;
        }
    }

    if (target_size == 0 || target_size > rom_write_capacity) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (fseek(patch, 0, SEEK_SET) != 0 ||
        !rom_patch_read_exact(patch, header, sizeof(header)) ||
        !rom_patch_read_varint(patch, &input_size) ||
        !rom_patch_read_varint(patch, &output_size)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    rom_patch_output_t output = {
        .crc = mz_crc32(0, NULL, 0),
        .calculate_crc = true,
        .detect_target_order = true,
        .target_size = target_size,
    };
    float last_progress = 0.25f;
    uint64_t cursor = 0;
    uint64_t declared_max_size = input_size > output_size ? input_size : output_size;
    long patch_end = patch_stat.st_size - 12;
    uint8_t xor_data[2 * 1024];
    uint8_t source_data[sizeof(xor_data)] = { 0 };

    while (ftell(patch) < patch_end) {
        uint64_t skip;
        if (!rom_patch_read_varint(patch, &skip) || cursor > declared_max_size || skip > declared_max_size - cursor) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        uint64_t changed = cursor + skip;
        uint64_t emitted_end = changed < target_size ? changed : target_size;
        if (!write_source_range(&output, rom, cursor, emitted_end, source_size, byte_swap)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_IO;
        }
        cursor = changed;

        bool run_finished = false;
        while (!run_finished) {
            size_t xor_count = 0;
            while (xor_count < sizeof(xor_data)) {
                if (ftell(patch) >= patch_end) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
                int xor_byte = fgetc(patch);
                if (xor_byte == EOF) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
                if (xor_byte == 0) {
                    run_finished = true;
                    break;
                }
                xor_data[xor_count++] = (uint8_t)xor_byte;
            }

            if (xor_count == 0) continue;
            if (cursor > declared_max_size || xor_count > declared_max_size - cursor) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }

            memset(source_data, 0, xor_count);
            if (cursor < source_size) {
                uint32_t source_count = (uint32_t)(xor_count < source_size - cursor
                    ? xor_count
                    : source_size - cursor);
                if (!rom_patch_read_source_bytes(
                        rom,
                        (uint32_t)cursor,
                        source_data,
                        source_count,
                        byte_swap
                    )) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_INVALID;
                }
            }

            uint32_t emit_count = (uint32_t)(cursor < target_size
                ? (xor_count < target_size - cursor ? xor_count : target_size - cursor)
                : 0);
            if (emit_count > 0) {
                for (size_t i = 0; i < emit_count; i++) {
                    source_data[i] ^= xor_data[i];
                }
                if (!rom_patch_output_write(&output, source_data, emit_count)) {
                    fclose(patch);
                    fclose(rom);
                    return ROM_PATCH_ERR_IO;
                }
            }
            cursor += xor_count;
        }
        if (cursor < target_size) {
            uint8_t unchanged = 0;
            if (cursor < source_size &&
                !rom_patch_read_source_bytes(rom, (uint32_t)cursor, &unchanged, 1, byte_swap)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
            if (!rom_patch_output_write(&output, &unchanged, 1)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
        }
        cursor++;
        long position = ftell(patch);
        rom_patch_report_progress(
            progress,
            &last_progress,
            0.25f + (((position < patch_end ? position : patch_end) /
                      (float)patch_end) * 0.74f)
        );
    }

    if ((cursor < target_size &&
         !write_source_range(&output, rom, cursor, target_size, source_size, byte_swap)) ||
        !rom_patch_output_flush(&output) ||
        (uint32_t)output.crc != expected_target_crc) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    fclose(patch);
    fclose(rom);
    if (target_size_out) *target_size_out = (uint32_t)target_size;
    rom_patch_report_progress(progress, &last_progress, 1.0f);
    return ROM_PATCH_OK;
}
