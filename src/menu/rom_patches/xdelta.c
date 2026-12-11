#include <limits.h>
#include <string.h>
#include <sys/stat.h>

#include "internal.h"

#define VCD_SOURCE (1)
#define VCD_TARGET (2)
#define VCD_ADLER32 (4)

typedef struct {
    uint8_t type1;
    uint8_t size1;
    uint8_t mode1;
    uint8_t type2;
    uint8_t size2;
    uint8_t mode2;
} vcdiff_code_t;

typedef struct {
    FILE *file;
    long position;
    long limit;
    uint8_t buffer[PATCH_COPY_CHUNK_SIZE];
    uint32_t buffered;
    uint32_t cursor;
} vcdiff_section_reader_t;

static bool read_section_integer(vcdiff_section_reader_t *reader, uint64_t *value);
static rom_patch_err_t scan_vcdiff_windows(
    FILE *patch,
    off_t patch_size,
    uint64_t source_size,
    uint32_t capacity,
    uint64_t *target_size
);

static vcdiff_code_t default_code(uint8_t index) {
    vcdiff_code_t code = { 0 };
    if (index == 0) {
        code.type1 = 2;
    } else if (index <= 18) {
        code.type1 = 1;
        code.size1 = index == 1 ? 0 : index - 1;
    } else if (index <= 162) {
        uint8_t offset = index - 19;
        code.type1 = 3;
        code.mode1 = offset / 16;
        code.size1 = (offset % 16 == 0) ? 0 : (offset % 16) + 3;
    } else if (index <= 234) {
        uint8_t offset = index - 163;
        code.type1 = 1;
        code.size1 = (offset / 3) % 4 + 1;
        code.type2 = 3;
        code.size2 = offset % 3 + 4;
        code.mode2 = offset / 12;
    } else if (index <= 246) {
        uint8_t offset = index - 235;
        code.type1 = 1;
        code.size1 = offset % 4 + 1;
        code.type2 = 3;
        code.size2 = 4;
        code.mode2 = offset / 4 + 6;
    } else {
        code.type1 = 3;
        code.size1 = 4;
        code.mode1 = index - 247;
        code.type2 = 1;
        code.size2 = 1;
    }
    return code;
}

static void init_section_reader(vcdiff_section_reader_t *reader, FILE *file, long position, long limit) {
    reader->file = file;
    reader->position = position;
    reader->limit = limit;
    reader->buffered = 0;
    reader->cursor = 0;
}

static bool fill_section_reader(vcdiff_section_reader_t *reader) {
    if (reader->cursor < reader->buffered) return true;
    if (reader->position >= reader->limit) return false;

    uint32_t remaining = (uint32_t)(reader->limit - reader->position);
    uint32_t read_size = remaining < sizeof(reader->buffer) ? remaining : sizeof(reader->buffer);
    if (read_size == 0 ||
        fseek(reader->file, reader->position, SEEK_SET) != 0 ||
        fread(reader->buffer, 1, read_size, reader->file) != read_size) {
        return false;
    }
    reader->position += read_size;
    reader->buffered = read_size;
    reader->cursor = 0;
    return true;
}

static bool read_section_byte(vcdiff_section_reader_t *reader, uint8_t *value) {
    if (!fill_section_reader(reader)) return false;
    *value = reader->buffer[reader->cursor++];
    return true;
}

static bool read_section_data(
    vcdiff_section_reader_t *reader,
    uint8_t *data,
    uint32_t size
) {
    while (size > 0) {
        if (!fill_section_reader(reader)) return false;
        uint32_t available = reader->buffered - reader->cursor;
        uint32_t chunk = size < available ? size : available;
        memcpy(data, reader->buffer + reader->cursor, chunk);
        reader->cursor += chunk;
        data += chunk;
        size -= chunk;
    }
    return true;
}

