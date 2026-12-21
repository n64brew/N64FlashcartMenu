#include <string.h>
#include <sys/stat.h>

#include "internal.h"

static uint32_t read_le32_bytes(const uint8_t *bytes) {
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

static rom_patch_err_t validate_n64_header(
    FILE *rom,
    bool byte_swap,
    const uint8_t *patch_header
) {
    if ((patch_header[57] == 0 && !byte_swap) ||
        (patch_header[57] == 1 && byte_swap) ||
        patch_header[57] > 1) {
        return ROM_PATCH_ERR_INVALID;
    }

    uint8_t source_header[64];
    if (!rom_patch_read_source_bytes(rom, 0, source_header, sizeof(source_header), byte_swap)) {
        return ROM_PATCH_ERR_INVALID;
    }

    if (memcmp(patch_header + 58, source_header + 0x3C, 2) != 0 ||
        patch_header[60] != source_header[0x3E] ||
        memcmp(patch_header + 61, source_header + 0x10, 8) != 0) {
        return ROM_PATCH_ERR_INVALID;
    }
    return ROM_PATCH_OK;
}

rom_patch_err_t rom_patch_preflight_aps(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    uint32_t *target_size_out
) {
    FILE *rom = fopen(path_get(rom_path), "rb");
    if (!rom) return ROM_PATCH_ERR_NO_FILE;
    struct stat rom_stat;
    if (fstat(fileno(rom), &rom_stat) != 0 || rom_stat.st_size <= 0) {
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    bool source_byte_swap = rom_patch_is_byte_swapped_rom(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) {
        fclose(rom);
        return ROM_PATCH_ERR_NO_FILE;
    }
    struct stat patch_stat;
    uint8_t header[78];
    if (fstat(fileno(patch), &patch_stat) != 0 ||
        patch_stat.st_size < 57 ||
        !rom_patch_read_exact(patch, header, 57) ||
        memcmp(header, "APS10", 5) != 0 ||
        header[6] != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (progress) progress(0.05f);

    uint32_t target_size;
    bool patch_byte_swap = source_byte_swap;
    if (header[5] == 0) {
        if (!rom_patch_read_exact(patch, header + 57, 4)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        target_size = read_le32_bytes(header + 57);
    } else if (header[5] == 1) {
        if (!rom_patch_read_exact(patch, header + 57, 21)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        patch_byte_swap = (header[57] == 0);
        rom_patch_err_t err = validate_n64_header(rom, source_byte_swap, header);
        if (err != ROM_PATCH_OK) {
            fclose(patch);
            fclose(rom);
            return err == ROM_PATCH_ERR_INVALID ? ROM_PATCH_ERR_MISMATCH : err;
        }
        target_size = read_le32_bytes(header + 74);
    } else {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_UNSUPPORTED;
    }

    uint32_t capacity = flashcart_get_rom_write_capacity();
    if (target_size < 4096 ||
        (patch_byte_swap && (target_size & 1))) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (target_size > (uint32_t)rom_stat.st_size && target_size > capacity) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_TOO_LARGE;
    }
    while (true) {
        uint8_t offset_bytes[4];
        size_t read = fread(offset_bytes, 1, sizeof(offset_bytes), patch);
        if (read == 0) {
            if (ferror(patch)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
            break;
        }
        if (read != sizeof(offset_bytes)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        uint32_t offset = read_le32_bytes(offset_bytes);
        int length_byte = fgetc(patch);
        if (length_byte == EOF || (uint64_t)offset >= target_size) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        uint32_t length = (uint8_t)length_byte;
        if (length == 0) {
            uint8_t rle[2];
            if (!rom_patch_read_exact(patch, rle, sizeof(rle)) || rle[1] == 0) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            length = rle[1];
        } else {
            long position = ftell(patch);
            if (position < 0 ||
                length > (uint64_t)(patch_stat.st_size - position) ||
                fseek(patch, length, SEEK_CUR) != 0) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
        }
        if ((uint64_t)offset + length > target_size ||
            (uint64_t)offset + length > capacity) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_TOO_LARGE;
        }
    }

    fclose(patch);
    fclose(rom);
    if (target_size_out) *target_size_out = target_size;
    if (progress) progress(0.25f);
    return ROM_PATCH_OK;
}

rom_patch_err_t rom_patch_apply_aps(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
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
    bool source_byte_swap = rom_patch_is_byte_swapped_rom(rom);

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) {
        fclose(rom);
        return ROM_PATCH_ERR_NO_FILE;
    }

    struct stat patch_stat;
    uint8_t header[78];
    if (fstat(fileno(patch), &patch_stat) != 0 ||
        patch_stat.st_size < 57 ||
        !rom_patch_read_exact(patch, header, 57) ||
        memcmp(header, "APS10", 5) != 0 ||
        header[6] != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }

    uint32_t target_size;
    bool patch_byte_swap = source_byte_swap;
    if (header[5] == 0) {
        if (!rom_patch_read_exact(patch, header + 57, 4)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        target_size = read_le32_bytes(header + 57);
    } else if (header[5] == 1) {
        if (!rom_patch_read_exact(patch, header + 57, 21)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        patch_byte_swap = (header[57] == 0);
        rom_patch_err_t header_err = validate_n64_header(rom, source_byte_swap, header);
        if (header_err != ROM_PATCH_OK) {
            fclose(patch);
            fclose(rom);
            return header_err;
        }
        target_size = read_le32_bytes(header + 74);
    } else {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_UNSUPPORTED;
    }

    if (target_size < 4096) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (patch_byte_swap && (target_size & 1)) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (progress) progress(0.05f);

    if (target_size > (uint32_t)rom_stat.st_size) {
        if ((uint32_t)rom_stat.st_size >= rom_write_capacity ||
            target_size > rom_write_capacity) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_TOO_LARGE;
        }
        uint8_t zero[PATCH_COPY_CHUNK_SIZE] = { 0 };
        uint32_t offset = (uint32_t)rom_stat.st_size;
        while (offset < target_size) {
            uint32_t chunk = target_size - offset < sizeof(zero)
                ? target_size - offset
                : sizeof(zero);
            if (flashcart_overwrite_rom(offset, zero, chunk) != FLASHCART_OK) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
            offset += chunk;
        }
    }

    float last_progress = 0.05f;
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    while (true) {
        uint8_t offset_bytes[4];
        size_t read = fread(offset_bytes, 1, sizeof(offset_bytes), patch);
        if (read == 0) {
            if (ferror(patch)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
            break;
        }
        if (read != sizeof(offset_bytes)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        uint32_t offset = read_le32_bytes(offset_bytes);
        int length_byte = fgetc(patch);
        if (length_byte == EOF || (uint64_t)offset >= target_size || offset >= rom_write_capacity) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        uint32_t length = (uint8_t)length_byte;
        if (length == 0) {
            uint8_t rle[2];
            if (!rom_patch_read_exact(patch, rle, sizeof(rle)) || rle[1] == 0) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            length = rle[1];
            memset(data, rle[0], length);
            if ((uint64_t)offset + length > target_size ||
                (uint64_t)offset + length > rom_write_capacity ||
                !rom_patch_write_source_order_bytes(
                    offset,
                    data,
                    length,
                    patch_byte_swap
                )) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
        } else {
            if ((uint64_t)offset + length > target_size ||
                (uint64_t)offset + length > rom_write_capacity ||
                !rom_patch_read_exact(patch, data, length)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            if (!rom_patch_write_source_order_bytes(offset, data, length, patch_byte_swap)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
        }

        long position = ftell(patch);
        if (position >= 0) {
            rom_patch_report_progress(
                progress,
                &last_progress,
                position / (float)patch_stat.st_size
            );
        }
    }

    fclose(patch);
    fclose(rom);
    if (target_size_out) *target_size_out = target_size;
    rom_patch_report_progress(progress, &last_progress, 1.0f);
    return ROM_PATCH_OK;
}
