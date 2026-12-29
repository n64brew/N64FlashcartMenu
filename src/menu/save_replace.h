#ifndef SAVE_REPLACE_H
#define SAVE_REPLACE_H

#include <stddef.h>

#define SAVE_PICKER_MAX_ENTRIES 256
#define SAVE_NAME_BYTES 256

/** Replace a save using FatFs paths. Returns an error message or NULL on success. */
char *save_replace(const char *source, const char *target, size_t entries, char backup_name[SAVE_NAME_BYTES]);

#endif