static bool decode_copy_address(
    vcdiff_section_reader_t *reader,
    uint8_t mode,
    uint64_t here,
    uint64_t near[4],
    uint8_t *near_slot,
    uint64_t same[768],
    uint64_t *address
) {
    uint64_t encoded = 0;
    if (mode == 0) {
        if (!read_section_integer(reader, &encoded)) return false;
        *address = encoded;
    } else if (mode == 1) {
        if (!read_section_integer(reader, &encoded) || encoded > here) return false;
        *address = here - encoded;
    } else if (mode <= 5) {
        if (!read_section_integer(reader, &encoded) ||
            near[mode - 2] > UINT64_MAX - encoded) return false;
        *address = near[mode - 2] + encoded;
    } else if (mode <= 8) {
        uint8_t same_byte;
        if (!read_section_byte(reader, &same_byte)) return false;
        *address = same[(mode - 6) * 256 + same_byte];
    } else {
        return false;
    }

    near[*near_slot] = *address;
    *near_slot = (*near_slot + 1) & 3;
    same[*address % 768] = *address;
    return true;
}

static bool copy_instruction(
    rom_patch_output_t *output,
    FILE *rom,
    bool byte_swap,
    uint8_t window_indicator,
    uint64_t source_length,
    uint64_t source_position,
    uint64_t target_window_start,
    uint64_t address,
    uint64_t produced,
    uint32_t copy_size,
    uint8_t *scratch
) {
    uint64_t here = source_length + produced;
    if (address >= here) {
        return false;
    }

    if (address < source_length) {
        if (copy_size > source_length - address) {
            return false;
        }
        uint64_t source_offset = address;
        uint32_t remaining = copy_size;
        while (remaining > 0) {
            uint32_t chunk = remaining < PATCH_COPY_CHUNK_SIZE ? remaining : PATCH_COPY_CHUNK_SIZE;
            if (window_indicator == VCD_SOURCE) {
                if (!rom_patch_read_source_bytes(
                        rom,
                        (uint32_t)(source_position + source_offset),
                        scratch,
                        chunk,
                        byte_swap
                    )) return false;
            } else if (window_indicator == VCD_TARGET) {
                if (!rom_patch_output_target_copy(
                        output,
                        source_position + source_offset,
                        chunk,
                        scratch
                    )) return false;
                source_offset += chunk;
                remaining -= chunk;
                continue;
            } else {
                return false;
            }
            if (!rom_patch_output_write(output, scratch, chunk)) return false;
            source_offset += chunk;
            remaining -= chunk;
        }
        return true;
    }

    uint64_t target_offset = address - source_length;
    if (target_offset >= produced) {
        return false;
    }
    return rom_patch_output_target_copy(
        output,
        target_window_start + target_offset,
        copy_size,
        scratch
    );
}

static bool apply_instruction(
    rom_patch_output_t *output,
    FILE *rom,
    bool byte_swap,
    uint8_t window_indicator,
    uint64_t source_length,
    uint64_t source_position,
    uint64_t target_window_start,
    uint64_t target_length,
    uint64_t *produced,
    uint8_t type,
    uint8_t encoded_size,
    uint8_t mode,
    vcdiff_section_reader_t *instruction_reader,
    vcdiff_section_reader_t *data_reader,
    vcdiff_section_reader_t *address_reader,
    uint64_t near[4],
    uint8_t *near_slot,
    uint64_t same[768],
    uint8_t *scratch
) {
    if (type == 0) return encoded_size == 0 && mode == 0;

    uint64_t length64 = encoded_size;
    if (length64 == 0 &&
        !read_section_integer(instruction_reader, &length64)) {
        return false;
    }
    if (length64 == 0 || length64 > target_length - *produced || length64 > UINT32_MAX) {
        return false;
    }
    uint32_t length = (uint32_t)length64;

    if (type == 1) {
        uint32_t remaining = length;
        while (remaining > 0) {
            uint32_t chunk = remaining < PATCH_COPY_CHUNK_SIZE ? remaining : PATCH_COPY_CHUNK_SIZE;
            if (!read_section_data(data_reader, scratch, chunk)) return false;
            if (byte_swap) return false;
            if (!rom_patch_output_write(output, scratch, chunk)) return false;
            remaining -= chunk;
            *produced += chunk;
        }
        return true;
    }

    if (type == 2) {
        if (!read_section_data(data_reader, scratch, 1)) return false;
        uint32_t remaining = length;
        uint8_t value = scratch[0];
        while (remaining > 0) {
            uint32_t chunk = remaining < PATCH_COPY_CHUNK_SIZE ? remaining : PATCH_COPY_CHUNK_SIZE;
            if (byte_swap) return false;
            memset(scratch, value, chunk);
            if (!rom_patch_output_write(output, scratch, chunk)) return false;
            remaining -= chunk;
            *produced += chunk;
        }
        return true;
    }

    if (type != 3) return false;

    uint64_t address;
    if (!decode_copy_address(
            address_reader,
            mode,
            source_length + *produced,
            near,
            near_slot,
            same,
            &address
        )) return false;
    if (
        !copy_instruction(
            output,
            rom,
            byte_swap,
            window_indicator,
            source_length,
            source_position,
            target_window_start,
            address,
            *produced,
            length,
            scratch
        )) return false;
    *produced += length;
    return true;
}

