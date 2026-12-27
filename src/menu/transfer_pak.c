#include "transfer_pak.h"

#include <string.h>

/* Game Boy mapper registers and header layout: https://gbdev.io/pandocs/ */
#define CHUNK_SIZE 512
#define RAM_ENABLE 0x0000
#define ROM_BANK_LOW 0x2000
#define ROM_BANK_HIGH 0x3000
#define RAM_BANK 0x4000
#define MBC1_MODE 0x6000
#define SRAM_ADDRESS 0xA000

static bool header_checksum_valid(const uint8_t *header) {
    uint8_t sum = 0;
    for (size_t i = 0x34; i <= 0x4c; i++) {
        sum = (uint8_t)(sum - header[i] - 1);
    }
    return sum == header[0x4d];
}

static tpak_dump_result_t parse_header(const uint8_t *header, tpak_cart_info_t *info) {
    static const uint32_t ram_sizes[] = {0, 2048, 8192, 32768, 131072, 65536};
    if (!header_checksum_valid(header)) {
        return TPAK_DUMP_BAD_HEADER;
    }

    memset(info, 0, sizeof(*info));
    memcpy(info->header, header, sizeof(info->header));
    uint8_t type = header[0x47];
    uint8_t rom_code = header[0x48];
    uint8_t ram_code = header[0x49];
    info->color = (header[0x43] & 0x80) != 0;
    info->checksum = (uint16_t)((header[0x4e] << 8) | header[0x4f]);

    if (rom_code <= 8) {
        info->rom_size = 32768u << rom_code;
    } else if (rom_code >= 0x52 && rom_code <= 0x54) {
        static const uint8_t banks[] = {72, 80, 96};
        info->rom_size = (uint32_t)banks[rom_code - 0x52] * TPAK_ROM_BANK_SIZE;
    } else {
        return TPAK_DUMP_UNSUPPORTED;
    }

    if (ram_code >= sizeof(ram_sizes) / sizeof(ram_sizes[0])) {
        return TPAK_DUMP_UNSUPPORTED;
    }
    info->ram_size = ram_sizes[ram_code];

    bool has_ram = false;
    uint32_t max_rom = 0, max_ram = 0;
    switch (type) {
        case 0x00: case 0x08: case 0x09:
            info->mapper = TPAK_MAPPER_ROM;
            has_ram = type != 0x00;
            info->battery = type == 0x09;
            max_rom = 32768;
            max_ram = 8192;
            break;
        case 0x01: case 0x02: case 0x03:
            info->mapper = TPAK_MAPPER_MBC1;
            has_ram = type != 0x01;
            info->battery = type == 0x03;
            max_rom = 2u * 1024 * 1024;
            max_ram = info->rom_size > 512u * 1024 ? 8192 : 32768;
            break;
        case 0x05: case 0x06:
            info->mapper = TPAK_MAPPER_MBC2;
            info->battery = type == 0x06;
            has_ram = true;
            if (ram_code != 0) {
                return TPAK_DUMP_UNSUPPORTED;
            }
            info->ram_size = 512; /* 512 four-bit cells, one nibble per output byte. */
            max_rom = 256u * 1024;
            max_ram = 512;
            break;
        case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13:
            info->mapper = TPAK_MAPPER_MBC3;
            has_ram = type == 0x10 || type == 0x12 || type == 0x13;
            info->battery = type == 0x0f || type == 0x10 || type == 0x13;
            info->rtc = type == 0x0f || type == 0x10;
            max_rom = 2u * 1024 * 1024;
            max_ram = 32768;
            break;
        case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e:
            info->mapper = TPAK_MAPPER_MBC5;
            has_ram = type == 0x1a || type == 0x1b || type == 0x1d || type == 0x1e;
            info->battery = type == 0x1b || type == 0x1e;
            info->rumble = type >= 0x1c;
            max_rom = 8u * 1024 * 1024;
            max_ram = info->rumble ? 65536 : 131072;
            break;
        default:
            return TPAK_DUMP_UNSUPPORTED;
    }

    if (info->rom_size > max_rom || info->ram_size > max_ram ||
        has_ram != (info->ram_size != 0)) {
        return TPAK_DUMP_UNSUPPORTED;
    }

    /* The cartridge title is untrusted data. Never use it as a raw FAT path. */
    size_t length = 0;
    for (size_t i = 0; i < (info->color ? 15u : 16u) && header[0x34 + i]; i++) {
        uint8_t c = header[0x34 + i];
        info->title[length++] = ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                 (c >= '0' && c <= '9')) ? (char)c : '_';
    }
    if (!length) {
        memcpy(info->title, "GAMEBOY", sizeof("GAMEBOY"));
    }
    return TPAK_DUMP_OK;
}

