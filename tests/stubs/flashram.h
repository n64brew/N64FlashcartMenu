#ifndef TESTS_FLASHRAM_H
#define TESTS_FLASHRAM_H
#include <stdbool.h>
#include <stddef.h>
bool flashram_init (void *type, void *id);
int flashram_read (void *data, size_t offset, size_t size);
int flashram_write (const void *data, size_t offset, size_t size);
#endif
