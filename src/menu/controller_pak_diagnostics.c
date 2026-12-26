#include "controller_pak_diagnostics.h"

#include <string.h>

/*
 * Standard single-bank Controller Pak layout: redundant ID blocks at 0x20,
 * 0x60, 0x80 and 0xC0; primary/backup FATs at 0x100/0x200; 16 notes
 * at 0x300. Data pages are 5..127. Read big-endian fields explicitly so
 * the same parser is exercised by little-endian host tests.
 *
 * Do not use cpakfs_fsck, even with fix_errors=false: the pinned SDK
 * may probe banks with temporary writes if no valid ID exists.
 */
static unsigned read_be16(const uint8_t *p) {
    return ((unsigned)p[0] << 8) | p[1];
}

static bool id_valid(const uint8_t *id) {
    uint16_t sum = 0;
    for (unsigned i = 0; i < 28; i += 2) {
        sum += read_be16(id + i);
    }
    return id[26] >= 1 && id[26] <= 62 &&
           sum == read_be16(id + 28) &&
           (uint16_t)(0xFFF2 - sum) == read_be16(id + 30);
}

static bool fat_valid(const uint8_t *fat) {
    uint8_t full = 0, data = 0;
    for (unsigned i = 2; i < CPAK_DIAG_PAGE_SIZE; i++) {
        full += fat[i];
        if (i >= 10) data += fat[i];
    }
    // Some valid paks omit reserved entries from the checksum.
    return fat[1] == full || fat[1] == data;
}

static bool data_page(unsigned page) {
    return page >= 5 && page < 128;
}

static bool note_code_present(const uint8_t *note) {
    return (note[0] || note[1] || note[2] || note[3]) && (note[4] || note[5]);
}

static cpak_diag_layout_t check_metadata(cpak_diag_t *diag) {
    static const unsigned id_offsets[] = {0x20, 0x60, 0x80, 0xC0};
    const uint8_t *id = NULL;
    bool warning = false;

    for (unsigned i = 0; i < sizeof(id_offsets) / sizeof(id_offsets[0]); i++) {
        const uint8_t *copy = diag->metadata + id_offsets[i];
        if (!id_valid(copy)) {
            warning = true;
            continue;
        }
        if (!id) {
            id = copy;
        } else if (id[26] != copy[26]) {
            // Conflicting valid size fields: do not guess the layout.
            return CPAK_DIAG_LAYOUT_INVALID;
        } else if (memcmp(id, copy, 32) != 0) {
            warning = true;
        }
    }
    if (!id) return CPAK_DIAG_LAYOUT_INVALID;
    if (id[26] != 1) return CPAK_DIAG_LAYOUT_MULTIBANK;
    if (!(id[25] & 1)) warning = true;

    const uint8_t *primary = diag->metadata + 0x100;
    const uint8_t *backup = diag->metadata + 0x200;
    bool primary_ok = fat_valid(primary);
    bool backup_ok = fat_valid(backup);
    if (!primary_ok && !backup_ok) return CPAK_DIAG_LAYOUT_INVALID;
    if (!primary_ok || !backup_ok || memcmp(primary, backup, CPAK_DIAG_PAGE_SIZE) != 0)
        warning = true;
    const uint8_t *fat = primary_ok ? primary : backup;
    if (fat[0] != 0) warning = true;
    for (unsigned i = 1; i < 5; i++) {
        if (read_be16(fat + 2 * i) != 0) warning = true;
    }

    // Validate occupied note chains with a shared visited map. This detects
    // loops, cross-linked notes, invalid page numbers and premature free pages.
    bool visited[128] = {0};
    unsigned notes = 0;
    for (unsigned i = 0; i < CPAK_DIAG_NOTES; i++) {
        const uint8_t *note = diag->metadata + 0x300 + i * 32;
        unsigned page = read_be16(note + 6);
        if (!(note[8] & 2)) {
            // An apparently live but unmarked note is suspicious, not an empty
            // slot we can confidently count. Do not report usage in this case.
            if (note_code_present(note) && note[16] && data_page(page) &&
                read_be16(fat + 2 * page) != 3)
                return CPAK_DIAG_LAYOUT_INVALID;
            continue;
        }
        notes++;
        if (!note_code_present(note)) return CPAK_DIAG_LAYOUT_INVALID;
        for (;;) {
            if (!data_page(page) || visited[page]) return CPAK_DIAG_LAYOUT_INVALID;
            visited[page] = true;
            page = read_be16(fat + 2 * page);
            if (page == 1) break;
        }
    }

    unsigned free_pages = 0;
    for (unsigned i = 5; i < 128; i++) {
        unsigned next = read_be16(fat + 2 * i);
        if (next == 3) {
            if (visited[i]) return CPAK_DIAG_LAYOUT_INVALID;
            free_pages++;
        } else if (!visited[i]) {
            // Orphaned allocation or invalid FAT entry.
            return CPAK_DIAG_LAYOUT_INVALID;
        }
    }

    diag->free_pages = free_pages;
    diag->used_pages = CPAK_DIAG_DATA_PAGES - free_pages;
    diag->notes = notes;
    return warning ? CPAK_DIAG_LAYOUT_WARNING : CPAK_DIAG_LAYOUT_OK;
}

void cpak_diag_start(cpak_diag_t *diag) {
    *diag = (cpak_diag_t){ .status = CPAK_DIAG_READING };
}

void cpak_diag_step(cpak_diag_t *diag, cpak_diag_read_fn read, void *ctx) {
    if (diag->status != CPAK_DIAG_READING) return;

    uint8_t page[CPAK_DIAG_PAGE_SIZE];
    if (read(ctx, (uint16_t)diag->bytes_read, page, sizeof(page)) != (int)sizeof(page)) {
        diag->status = CPAK_DIAG_READ_ERROR;
        return;
    }

    if (diag->bytes_read < CPAK_DIAG_METADATA_SIZE)
        memcpy(diag->metadata + diag->bytes_read, page, sizeof(page));
    diag->bytes_read += sizeof(page);

    if (diag->bytes_read == CPAK_DIAG_BANK_SIZE) {
        diag->layout = check_metadata(diag);
        diag->status = CPAK_DIAG_COMPLETE;
    }
}