static bool read_header(const tpak_dump_io_t *io, uint8_t *header) {
    uint8_t block[96];
    if (!io->read(io->context, 0x0100, block, sizeof(block))) {
        return false;
    }
    memcpy(header, block, TPAK_CART_HEADER_SIZE);
    return true;
}

static bool reg(const tpak_dump_io_t *io, uint16_t address, uint8_t value) {
    return io->reg(io->context, address, value);
}

static bool reset_mapper(const tpak_dump_io_t *io, tpak_mapper_t mapper) {
    /* Disable SRAM before restoring ROM/RAM bank selection. The caller powers
     * the accessory down even when communication has failed. */
    if (mapper == TPAK_MAPPER_ROM) {
        return true;
    }
    if (!reg(io, RAM_ENABLE, 0)) {
        return false;
    }
    if (mapper == TPAK_MAPPER_MBC1) {
        return reg(io, MBC1_MODE, 0) && reg(io, RAM_BANK, 0) && reg(io, ROM_BANK_LOW, 1);
    }
    if (mapper == TPAK_MAPPER_MBC2) {
        return reg(io, 0x2100, 1);
    }
    return reg(io, RAM_BANK, 0) && reg(io, ROM_BANK_LOW, 1) &&
           (mapper != TPAK_MAPPER_MBC5 || reg(io, ROM_BANK_HIGH, 0));
}

tpak_dump_result_t tpak_cart_probe(const tpak_dump_io_t *io, tpak_cart_info_t *info) {
    uint8_t header[TPAK_CART_HEADER_SIZE];
    if (!read_header(io, header)) {
        return TPAK_DUMP_IO;
    }
    tpak_dump_result_t result = parse_header(header, info);
    if (result != TPAK_DUMP_OK) {
        return result;
    }

    /* MBC1M multicarts use a different bank layout. A valid secondary game
     * header at the upper-bank boundary is a conservative reason to decline
     * a dump rather than silently duplicate or omit banks. */
    if (info->mapper == TPAK_MAPPER_MBC1 && info->rom_size >= 1024u * 1024) {
        bool ok = reg(io, MBC1_MODE, 1) && reg(io, RAM_BANK, 1) && read_header(io, header);
        bool restored = reset_mapper(io, info->mapper);
        if (!ok || !restored) {
            return TPAK_DUMP_IO;
        }
        if (header_checksum_valid(header) && !memcmp(header + 4, info->header + 4, 48)) {
            return TPAK_DUMP_UNSUPPORTED;
        }
    }
    return TPAK_DUMP_OK;
}

static bool select_rom_bank(const tpak_dump_io_t *io, tpak_mapper_t mapper,
                            uint16_t bank, uint16_t *address) {
    *address = bank == 0 ? 0 : 0x4000;
    switch (mapper) {
        case TPAK_MAPPER_ROM:
            return bank < 2;
        case TPAK_MAPPER_MBC1:
            /* Banks 0x20, 0x40 and 0x60 are only available in the lower
             * window in advanced mode; the upper window aliases them to +1. */
            if ((bank & 0x1f) == 0) {
                *address = 0;
                return reg(io, MBC1_MODE, 1) && reg(io, RAM_BANK, bank >> 5);
            }
            return reg(io, MBC1_MODE, 0) && reg(io, RAM_BANK, bank >> 5) &&
                   reg(io, ROM_BANK_LOW, bank & 0x1f);
        case TPAK_MAPPER_MBC2:
            return bank == 0 || reg(io, 0x2100, bank & 0xf);
        case TPAK_MAPPER_MBC3:
            return bank == 0 || reg(io, ROM_BANK_LOW, bank & 0x7f);
        case TPAK_MAPPER_MBC5:
            return bank == 0 || (reg(io, ROM_BANK_LOW, bank & 0xff) &&
                   reg(io, ROM_BANK_HIGH, bank >> 8));
    }
    return false;
}

