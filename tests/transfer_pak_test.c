#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "menu/transfer_pak.h"
#include "menu/transfer_pak_hash.h"

typedef struct {
    tpak_mapper_t mapper;
    uint8_t *rom;
    uint8_t *ram;
    size_t rom_size, ram_size;
    uint8_t low, high, select, mode;
    bool ram_enabled, rumble, mbc1m;
    bool fail_bank, fail_read, change_save, cancel, bad_output;
    bool different_header;
    size_t output_size;
    bool save, rtc, rtc_latched, rtc_latch_zero, rtc_mismatch;
    uint8_t rtc_data[5];
    unsigned int rtc_reads;
    unsigned int ram_reads;
    unsigned int writes;
} fake_cart_t;

static void update_header(fake_cart_t *cart) {
    uint8_t *header = cart->rom + 0x100;
    uint8_t sum = 0;
    for (size_t i = 0x34; i <= 0x4d - 1; i++) {
        sum = (uint8_t)(sum - header[i] - 1);
    }
    header[0x4d] = sum;
    uint16_t global = 0;
    for (size_t i = 0; i < cart->rom_size; i++) {
        if (i != 0x14e && i != 0x14f) {
            global = (uint16_t)(global + cart->rom[i]);
        }
    }
    header[0x4e] = global >> 8;
    header[0x4f] = global;
}

static fake_cart_t make_cart(tpak_mapper_t mapper, uint8_t type, uint8_t rom_code, uint8_t ram_code) {
    static const size_t ram_sizes[] = {0, 2048, 8192, 32768, 131072, 65536};
    fake_cart_t cart = {
        .mapper = mapper, .rom_size = (size_t)32768 << rom_code,
        .ram_size = mapper == TPAK_MAPPER_MBC2 ? 512 : ram_sizes[ram_code],
        .low = 1, .rumble = type >= 0x1c && type <= 0x1e,
    };
    cart.rom = malloc(cart.rom_size);
    cart.ram = cart.ram_size ? malloc(cart.ram_size) : NULL;
    assert(cart.rom && (!cart.ram_size || cart.ram));
    for (size_t i = 0; i < cart.rom_size; i++) {
        // Distinguish all 512 banks, including the high ROM bank bit.
        cart.rom[i] = (uint8_t)((i / TPAK_ROM_BANK_SIZE) + (i >> 22) * 117 + i % 251);
    }
    for (size_t i = 0; i < cart.ram_size; i++) {
        cart.ram[i] = mapper == TPAK_MAPPER_MBC2 ? (i & 15) : (uint8_t)(i % 251);
    }
    memset(cart.rom + 0x134, 0, 0x1c);
    memcpy(cart.rom + 0x134, "TEST/..", 7);
    cart.rom[0x143] = 0x80;
    cart.rom[0x147] = type;
    cart.rom[0x148] = rom_code;
    cart.rom[0x149] = ram_code;
    update_header(&cart);
    return cart;
}

static void free_cart(fake_cart_t *cart) {
    free(cart->rom);
    free(cart->ram);
}

static bool fake_reg(void *context, uint16_t address, uint8_t value) {
    fake_cart_t *c = context;
    // RAM data and RTC writes must never occur.
    assert(address < 0x8000);
    assert(c->mapper != TPAK_MAPPER_ROM);
    c->writes++;
    if (c->fail_bank && c->output_size && address == 0x2000) {
        return false;
    }
    switch (address) {
        case 0x0000: c->ram_enabled = value == 0x0a; break;
        case 0x2000: case 0x2100: c->low = value; break;
        case 0x3000: c->high = value; break;
        case 0x4000:
            assert(c->mapper != TPAK_MAPPER_MBC2);
            assert(c->mapper != TPAK_MAPPER_MBC3 || value < 4 ||
                   (c->rtc && value >= 8 && value <= 12));
            assert(!c->rumble || value < 8);
            c->select = value;
            break;
        case 0x6000:
            if (c->mapper == TPAK_MAPPER_MBC1) {
                c->mode = value;
            } else {
                assert(c->mapper == TPAK_MAPPER_MBC3 && c->rtc);
                if (value == 0) {
                    c->rtc_latch_zero = true;
                } else {
                    assert(value == 1 && c->rtc_latch_zero);
                    c->rtc_latched = true;
                }
            }
            break;
        default: assert(!"unexpected register");
    }
    return true;
}