static bool read_section_integer(vcdiff_section_reader_t *reader, uint64_t *value) {
    uint64_t result = 0;
    for (unsigned int i = 0; i < 10; i++) {
        uint8_t byte;
        if (!read_section_byte(reader, &byte) || result > (UINT64_MAX >> 7)) return false;
        result = (result << 7) | (uint64_t)(byte & 0x7F);
        if (!(byte & 0x80)) {
            *value = result;
            return true;
        }
    }
    return false;
}

static rom_patch_err_t scan_vcdiff_windows(
    FILE *patch,
    off_t patch_size,
    uint64_t source_size,
    uint32_t capacity,
    uint64_t *target_size
) {
    bool decoded_window = false;
    *target_size = 0;

    while (true) {
        int indicator = fgetc(patch);
        if (indicator == EOF) {
            return ferror(patch)
                ? ROM_PATCH_ERR_IO
                : (decoded_window ? ROM_PATCH_OK : ROM_PATCH_ERR_INVALID);
        }
        if ((indicator & ~(VCD_SOURCE | VCD_TARGET | VCD_ADLER32)) != 0 ||
            ((indicator & VCD_SOURCE) && (indicator & VCD_TARGET))) {
            return ROM_PATCH_ERR_INVALID;
        }

        uint64_t source_length = 0;
        uint64_t source_position = 0;
        uint8_t source_indicator = indicator & (VCD_SOURCE | VCD_TARGET);
        if (source_indicator != 0 &&
            (!rom_patch_read_be_varint(patch, &source_length) ||
             !rom_patch_read_be_varint(patch, &source_position) ||
             source_position > UINT32_MAX ||
             source_length > UINT32_MAX ||
             ((source_indicator & VCD_SOURCE) &&
              source_position + source_length > source_size) ||
             ((source_indicator & VCD_TARGET) &&
              source_position + source_length > *target_size))) {
            return ROM_PATCH_ERR_INVALID;
        }

        uint64_t delta_length;
        if (!rom_patch_read_be_varint(patch, &delta_length)) return ROM_PATCH_ERR_INVALID;
        long delta_start = ftell(patch);
        if (delta_start < 0 ||
            delta_length > (uint64_t)patch_size - (uint64_t)delta_start ||
            delta_length > (uint64_t)(LONG_MAX - delta_start)) {
            return ROM_PATCH_ERR_INVALID;
        }

        uint64_t target_length;
        uint64_t data_length;
        uint64_t instruction_length;
        uint64_t address_length;
        int delta_indicator;
        if (!rom_patch_read_be_varint(patch, &target_length) ||
            (delta_indicator = fgetc(patch)) == EOF ||
            delta_indicator != 0 ||
            !rom_patch_read_be_varint(patch, &data_length) ||
            !rom_patch_read_be_varint(patch, &instruction_length) ||
            !rom_patch_read_be_varint(patch, &address_length) ||
            target_length == 0) {
            return ROM_PATCH_ERR_UNSUPPORTED;
        }
        if (target_length > capacity - *target_size) return ROM_PATCH_ERR_TOO_LARGE;
        if (indicator & VCD_ADLER32) {
            uint8_t checksum[4];
            if (!rom_patch_read_exact(patch, checksum, sizeof(checksum))) {
                return ROM_PATCH_ERR_INVALID;
            }
        }

        long sections_start = ftell(patch);
        long delta_end = delta_start + (long)delta_length;
        if (sections_start < 0 ||
            sections_start > delta_end ||
            data_length > (uint64_t)(delta_end - sections_start) ||
            instruction_length > (uint64_t)(delta_end - sections_start) - data_length ||
            address_length !=
                (uint64_t)(delta_end - sections_start) - data_length - instruction_length ||
            fseek(patch, delta_end, SEEK_SET) != 0) {
            return ROM_PATCH_ERR_INVALID;
        }
        *target_size += target_length;
        decoded_window = true;
    }
}

