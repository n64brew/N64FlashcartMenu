/** Read-only Controller Pak diagnostic scan and standard layout checks. */
#ifndef CONTROLLER_PAK_DIAGNOSTICS_H__
#define CONTROLLER_PAK_DIAGNOSTICS_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CPAK_DIAG_PAGE_SIZE 256
#define CPAK_DIAG_BANK_SIZE 32768
#define CPAK_DIAG_METADATA_SIZE (5 * CPAK_DIAG_PAGE_SIZE)
#define CPAK_DIAG_DATA_PAGES 123
#define CPAK_DIAG_NOTES 16

typedef enum {
    CPAK_DIAG_IDLE,
    CPAK_DIAG_READING,
    CPAK_DIAG_COMPLETE,
    CPAK_DIAG_READ_ERROR,
} cpak_diag_status_t;

typedef enum {
    CPAK_DIAG_LAYOUT_INVALID,
    CPAK_DIAG_LAYOUT_MULTIBANK,
    CPAK_DIAG_LAYOUT_OK,
    CPAK_DIAG_LAYOUT_WARNING,
} cpak_diag_layout_t;

typedef struct {
    cpak_diag_status_t status;
    cpak_diag_layout_t layout;
    unsigned bytes_read;
    unsigned free_pages;
    unsigned used_pages;
    unsigned notes;
    uint8_t metadata[CPAK_DIAG_METADATA_SIZE];
} cpak_diag_t;

/** Reader returns exactly len bytes on success; any other result is a failure. */
typedef int (*cpak_diag_read_fn)(void *ctx, uint16_t address, void *buffer, size_t len);

void cpak_diag_start(cpak_diag_t *diag);
/** Read at most one 256-byte page. No writes, mounting or hardware bank probes. */
void cpak_diag_step(cpak_diag_t *diag, cpak_diag_read_fn read, void *ctx);

#endif