static bool select_ram_bank(const tpak_dump_io_t *io, tpak_mapper_t mapper, uint8_t bank) {
    switch (mapper) {
        case TPAK_MAPPER_ROM: case TPAK_MAPPER_MBC2:
            return bank == 0;
        case TPAK_MAPPER_MBC1:
            return reg(io, MBC1_MODE, 1) && reg(io, RAM_BANK, bank);
        case TPAK_MAPPER_MBC3: case TPAK_MAPPER_MBC5:
            /* Never select RTC registers or the rumble bit. */
            return reg(io, RAM_BANK, bank);
    }
    return false;
}

tpak_dump_result_t tpak_cart_dump(const tpak_dump_io_t *io, const tpak_cart_info_t *info, bool save) {
    uint8_t data[CHUNK_SIZE], verify[CHUNK_SIZE];
    uint8_t header[TPAK_CART_HEADER_SIZE];
    uint32_t total = save ? info->ram_size : info->rom_size;
    uint32_t bank_size = save ? TPAK_RAM_BANK_SIZE : TPAK_ROM_BANK_SIZE;
    uint16_t checksum = 0;
    tpak_dump_result_t result = TPAK_DUMP_IO;

    if (total == 0) {
        return TPAK_DUMP_UNSUPPORTED;
    }

    // The caller has just powered on and probed the cartridge. Verify the
    // identity before writing any mapper registers.
    if (!read_header(io, header)) {
        return TPAK_DUMP_IO;
    }
    if (memcmp(header, info->header, sizeof(header))) {
        return TPAK_DUMP_CHANGED;
    }
    if (!reset_mapper(io, info->mapper)) {
        goto cleanup;
    }
    if (save && info->mapper != TPAK_MAPPER_ROM && !reg(io, RAM_ENABLE, 0x0a)) {
        goto cleanup;
    }

    for (uint32_t offset = 0; offset < total;) {
        uint16_t address = SRAM_ADDRESS;
        uint16_t bank = offset / bank_size;
        if (save ? !select_ram_bank(io, info->mapper, bank) :
                   !select_rom_bank(io, info->mapper, bank, &address)) {
            result = TPAK_DUMP_IO;
            goto cleanup;
        }
        uint32_t end = offset + bank_size;
        if (end > total) {
            end = total;
        }
        while (offset < end) {
            size_t count = end - offset < sizeof(data) ? end - offset : sizeof(data);
            if (!io->read(io->context, address, data, count)) {
                result = TPAK_DUMP_IO;
                goto cleanup;
            }
            if (save) {
                if (!io->read(io->context, address, verify, count)) {
                    result = TPAK_DUMP_IO;
                    goto cleanup;
                }
                if (info->mapper == TPAK_MAPPER_MBC2) {
                    for (size_t i = 0; i < count; i++) {
                        data[i] &= 0xf;
                        verify[i] &= 0xf;
                    }
                }
                if (memcmp(data, verify, count)) {
                    result = TPAK_DUMP_CHANGED;
                    goto cleanup;
                }
            } else {
                for (size_t i = 0; i < count; i++) {
                    if (offset + i != 0x14e && offset + i != 0x14f) {
                        checksum = (uint16_t)(checksum + data[i]);
                    }
                }
            }
            result = io->output(io->context, data, count);
            if (result != TPAK_DUMP_OK) {
                goto cleanup;
            }
            offset += count;
            address += count;
        }
    }

    if (!save && checksum != info->checksum) {
        result = TPAK_DUMP_CHECKSUM;
    }

cleanup:
    if (!reset_mapper(io, info->mapper) && result == TPAK_DUMP_OK) {
        result = TPAK_DUMP_IO;
    }
    if (result == TPAK_DUMP_OK) {
        if (!read_header(io, header)) {
            result = TPAK_DUMP_IO;
        } else if (memcmp(header, info->header, sizeof(header))) {
            result = TPAK_DUMP_CHANGED;
        }
    }
    return result;
}

