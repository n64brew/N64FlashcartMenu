#ifndef TRANSFER_PAK_H__
#define TRANSFER_PAK_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TPAK_CART_HEADER_SIZE 80
#define TPAK_ROM_BANK_SIZE 0x4000
#define TPAK_RAM_BANK_SIZE 0x2000

typedef enum {
    TPAK_MAPPER_ROM,
    TPAK_MAPPER_MBC1,
    TPAK_MAPPER_MBC2,
    TPAK_MAPPER_MBC3,
    TPAK_MAPPER_MBC5,
} tpak_mapper_t;

typedef enum {
    TPAK_DUMP_OK,
    TPAK_DUMP_BAD_HEADER,
    TPAK_DUMP_UNSUPPORTED,
    TPAK_DUMP_IO,
    TPAK_DUMP_CHANGED,
    TPAK_DUMP_CHECKSUM,
    TPAK_DUMP_OUTPUT,
    TPAK_DUMP_VERIFY,
    TPAK_DUMP_CANCELLED,
} tpak_dump_result_t;

typedef struct {
    uint8_t header[TPAK_CART_HEADER_SIZE];
    char title[17];
    tpak_mapper_t mapper;
    uint32_t rom_size;
    uint32_t ram_size;
    uint16_t checksum;
    bool color;
    bool battery;
    bool rtc;
    bool rumble;
} tpak_cart_info_t;

/* Only mapper control registers below 0x8000 may be written. No cartridge
 * RAM or RTC data writes are required to make a backup. */
typedef struct {
    void *context;
    bool (*read)(void *context, uint16_t address, uint8_t *data, size_t size);
    bool (*reg)(void *context, uint16_t address, uint8_t value);
    tpak_dump_result_t (*output)(void *context, const uint8_t *data, size_t size);
} tpak_dump_io_t;

tpak_dump_result_t tpak_cart_probe(const tpak_dump_io_t *io, tpak_cart_info_t *info);
tpak_dump_result_t tpak_cart_dump(const tpak_dump_io_t *io, const tpak_cart_info_t *info, bool save);
tpak_dump_result_t tpak_cart_dump_rtc(const tpak_dump_io_t *io, const tpak_cart_info_t *info);
const char *tpak_mapper_name(tpak_mapper_t mapper);
const char *tpak_dump_error(tpak_dump_result_t result);

#endif
