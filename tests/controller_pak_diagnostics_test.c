#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "menu/controller_pak_diagnostics.h"

typedef struct {
    uint8_t image[CPAK_DIAG_BANK_SIZE];
    unsigned calls;
    int failure_address;
    bool short_read;
} fixture_t;

static void put16(uint8_t *p, unsigned value) {
    p[0] = value >> 8;
    p[1] = value;
}

static void make_id(uint8_t *id, unsigned banks) {
    memset(id, 0, 32);
    id[0] = 42;
    id[25] = 1;
    id[26] = banks;
    unsigned sum = 0;
    for (unsigned i = 0; i < 28; i += 2)
        sum += ((unsigned)id[i] << 8) | id[i + 1];
    put16(id + 28, sum);
    put16(id + 30, 0xFFF2 - sum);
}

static void checksum_fat(uint8_t *fat) {
    unsigned sum = 0;
    for (unsigned i = 2; i < CPAK_DIAG_PAGE_SIZE; i++) sum += fat[i];
    fat[1] = sum;
}

static void sync_fats(fixture_t *f) {
    checksum_fat(f->image + 0x100);
    memcpy(f->image + 0x200, f->image + 0x100, CPAK_DIAG_PAGE_SIZE);
}

static void init_fixture(fixture_t *f) {
    memset(f, 0, sizeof(*f));
    f->failure_address = -1;
    unsigned offsets[] = {0x20, 0x60, 0x80, 0xC0};
    for (unsigned i = 0; i < 4; i++) make_id(f->image + offsets[i], 1);
    for (unsigned i = 5; i < 128; i++) put16(f->image + 0x100 + 2*i, 3);
    sync_fats(f);
}

static void note(fixture_t *f, unsigned index, unsigned page) {
    uint8_t *n = f->image + 0x300 + 32 * index;
    memcpy(n, "NABE01", 6);
    put16(n + 6, page);
    n[8] = 2;
    n[16] = 0x1A;
}

static int reader(void *ctx, uint16_t address, void *buffer, size_t len) {
    fixture_t *f = ctx;
    assert(len == CPAK_DIAG_PAGE_SIZE);
    assert(address == f->calls * CPAK_DIAG_PAGE_SIZE);
    assert((size_t)address + len <= sizeof(f->image));
    f->calls++;
    if (address == f->failure_address)
        return f->short_read ? (int)len - 1 : -1;
    memcpy(buffer, f->image + address, len);
    return (int)len;
}

static cpak_diag_t scan(fixture_t *f) {
    cpak_diag_t d;
    f->calls = 0;
    cpak_diag_start(&d);
    assert(d.status == CPAK_DIAG_READING && d.bytes_read == 0);
    for (unsigned i = 0; i < 128; i++) {
        unsigned old = f->calls;
        cpak_diag_step(&d, reader, f);
        assert(f->calls <= old + 1);
    }
    unsigned calls = f->calls;
    cpak_diag_step(&d, reader, f);
    assert(f->calls == calls);
    return d;
}

static void assert_invalid(fixture_t *f) {
    cpak_diag_t d = scan(f);
    assert(d.status == CPAK_DIAG_COMPLETE && d.bytes_read == CPAK_DIAG_BANK_SIZE);
    assert(d.layout == CPAK_DIAG_LAYOUT_INVALID);
    assert(!d.free_pages && !d.used_pages && !d.notes);
}

static void test_empty_and_populated(void) {
    fixture_t f;
    init_fixture(&f);
    cpak_diag_t d = scan(&f);
    assert(d.status == CPAK_DIAG_COMPLETE && f.calls == 128);
    assert(d.layout == CPAK_DIAG_LAYOUT_OK && d.free_pages == 123 && !d.used_pages && !d.notes);
    note(&f, 0, 5);
    note(&f, 15, 127);
    put16(f.image + 0x100 + 2*5, 6);
    put16(f.image + 0x100 + 2*6, 1);
    put16(f.image + 0x100 + 2*127, 1);
    sync_fats(&f);
    d = scan(&f);
    assert(d.layout == CPAK_DIAG_LAYOUT_OK && d.free_pages == 120 && d.used_pages == 3 && d.notes == 2);
}

