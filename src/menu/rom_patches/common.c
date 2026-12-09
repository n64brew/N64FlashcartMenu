#include <string.h>

#include "internal.h"

bool rom_patch_read_exact(FILE *file, void *buffer, size_t size) {
    return fread(buffer, 1, size, file) == size;
}

bool rom_patch_read_be16(FILE *file, uint16_t *value) {
    uint8_t bytes[2];
    if (!rom_patch_read_exact(file, bytes, sizeof(bytes))) return false;
    *value = ((uint16_t)bytes[0] << 8) | bytes[1];
    return true;
}

bool rom_patch_read_le32(FILE *file, uint32_t *value) {
    uint8_t bytes[4];
    if (!rom_patch_read_exact(file, bytes, sizeof(bytes))) return false;
    *value = (uint32_t)bytes[0] |
             ((uint32_t)bytes[1] << 8) |
             ((uint32_t)bytes[2] << 16) |
             ((uint32_t)bytes[3] << 24);
    return true;
}

bool rom_patch_read_varint(FILE *file, uint64_t *value) {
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

bool rom_patch_read_be_varint(FILE *file, uint64_t *value) {
    uint64_t result = 0;

    for (unsigned int i = 0; i < 10; i++) {
        int byte = fgetc(file);
        if (byte == EOF || result > (UINT64_MAX >> 7)) return false;
        result = (result << 7) | (uint64_t)(byte & 0x7F);
        if (!(byte & 0x80)) {
            *value = result;
            return true;
        }
    }

    return false;
}

bool rom_patch_relative_offset(FILE *patch, uint64_t *offset) {
    uint64_t encoded;
    if (!rom_patch_read_varint(patch, &encoded)) return false;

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

void rom_patch_report_progress(rom_patch_progress_callback_t *progress, float *last_progress, float value) {
    if (!progress || ((value < 1.0f) && (value - *last_progress < 0.01f))) return;
    *last_progress = value;
    progress(value);
}

bool rom_patch_is_byte_swapped_rom(FILE *rom) {
    uint8_t header[4];
    if (fseek(rom, 0, SEEK_SET) != 0 || !rom_patch_read_exact(rom, header, sizeof(header))) return false;
    return header[0] == 0x37 && header[1] == 0x80 &&
           header[2] == 0x40 && header[3] == 0x12;
}

bool rom_patch_read_source_bytes(
    FILE *rom,
    uint32_t offset,
    uint8_t *data,
    uint32_t data_size,
    bool byte_swap
) {
    if (!byte_swap) {
        return fseek(rom, (long)offset, SEEK_SET) == 0 && rom_patch_read_exact(rom, data, data_size);
    }

    if (offset & 1) {
        if (fseek(rom, (long)(offset - 1), SEEK_SET) != 0 || !rom_patch_read_exact(rom, data, 1)) return false;
        offset++;
        data++;
        data_size--;
    }

    uint32_t pair_bytes = data_size & ~1u;
    if (pair_bytes > 0) {
        if (fseek(rom, (long)offset, SEEK_SET) != 0 || !rom_patch_read_exact(rom, data, pair_bytes)) return false;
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
           (fseek(rom, (long)(offset + 1), SEEK_SET) == 0 && rom_patch_read_exact(rom, data, 1));
}

bool rom_patch_calculate_crc32(FILE *file, uint64_t size, uint32_t *crc) {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    mz_ulong value = mz_crc32(0, NULL, 0);

    if (fseek(file, 0, SEEK_SET) != 0) return false;
    while (size > 0) {
        size_t chunk = (size_t)(size < sizeof(data) ? size : sizeof(data));
        if (!rom_patch_read_exact(file, data, chunk)) return false;
        value = mz_crc32(value, data, chunk);
        size -= chunk;
    }

    *crc = (uint32_t)value;
    return true;
}

bool rom_patch_calculate_source_crc32(
    FILE *rom,
    uint64_t size,
    bool byte_swap,
    uint32_t *crc,
    float progress_start,
    float progress_range,
    rom_patch_progress_callback_t *progress
) {
    uint8_t data[PATCH_COPY_CHUNK_SIZE];
    mz_ulong value = mz_crc32(0, NULL, 0);
    uint64_t offset = 0;
    float last_progress = progress_start;

    while (offset < size) {
        uint32_t chunk = (uint32_t)(size - offset < sizeof(data) ? size - offset : sizeof(data));
        if (!rom_patch_read_source_bytes(rom, (uint32_t)offset, data, chunk, byte_swap)) return false;
        value = mz_crc32(value, data, chunk);
        offset += chunk;
        rom_patch_report_progress(
            progress,
            &last_progress,
            progress_start + (offset / (float)size) * progress_range
        );
    }

    *crc = (uint32_t)value;
    return true;
}

bool rom_patch_output_flush(rom_patch_output_t *output) {
    if (output->size == 0) return true;
    if (output->detect_target_order && output->offset == 0) {
        if (output->size < 4) return false;
        if (output->data[0] == 0x37 && output->data[1] == 0x80 &&
            output->data[2] == 0x40 && output->data[3] == 0x12) {
            if (output->target_size & 1) return false;
            output->byte_swap = true;
        } else if (output->data[0] != 0x80 || output->data[1] != 0x37 ||
                   output->data[2] != 0x12 || output->data[3] != 0x40) {
            return false;
        }
        output->detect_target_order = false;
    }
    if (!rom_patch_write_source_order_bytes(
            (uint32_t)output->offset,
            output->data,
            output->size,
            output->byte_swap
        )) {
        return false;
    }
    output->offset += output->size;
    output->size = 0;
    return true;
}

bool rom_patch_output_write(rom_patch_output_t *output, const uint8_t *data, uint32_t data_size) {
    while (data_size > 0) {
        uint32_t space = sizeof(output->data) - output->size;
        uint32_t chunk = data_size < space ? data_size : space;
        if (output->calculate_crc) {
            output->crc = mz_crc32(output->crc, data, chunk);
        }
        if (output->calculate_window_adler) {
            output->window_adler = mz_adler32(output->window_adler, data, chunk);
        }
        memmove(output->data + output->size, data, chunk);
        output->size += chunk;
        data += chunk;
        data_size -= chunk;
        if (output->size == sizeof(output->data) && !rom_patch_output_flush(output)) return false;
    }
    return true;
}

bool rom_patch_output_target_copy(
    rom_patch_output_t *output,
    uint64_t source_offset,
    uint32_t data_size,
    uint8_t *scratch
) {
    uint64_t output_offset = output->offset + output->size;
    uint64_t distance = output_offset - source_offset;
    if (distance > 0 && distance <= PATCH_COPY_CHUNK_SIZE) {
        uint32_t seed_size = (uint32_t)distance;
        bool seed_ready =
            source_offset >= output->offset &&
            source_offset + seed_size <= output->offset + output->size;
        bool seed_written =
            source_offset + seed_size <= output->offset;

        if (seed_ready) {
            memcpy(scratch, output->data + (source_offset - output->offset), seed_size);
        } else if (seed_written) {
            seed_ready = rom_patch_read_cart_order_bytes(
                       (uint32_t)source_offset,
                       scratch,
                       seed_size,
                       output->byte_swap
                   );
        }

        if (seed_ready) {
            while (data_size > 0) {
                uint32_t block_size = data_size < PATCH_COPY_CHUNK_SIZE
                    ? data_size
                    : PATCH_COPY_CHUNK_SIZE;
                for (uint32_t i = seed_size; i < block_size; i++) {
                    scratch[i] = scratch[i - seed_size];
                }
                if (!rom_patch_output_write(output, scratch, block_size)) return false;
                data_size -= block_size;
            }
            return true;
        }
    }

    while (data_size > 0) {
        output_offset = output->offset + output->size;
        uint64_t buffered_end = output->offset + output->size;
        uint32_t chunk;

        if (source_offset >= output->offset && source_offset < buffered_end) {
            chunk = (uint32_t)(data_size < buffered_end - source_offset
                ? data_size
                : buffered_end - source_offset);
            uint32_t available = sizeof(output->data) - output->size;
            if (chunk > available) chunk = available;
            if (!rom_patch_output_write(
                    output,
                    output->data + (source_offset - output->offset),
                    chunk
                )) return false;
        } else {
            chunk = data_size < PATCH_COPY_CHUNK_SIZE ? data_size : PATCH_COPY_CHUNK_SIZE;
            uint64_t remaining_distance = output_offset - source_offset;
            if (chunk > remaining_distance) chunk = (uint32_t)remaining_distance;
            if (source_offset < output->offset && chunk > output->offset - source_offset) {
                chunk = (uint32_t)(output->offset - source_offset);
            }
            if (chunk == 0 ||
                !rom_patch_read_cart_order_bytes(
                    (uint32_t)source_offset,
                    scratch,
                    chunk,
                    output->byte_swap
                ) ||
                !rom_patch_output_write(output, scratch, chunk)) {
                return false;
            }
        }

        source_offset += chunk;
        data_size -= chunk;
    }
    return true;
}

bool rom_patch_read_cart_order_bytes(
    uint32_t offset,
    uint8_t *data,
    uint32_t data_size,
    bool byte_swap
) {
    if (!byte_swap) {
        return flashcart_read_rom(offset, data, data_size) == FLASHCART_OK;
    }

    uint8_t cart_bytes[PATCH_COPY_CHUNK_SIZE + 2];
    uint32_t cart_offset = offset & ~1u;
    uint32_t skip = offset - cart_offset;
    uint32_t cart_size = (skip + data_size + 1) & ~1u;
    if (cart_size > sizeof(cart_bytes) ||
        flashcart_read_rom(cart_offset, cart_bytes, cart_size) != FLASHCART_OK) {
        return false;
    }
    for (uint32_t i = 0; i < data_size; i++) {
        data[i] = cart_bytes[(skip + i) ^ 1];
    }
    return true;
}

bool rom_patch_write_source_order_bytes(
    uint32_t offset,
    const uint8_t *data,
    uint32_t data_size,
    bool byte_swap
) {
    if (!byte_swap) {
        return flashcart_overwrite_rom(offset, data, data_size) == FLASHCART_OK;
    }

    if (offset & 1) {
        if (flashcart_overwrite_rom(offset - 1, data, 1) != FLASHCART_OK) return false;
        offset++;
        data++;
        data_size--;
    }

    uint8_t swapped[PATCH_COPY_CHUNK_SIZE];
    while (data_size > 0) {
        uint32_t chunk = data_size < sizeof(swapped) ? data_size : sizeof(swapped);
        uint32_t pair_bytes = chunk & ~1u;
        for (uint32_t i = 0; i < pair_bytes; i += 2) {
            swapped[i] = data[i + 1];
            swapped[i + 1] = data[i];
        }
        if (pair_bytes > 0 &&
            flashcart_overwrite_rom(offset, swapped, pair_bytes) != FLASHCART_OK) {
            return false;
        }
        offset += pair_bytes;
        data += pair_bytes;
        data_size -= pair_bytes;

        if (data_size > 0) {
            if (flashcart_overwrite_rom(offset + 1, data, 1) != FLASHCART_OK) return false;
            offset++;
            data++;
            data_size--;
        }
    }
    return true;
}