static bool fake_read(void *context, uint16_t address, uint8_t *data, size_t size) {
    fake_cart_t *c = context;
    if (c->fail_read && c->output_size) {
        return false;
    }
    if (address >= 0xa000) {
        assert(c->ram_enabled || c->mapper == TPAK_MAPPER_ROM);
        if (c->mapper == TPAK_MAPPER_MBC3 && c->select >= 8) {
            assert(c->rtc && c->rtc_latched && c->select <= 12 && size == 32);
            memset(data, c->rtc_data[c->select - 8], size);
            if (c->rtc_mismatch && ++c->rtc_reads == 2) {
                data[0] ^= 1;
            }
            return true;
        }
        size_t bank = c->mapper == TPAK_MAPPER_MBC1 ? (c->mode ? c->select : 0) : c->select;
        size_t offset = bank * TPAK_RAM_BANK_SIZE + address - 0xa000;
        assert(offset + size <= c->ram_size);
        memcpy(data, c->ram + offset, size);
        c->ram_reads++;
        if (c->mapper == TPAK_MAPPER_MBC2) {
            for (size_t i = 0; i < size; i++) {
                data[i] |= (c->ram_reads & 1) ? 0xf0 : 0x10;
            }
        }
        if (c->change_save && c->ram_reads == 2) {
            data[0] ^= 1;
        }
        return true;
    }
    size_t bank = 0;
    if (address < 0x4000) {
        if (c->mapper == TPAK_MAPPER_MBC1 && c->mode && c->rom_size > 512u * 1024) {
            bank = c->select << (c->mbc1m ? 4 : 5);
        }
    } else {
        switch (c->mapper) {
            case TPAK_MAPPER_ROM: bank = 1; break;
            case TPAK_MAPPER_MBC1:
                bank = c->low ? c->low : 1;
                if (c->rom_size > 512u * 1024) {
                    bank |= (size_t)c->select << (c->mbc1m ? 4 : 5);
                }
                break;
            case TPAK_MAPPER_MBC2: case TPAK_MAPPER_MBC3: bank = c->low ? c->low : 1; break;
            case TPAK_MAPPER_MBC5: bank = c->low | ((size_t)c->high << 8); break;
        }
    }
    size_t offset = bank * TPAK_ROM_BANK_SIZE + (address % TPAK_ROM_BANK_SIZE);
    assert(offset + size <= c->rom_size);
    memcpy(data, c->rom + offset, size);
    if (c->different_header && address == 0x100) {
        data[0] ^= 1;
    }
    return true;
}

static tpak_dump_result_t fake_output(void *context, const uint8_t *data, size_t size) {
    fake_cart_t *c = context;
    if (c->cancel) {
        return TPAK_DUMP_CANCELLED;
    }
    if (c->bad_output) {
        return TPAK_DUMP_OUTPUT;
    }
    size_t total = c->rtc ? sizeof(c->rtc_data) : (c->save ? c->ram_size : c->rom_size);
    const uint8_t *expected = c->rtc ? c->rtc_data : (c->save ? c->ram : c->rom);
    assert(c->output_size + size <= total);
    assert(!memcmp(expected + c->output_size, data, size));
    c->output_size += size;
    return TPAK_DUMP_OK;
}

static tpak_dump_io_t io_for(fake_cart_t *c) {
    return (tpak_dump_io_t){c, fake_read, fake_reg, fake_output};
}

static void test_mapper(tpak_mapper_t mapper, uint8_t type, uint8_t rom_code, uint8_t ram_code) {
    fake_cart_t cart = make_cart(mapper, type, rom_code, ram_code);
    tpak_dump_io_t io = io_for(&cart);
    tpak_cart_info_t info;
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_OK);
    assert(info.mapper == mapper && info.rom_size == cart.rom_size && info.ram_size == cart.ram_size);
    assert(!strcmp(info.title, "TEST___"));
    assert(tpak_cart_dump(&io, &info, false) == TPAK_DUMP_OK);
    assert(cart.output_size == cart.rom_size && !cart.ram_enabled);
    if (cart.ram_size) {
        cart.output_size = 0;
        cart.save = true;
        assert(tpak_cart_dump(&io, &info, true) == TPAK_DUMP_OK);
        assert(cart.output_size == cart.ram_size && !cart.ram_enabled);
        if (mapper == TPAK_MAPPER_ROM) {
            assert(cart.writes == 0);
        }
    } else {
        assert(tpak_cart_dump(&io, &info, true) == TPAK_DUMP_UNSUPPORTED);
    }
    free_cart(&cart);
}

static void test_invalid(void) {
    fake_cart_t c = make_cart(TPAK_MAPPER_MBC1, 3, 3, 3);
    tpak_dump_io_t io = io_for(&c);
    tpak_cart_info_t info;
    c.rom[0x14d] ^= 1;
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_BAD_HEADER);
    c.rom[0x147] = 0xfc;
    update_header(&c);
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_UNSUPPORTED);
    c.rom[0x147] = 3;
    c.rom[0x149] = 4;
    update_header(&c);
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_UNSUPPORTED);
    assert(c.writes == 0);
    free_cart(&c);
}

static void test_multicart(void) {
    fake_cart_t c = make_cart(TPAK_MAPPER_MBC1, 1, 5, 0);
    c.mbc1m = true;
    memcpy(c.rom + 16 * TPAK_ROM_BANK_SIZE + 0x100, c.rom + 0x100, TPAK_CART_HEADER_SIZE);
    update_header(&c);
    tpak_dump_io_t io = io_for(&c);
    tpak_cart_info_t info;
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_UNSUPPORTED);
    assert(!c.ram_enabled && c.mode == 0 && c.select == 0);
    free_cart(&c);
}