/* Latch the clock once, then read each of its five registers twice.
 * The latch and bank selection are mapper controls, not RTC data writes. */
tpak_dump_result_t tpak_cart_dump_rtc(const tpak_dump_io_t *io, const tpak_cart_info_t *info) {
    uint8_t header[TPAK_CART_HEADER_SIZE], data[32], verify[32], clock[5];
    if (info->mapper != TPAK_MAPPER_MBC3 || !info->rtc) {
        return TPAK_DUMP_UNSUPPORTED;
    }
    if (!read_header(io, header)) {
        return TPAK_DUMP_IO;
    }
    if (memcmp(header, info->header, sizeof(header))) {
        return TPAK_DUMP_CHANGED;
    }
    tpak_dump_result_t result = TPAK_DUMP_IO;
    if (!reset_mapper(io, info->mapper) || !reg(io, RAM_ENABLE, 0x0a) ||
        !reg(io, MBC1_MODE, 0) || !reg(io, MBC1_MODE, 1)) {
        goto cleanup;
    }
    for (unsigned int i = 0; i < sizeof(clock); i++) {
        if (!reg(io, RAM_BANK, 0x08 + i) ||
            !io->read(io->context, SRAM_ADDRESS, data, sizeof(data)) ||
            !io->read(io->context, SRAM_ADDRESS, verify, sizeof(verify))) {
            goto cleanup;
        }
        if (data[0] != verify[0]) {
            result = TPAK_DUMP_CHANGED;
            goto cleanup;
        }
        clock[i] = data[0];
    }
    result = TPAK_DUMP_OK;
cleanup:
    if (!reset_mapper(io, info->mapper) && result == TPAK_DUMP_OK) {
        result = TPAK_DUMP_IO;
    }
    if (result != TPAK_DUMP_OK) {
        return result;
    }
    if (!read_header(io, header)) {
        return TPAK_DUMP_IO;
    }
    if (memcmp(header, info->header, sizeof(header))) {
        return TPAK_DUMP_CHANGED;
    }
    return io->output(io->context, clock, sizeof(clock));
}

const char *tpak_mapper_name(tpak_mapper_t mapper) {
    switch (mapper) {
        case TPAK_MAPPER_ROM: return "ROM only / ROM+RAM";
        case TPAK_MAPPER_MBC1: return "MBC1";
        case TPAK_MAPPER_MBC2: return "MBC2";
        case TPAK_MAPPER_MBC3: return "MBC3";
        case TPAK_MAPPER_MBC5: return "MBC5";
    }
    return "Unknown";
}

const char *tpak_dump_error(tpak_dump_result_t result) {
    switch (result) {
        case TPAK_DUMP_OK: return "Backup complete";
        case TPAK_DUMP_BAD_HEADER: return "Invalid cartridge header; reseat cartridge";
        case TPAK_DUMP_UNSUPPORTED: return "Unsupported cartridge type or size";
        case TPAK_DUMP_IO: return "Transfer Pak communication failed";
        case TPAK_DUMP_CHANGED: return "Cartridge or save data changed during backup";
        case TPAK_DUMP_CHECKSUM: return "ROM checksum mismatch; backup discarded";
        case TPAK_DUMP_VERIFY: return "ROM read-back mismatch; backup discarded";
        case TPAK_DUMP_OUTPUT: return "Could not write backup to SD card";
        case TPAK_DUMP_CANCELLED: return "Backup cancelled";
    }
    return "Backup failed";
}