static void test_full_pak(void) {
    fixture_t f;
    init_fixture(&f);
    note(&f, 0, 5);
    for (unsigned i = 5; i < 128; i++) put16(f.image + 0x100 + 2*i, i == 127 ? 1 : i + 1);
    sync_fats(&f);
    cpak_diag_t d = scan(&f);
    assert(d.layout == CPAK_DIAG_LAYOUT_OK && d.used_pages == 123 && d.free_pages == 0 && d.notes == 1);
}

static void test_short_and_failed_read(void) {
    fixture_t f;
    init_fixture(&f);
    f.failure_address = 0x1000;
    cpak_diag_t d = scan(&f);
    assert(d.status == CPAK_DIAG_READ_ERROR && d.bytes_read == 0x1000 && f.calls == 17);
    f.short_read = true;
    d = scan(&f);
    assert(d.status == CPAK_DIAG_READ_ERROR && d.bytes_read == 0x1000 && f.calls == 17);
    f.failure_address = -1;
    d = scan(&f);
    assert(d.layout == CPAK_DIAG_LAYOUT_OK && d.status == CPAK_DIAG_COMPLETE);
}

static void test_redundancy(void) {
    fixture_t f;
    init_fixture(&f);
    f.image[0x20 + 28] ^= 1; // Bad ID copy, other copies remain valid.
    f.image[0x100 + 1] ^= 1; // Primary FAT checksum invalid.
    cpak_diag_t d = scan(&f);
    assert(d.layout == CPAK_DIAG_LAYOUT_WARNING && d.free_pages == 123);
    f.image[0x200 + 1] ^= 1; // Neither FAT usable.
    assert_invalid(&f);
    init_fixture(&f);
    f.image[0x200 + 2] = 1; // Alternate FAT copy differs, but is checksummed.
    checksum_fat(f.image + 0x200);
    d = scan(&f);
    assert(d.layout == CPAK_DIAG_LAYOUT_WARNING && d.free_pages == 123);
}

static void test_id_and_multibank(void) {
    fixture_t f;
    init_fixture(&f);
    memset(f.image, 0, 256); // No valid ID, never probe or guess.
    assert_invalid(&f);
    init_fixture(&f);
    make_id(f.image + 0x20, 2);
    assert_invalid(&f); // Conflicting valid sizes.
    unsigned offsets[] = {0x20, 0x60, 0x80, 0xC0};
    for (unsigned i = 0; i < 4; i++) make_id(f.image + offsets[i], 2);
    cpak_diag_t d = scan(&f);
    assert(d.layout == CPAK_DIAG_LAYOUT_MULTIBANK && d.status == CPAK_DIAG_COMPLETE);
    assert(!d.used_pages && !d.free_pages && !d.notes);
}

static void test_bad_chains(void) {
    fixture_t f;
    init_fixture(&f);
    note(&f, 0, 5);
    put16(f.image + 0x100 + 2*5, 5); // Loop.
    sync_fats(&f);
    assert_invalid(&f);
    put16(f.image + 0x100 + 2*5, 0x0105); // Out-of-bank pointer.
    sync_fats(&f);
    assert_invalid(&f);
    put16(f.image + 0x100 + 2*5, 3); // Free page referenced by note.
    sync_fats(&f);
    assert_invalid(&f);
    put16(f.image + 0x100 + 2*5, 1);
    note(&f, 1, 5); // Shared data page.
    sync_fats(&f);
    assert_invalid(&f);
    memset(f.image + 0x300, 0, 512); // Orphan.
    assert_invalid(&f);
}

static void test_unmarked_note_and_restarts(void) {
    fixture_t f;
    init_fixture(&f);
    note(&f, 0, 5);
    f.image[0x300 + 8] = 0;
    put16(f.image + 0x100 + 2*5, 1);
    sync_fats(&f);
    assert_invalid(&f);
    cpak_diag_t d;
    f.calls = 0;
    cpak_diag_start(&d);
    cpak_diag_step(&d, reader, &f);
    assert(d.bytes_read == 256);
    cpak_diag_start(&d);
    assert(!d.bytes_read && !d.notes && d.status == CPAK_DIAG_READING);
    assert(d.metadata[0x20] == 0);
}

int main(void) {
    test_empty_and_populated();
    test_full_pak();
    test_short_and_failed_read();
    test_redundancy();
    test_id_and_multibank();
    test_bad_chains();
    test_unmarked_note_and_restarts();
    puts("Controller Pak diagnostics: 7 cases passed");
    return 0;
}