rom_patch_err_t rom_patch_preflight_xdelta(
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
    if (rom_patch_is_byte_swapped_rom(rom)) {
        fclose(rom);
        return ROM_PATCH_ERR_UNSUPPORTED;
    }

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) {
        fclose(rom);
        return ROM_PATCH_ERR_NO_FILE;
    }
    struct stat patch_stat;
    uint8_t header[5];
    if (fstat(fileno(patch), &patch_stat) != 0 ||
        !rom_patch_read_exact(patch, header, sizeof(header)) ||
        memcmp(header, (const uint8_t[]){ 0xD6, 0xC3, 0xC4, 0x00 }, 4) != 0 ||
        (header[4] & ~0x05) != 0 ||
        (header[4] & 0x02) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_UNSUPPORTED;
    }
    if (header[4] & 0x01) {
        if (fgetc(patch) == EOF) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
    }
    if (header[4] & 0x04) {
        uint64_t app_size;
        long app_position = ftell(patch);
        if (!rom_patch_read_be_varint(patch, &app_size)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        app_position = ftell(patch);
        if (app_position < 0 ||
            app_size > (uint64_t)patch_stat.st_size - (uint64_t)app_position ||
            fseek(patch, (long)app_size, SEEK_CUR) != 0) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
    }

    if (ftell(patch) >= patch_stat.st_size) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    uint64_t target_size;
    rom_patch_err_t err = scan_vcdiff_windows(
        patch,
        patch_stat.st_size,
        (uint64_t)rom_stat.st_size,
        flashcart_get_rom_write_capacity(),
        &target_size
    );
    if (err != ROM_PATCH_OK) {
        fclose(patch);
        fclose(rom);
        return err;
    }
    if (target_size == 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_INVALID;
    }
    if (progress) progress(0.25f);
    if (target_size_out) *target_size_out = (uint32_t)target_size;
    fclose(patch);
    fclose(rom);
    return ROM_PATCH_OK;
}

