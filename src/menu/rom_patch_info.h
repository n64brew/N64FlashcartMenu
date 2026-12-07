#ifndef ROM_PATCH_INFO_H
#define ROM_PATCH_INFO_H

#include <stdbool.h>
#include <stdint.h>
#include "path.h"

typedef enum {
    ROM_PATCH_OK,
    ROM_PATCH_ERR_NO_FILE,
    ROM_PATCH_ERR_INVALID,
    ROM_PATCH_ERR_MISMATCH,
    ROM_PATCH_ERR_UNSUPPORTED,
    ROM_PATCH_ERR_IO,
    ROM_PATCH_ERR_TOO_LARGE,
} rom_patch_err_t;

typedef void rom_patch_progress_callback_t(float progress);

rom_patch_err_t rom_patch_apply_ips(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress
);
rom_patch_err_t rom_patch_preflight_bps(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_preflight_ups(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_preflight_ips(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_preflight_aps(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_preflight_xdelta(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_apply_bps(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress,
    bool prevalidated
);
rom_patch_err_t rom_patch_apply_ups(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_apply_aps(path_t *rom_path, path_t *patch_path, rom_patch_progress_callback_t *progress);
rom_patch_err_t rom_patch_apply_xdelta(
    path_t *rom_path,
    path_t *patch_path,
    rom_patch_progress_callback_t *progress
);

#endif
