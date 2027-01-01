/**
 * @file ed64_pseudo_state.h
 * @brief Persistent EverDrive save-writeback state for carts that don't support save-writeback (reset-button flow on V-series).
 * @ingroup flashcart
 */

#ifndef FLASHCART_ED64_PSEUDO_STATE_H__
#define FLASHCART_ED64_PSEUDO_STATE_H__

#include <stdbool.h>

#include "../flashcart.h"

/** @brief Longest save path the state file can hold: the INI parser limits values to 255 characters. */
#define ED64_PSEUDO_STATE_PATH_MAX (255)

/** @brief EverDrive pseudo save-writeback state (reset-button flow on V-series). */
typedef struct {
    bool is_expecting_save_writeback;
    bool is_fram_save_type;
    flashcart_save_type_t save_type;
    char *last_save_path;
} ed64_pseudo_writeback_t;

void ed64_pseudo_state_init (const char *path);
/** @brief Load the state. A missing file is an empty state. Returns false, and leaves the state alone, if the file could not be read. */
bool ed64_pseudo_state_load (ed64_pseudo_writeback_t *state);
/** @brief Save the state. Returns false if it could not be written. */
bool ed64_pseudo_state_save (ed64_pseudo_writeback_t *state);
void ed64_pseudo_state_free (ed64_pseudo_writeback_t *state);

#endif