rom_patch_err_t rom_patch_apply_xdelta(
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
    uint32_t capacity = flashcart_get_rom_write_capacity();
    if (capacity == 0) {
        fclose(rom);
        return ROM_PATCH_ERR_TOO_LARGE;
    }
    bool byte_swap = rom_patch_is_byte_swapped_rom(rom);
    if (byte_swap) {
        fclose(rom);
        return ROM_PATCH_ERR_UNSUPPORTED;
    }

    FILE *patch = fopen(path_get(patch_path), "rb");
    if (!patch) {
        fclose(rom);
        return ROM_PATCH_ERR_NO_FILE;
    }

    struct stat patch_stat;
    uint8_t header[5];
    if (fstat(fileno(patch), &patch_stat) != 0 ||
        !rom_patch_read_exact(patch, header, sizeof(header)) ||
        memcmp(header, (const uint8_t[]){ 0xD6, 0xC3, 0xC4, 0x00 }, 4) != 0 ||
        (header[4] & ~0x05) != 0 ||
        (header[4] & 0x02) != 0) {
        fclose(patch);
        fclose(rom);
        return ROM_PATCH_ERR_UNSUPPORTED;
    }
    if (header[4] & 0x01) {
        int compressor = fgetc(patch);
        if (compressor == EOF) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
    }
    if (header[4] & 0x04) {
        uint64_t application_header_size;
        long application_header_position = ftell(patch);
        if (application_header_position < 0 ||
            !rom_patch_read_be_varint(patch, &application_header_size)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        application_header_position = ftell(patch);
        if (application_header_position < 0 ||
            application_header_size > (uint64_t)patch_stat.st_size - (uint64_t)application_header_position ||
            application_header_size > (uint64_t)(LONG_MAX - application_header_position) ||
            fseek(patch, (long)application_header_size, SEEK_CUR) != 0) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
    }

    long windows_position = ftell(patch);
    uint64_t target_size;
    rom_patch_err_t err = scan_vcdiff_windows(
        patch,
        patch_stat.st_size,
        (uint64_t)rom_stat.st_size,
        capacity,
        &target_size
    );
    if (err != ROM_PATCH_OK || fseek(patch, windows_position, SEEK_SET) != 0) {
        fclose(patch);
        fclose(rom);
        return err == ROM_PATCH_OK ? ROM_PATCH_ERR_IO : err;
    }

    if (progress) progress(0.05f);
    rom_patch_output_t output = {
        .crc = mz_crc32(0, NULL, 0),
        .detect_target_order = true,
        .target_size = target_size,
    };
    float last_progress = 0.05f;
    uint8_t scratch[PATCH_COPY_CHUNK_SIZE];
    bool decoded_window = false;

    while (true) {
        int indicator = fgetc(patch);
        if (indicator == EOF) {
            if (ferror(patch)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
            break;
        }
        if ((indicator & ~(VCD_SOURCE | VCD_TARGET | VCD_ADLER32)) != 0 ||
            ((indicator & VCD_SOURCE) && (indicator & VCD_TARGET))) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        uint64_t source_length = 0;
        uint64_t source_position = 0;
        uint8_t window_indicator = indicator & (VCD_SOURCE | VCD_TARGET);
        if (window_indicator != 0 &&
            (!rom_patch_read_be_varint(patch, &source_length) ||
             !rom_patch_read_be_varint(patch, &source_position))) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        if (source_position > UINT32_MAX ||
            source_length > UINT32_MAX ||
            ((window_indicator & VCD_SOURCE) &&
             source_position + source_length > (uint64_t)rom_stat.st_size) ||
            ((window_indicator & VCD_TARGET) &&
             source_position + source_length > output.offset + output.size)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        uint64_t delta_length;
        if (!rom_patch_read_be_varint(patch, &delta_length) ||
            delta_length > (uint64_t)patch_stat.st_size - (uint64_t)ftell(patch)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        long delta_start = ftell(patch);
        if (delta_start < 0 || delta_length > (uint64_t)(LONG_MAX - delta_start)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        long delta_end = delta_start + (long)delta_length;
        uint64_t target_length;
        int delta_indicator;
        uint64_t data_length;
        uint64_t instruction_length;
        uint64_t address_length;
        if (!rom_patch_read_be_varint(patch, &target_length) ||
            target_length == 0 ||
            target_length > capacity - output.offset - output.size ||
            (delta_indicator = fgetc(patch)) == EOF ||
            delta_indicator != 0 ||
            !rom_patch_read_be_varint(patch, &data_length) ||
            !rom_patch_read_be_varint(patch, &instruction_length) ||
            !rom_patch_read_be_varint(patch, &address_length)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_UNSUPPORTED;
        }
        uint32_t expected_adler = 0;
        if (indicator & VCD_ADLER32) {
            uint8_t checksum[4];
            if (!rom_patch_read_exact(patch, checksum, sizeof(checksum))) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            expected_adler = ((uint32_t)checksum[0] << 24) |
                             ((uint32_t)checksum[1] << 16) |
                             ((uint32_t)checksum[2] << 8) |
                             checksum[3];
        }

        long data_position = ftell(patch);
        if (data_position < 0 || data_position > delta_end) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        uint64_t remaining_delta = (uint64_t)(delta_end - data_position);
        if (data_length > remaining_delta) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        remaining_delta -= data_length;
        if (instruction_length > remaining_delta) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        remaining_delta -= instruction_length;
        if (address_length != remaining_delta) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        long data_limit = data_position + (long)data_length;
        long instruction_position = data_limit;
        long instruction_limit = instruction_position + (long)instruction_length;
        long address_position = instruction_limit;
        long address_limit = address_position + (long)address_length;
        if (address_limit != delta_end) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }
        vcdiff_section_reader_t instruction_reader;
        vcdiff_section_reader_t data_reader;
        vcdiff_section_reader_t address_reader;
        init_section_reader(&instruction_reader, patch, instruction_position, instruction_limit);
        init_section_reader(&data_reader, patch, data_position, data_limit);
        init_section_reader(&address_reader, patch, address_position, address_limit);
        uint64_t near[4] = { 0 };
        uint64_t same[768] = { 0 };
        uint8_t near_slot = 0;
        uint64_t produced = 0;
        uint64_t target_window_start = output.offset + output.size;
        output.calculate_window_adler = (indicator & VCD_ADLER32) != 0;
        output.window_adler = mz_adler32(0, NULL, 0);
        decoded_window = target_length > 0;

        while (instruction_reader.position < instruction_limit ||
               instruction_reader.cursor < instruction_reader.buffered) {
            uint8_t index;
            if (!read_section_byte(&instruction_reader, &index)) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
            vcdiff_code_t code = default_code(index);

            bool first_ok = apply_instruction(
                    &output,
                    rom,
                    byte_swap,
                    window_indicator,
                    source_length,
                    source_position,
                    target_window_start,
                    target_length,
                    &produced,
                    code.type1,
                    code.size1,
                    code.mode1,
                    &instruction_reader,
                    &data_reader,
                    &address_reader,
                    near,
                    &near_slot,
                    same,
                    scratch
                );
            bool second_ok = first_ok && apply_instruction(
                    &output,
                    rom,
                    byte_swap,
                    window_indicator,
                    source_length,
                    source_position,
                    target_window_start,
                    target_length,
                    &produced,
                    code.type2,
                    code.size2,
                    code.mode2,
                    &instruction_reader,
                    &data_reader,
                    &address_reader,
                    near,
                    &near_slot,
                    same,
                    scratch
                );
            if (!second_ok) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_IO;
            }
        }

        if (produced != target_length ||
            instruction_reader.position != instruction_limit ||
            instruction_reader.cursor != instruction_reader.buffered ||
            data_reader.position != data_limit ||
            data_reader.cursor != data_reader.buffered ||
            address_reader.position != address_limit ||
            address_reader.cursor != address_reader.buffered) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_INVALID;
        }

        if (!(output.detect_target_order && output.offset == 0 && output.size < 4) &&
            !rom_patch_output_flush(&output)) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_IO;
        }
        if (indicator & VCD_ADLER32) {
            if ((uint32_t)output.window_adler != expected_adler) {
                fclose(patch);
                fclose(rom);
                return ROM_PATCH_ERR_INVALID;
            }
        }
        output.calculate_window_adler = false;

        if (fseek(patch, delta_end, SEEK_SET) != 0) {
            fclose(patch);
            fclose(rom);
            return ROM_PATCH_ERR_IO;
        }
        rom_patch_report_progress(
            progress,
            &last_progress,
            delta_end / (float)patch_stat.st_size
        );
    }

    fclose(patch);
    fclose(rom);
    if (!decoded_window) return ROM_PATCH_ERR_INVALID;
    if (!rom_patch_output_flush(&output)) return ROM_PATCH_ERR_IO;
    if (output.byte_swap && (output.target_size & 1)) return ROM_PATCH_ERR_INVALID;
    if (target_size_out) *target_size_out = (uint32_t)output.target_size;
    rom_patch_report_progress(progress, &last_progress, 1.0f);
    return ROM_PATCH_OK;
}
