#ifndef SHADOW_CPAK_H__
#define SHADOW_CPAK_H__

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define SHADOW_CPAK_DIRECTORY "cpak_saves/shadow"

typedef enum {
    SHADOW_CPAK_OK,
    SHADOW_CPAK_ERR_NO_PAK,
    SHADOW_CPAK_ERR_RECOVERY_NO_PAK,
    SHADOW_CPAK_ERR_IO,
    SHADOW_CPAK_ERR_PAK_MISMATCH,
    SHADOW_CPAK_ERR_GENERIC_SERIAL,
    SHADOW_CPAK_ERR_STATE,
    SHADOW_CPAK_ERR_ALLOC,
    SHADOW_CPAK_ERR_ARGS,
} shadow_cpak_err_t;

typedef void (*shadow_cpak_progress_callback_t)(float progress, const char *operation);

bool shadow_cpak_recovery_pending(const char *storage_prefix);

shadow_cpak_err_t shadow_cpak_prepare(
    const char *storage_prefix,
    const char game_code[4],
    unsigned int controller_port,
    shadow_cpak_progress_callback_t progress
);

shadow_cpak_err_t shadow_cpak_finish(
    const char *storage_prefix,
    shadow_cpak_progress_callback_t progress
);

shadow_cpak_err_t shadow_cpak_cancel(
    const char *storage_prefix,
    shadow_cpak_progress_callback_t progress
);

shadow_cpak_err_t shadow_cpak_abandon(const char *storage_prefix);

char *shadow_cpak_error_message(shadow_cpak_err_t error);

#endif