static void test_errors(void) {
    fake_cart_t c = make_cart(TPAK_MAPPER_MBC3, 0x10, 3, 3);
    tpak_dump_io_t io = io_for(&c);
    tpak_cart_info_t info;
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_OK);
    assert(info.rtc);
    c.different_header = true;
    assert(tpak_cart_dump(&io, &info, false) == TPAK_DUMP_CHANGED);
    assert(c.writes == 0);
    c.different_header = false;
    c.fail_bank = true;
    assert(tpak_cart_dump(&io, &info, false) == TPAK_DUMP_IO);
    c.fail_bank = false;
    c.output_size = 0;
    c.fail_read = true;
    assert(tpak_cart_dump(&io, &info, false) == TPAK_DUMP_IO);
    c.fail_read = false;
    c.output_size = 0;
    c.rom[0x2000] ^= 1;
    assert(tpak_cart_dump(&io, &info, false) == TPAK_DUMP_CHECKSUM);
    c.rom[0x2000] ^= 1;
    c.output_size = 0;
    c.save = true;
    c.change_save = true;
    assert(tpak_cart_dump(&io, &info, true) == TPAK_DUMP_CHANGED && !c.ram_enabled);
    c.change_save = false;
    c.cancel = true;
    assert(tpak_cart_dump(&io, &info, true) == TPAK_DUMP_CANCELLED && !c.ram_enabled);
    c.cancel = false;
    c.bad_output = true;
    assert(tpak_cart_dump(&io, &info, true) == TPAK_DUMP_OUTPUT && !c.ram_enabled);
    free_cart(&c);
}

static void test_rtc(void) {
    fake_cart_t c = make_cart(TPAK_MAPPER_MBC3, 0x0f, 0, 0);
    c.rtc = true;
    memcpy(c.rtc_data, (uint8_t[]){59, 58, 23, 255, 0xc1}, 5);
    tpak_dump_io_t io = io_for(&c);
    tpak_cart_info_t info;
    assert(tpak_cart_probe(&io, &info) == TPAK_DUMP_OK && info.rtc && !info.ram_size);
    assert(tpak_cart_dump_rtc(&io, &info) == TPAK_DUMP_OK);
    assert(c.output_size == 5 && !c.ram_enabled && c.select == 0);
    c.output_size = 0;
    c.rtc_mismatch = true;
    assert(tpak_cart_dump_rtc(&io, &info) == TPAK_DUMP_CHANGED);
    assert(!c.output_size && !c.ram_enabled && c.select == 0);
    c.rtc_mismatch = false;
    c.cancel = true;
    assert(tpak_cart_dump_rtc(&io, &info) == TPAK_DUMP_CANCELLED);
    assert(!c.ram_enabled && c.select == 0);
    c.cancel = false;
    c.different_header = true;
    unsigned int writes = c.writes;
    assert(tpak_cart_dump_rtc(&io, &info) == TPAK_DUMP_CHANGED && c.writes == writes);
    info.rtc = false;
    assert(tpak_cart_dump_rtc(&io, &info) == TPAK_DUMP_UNSUPPORTED);
    free_cart(&c);
}

static void test_hash(const char *data, uint32_t expected_crc, const char *expected_sha) {
    tpak_hash_t hash;
    tpak_hash_init(&hash);
    for (size_t i = 0; i < strlen(data); i++) {
        tpak_hash_update(&hash, (const uint8_t *)data + i, 1);
    }
    uint32_t crc;
    char sha[65];
    tpak_hash_finish(&hash, &crc, sha);
    assert(crc == expected_crc && !strcmp(sha, expected_sha));
    tpak_hash_init(&hash);
    tpak_hash_update(&hash, (const uint8_t *)data, strlen(data));
    tpak_hash_finish(&hash, &crc, sha);
    assert(crc == expected_crc && !strcmp(sha, expected_sha));
}

int main(void) {
    test_mapper(TPAK_MAPPER_ROM, 0, 0, 0);
    test_mapper(TPAK_MAPPER_ROM, 9, 0, 2);
    test_mapper(TPAK_MAPPER_MBC1, 3, 4, 3);
    test_mapper(TPAK_MAPPER_MBC1, 3, 6, 2);
    test_mapper(TPAK_MAPPER_MBC2, 6, 3, 0);
    test_mapper(TPAK_MAPPER_MBC3, 0x10, 6, 3);
    test_mapper(TPAK_MAPPER_MBC5, 0x1b, 8, 4);
    test_mapper(TPAK_MAPPER_MBC5, 0x1e, 7, 5);
    test_invalid();
    test_multicart();
    test_errors();
    test_rtc();
    test_hash("", 0x00000000u, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    test_hash("abc", 0x352441c2u, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    test_hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 0x171a3f5fu, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    test_hash("123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789", 0xe7d710c5u, "a1aee2684a1098b26ab5a67be456ccb26739109af239b90df61bc3aaec8f8a55");
    puts("Transfer Pak mapper, RTC, hashing and error handling tests passed");
    return 0;
}
