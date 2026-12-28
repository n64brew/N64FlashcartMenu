// In-memory FatFs fault injection. No SD card or real save files are opened.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fatfs/ff.h>

static bool out_of_memory;
static void *test_malloc (size_t bytes) {
    return out_of_memory ? NULL : malloc(bytes);
}

#define malloc test_malloc
#include "../src/menu/save_replace.c"
#undef malloc

static struct {
    char name[300];
    unsigned char data[3000];
    size_t size;
} files[8];
static int input, output, renames, fail_rename;
static bool short_write, fail_close, fail_rollback, fail_read;
static char backup[SAVE_NAME_BYTES];

static int lookup (const char *path) {
    for (int i = 0; i < 8; i++) {
        if (!strcmp(path, files[i].name)) {
            return i;
        }
    }
    return -1;
}

static int add (const char *name, size_t size, int value) {
    int i = lookup("");
    assert(i >= 0 && strlen(name) < sizeof(files[i].name));
    strcpy(files[i].name, name);
    files[i].size = size;
    memset(files[i].data, value, size);
    return i;
}

FRESULT f_stat (const char *path, FILINFO *info) {
    if (info) {
        info->fattrib = 0;
    }
    return lookup(path) < 0 ? FR_NO_FILE : FR_OK;
}

FRESULT f_open (FIL *file, const char *path, BYTE mode) {
    memset(file, 0, sizeof(*file));
    if (mode == FA_READ) {
        input = lookup(path);
        if (input < 0) {
            return FR_NO_FILE;
        }
        file->obj.objsize = files[input].size;
    } else {
        assert(mode == (FA_WRITE | FA_CREATE_NEW));
        if (lookup(path) >= 0) {
            return FR_EXIST;
        }
        output = add(path, 0, 0);
    }
    return FR_OK;
}

FRESULT f_read (FIL *file, void *data, UINT count, UINT *bytes) {
    if (fail_read) {
        return FR_DISK_ERR;
    }
    assert(file->fptr + count <= files[input].size);
    memcpy(data, files[input].data + file->fptr, count);
    file->fptr += count;
    *bytes = count;
    return FR_OK;
}

FRESULT f_write (FIL *file, const void *data, UINT count, UINT *bytes) {
    if (short_write && file->fptr) {
        count /= 2;
    }
    assert(file->fptr <= 3000 && count <= 3000 - file->fptr);
    memcpy(files[output].data + file->fptr, data, count);
    file->fptr += count;
    files[output].size = file->fptr;
    *bytes = count;
    return FR_OK;
}

FRESULT f_close (FIL *file) {
    return fail_close && !f_size(file) ? FR_DISK_ERR : FR_OK;
}

FRESULT f_unlink (const char *path) {
    assert(lookup(path) == output);
    files[output].name[0] = 0;
    return FR_OK;
}

FRESULT f_rename (const char *old, const char *name) {
    int index = lookup(old);
    assert(index >= 0 && lookup(name) < 0);
    if (++renames == fail_rename || (renames == 3 && fail_rollback)) {
        return FR_DISK_ERR;
    }
    strcpy(files[index].name, name);
    return FR_OK;
}

static void check (const char *name, size_t size, int value) {
    int i = lookup(name);
    assert(i >= 0 && files[i].size == size);
    for (size_t j = 0; j < size; j++) {
        assert(files[i].data[j] == value);
    }
}

static void reset (bool existing) {
    memset(files, 0, sizeof(files));
    fail_rename = renames = 0;
    short_write = fail_close = fail_rollback = fail_read = out_of_memory = false;
    add("/chosen.sav", 2500, 1);
    add("/game (backup 1).sav", 10, 2);
    add("/save1.tmp", 5, 3);
    if (existing) {
        add("/game.sav", 50, 4);
    }
}

static char *replace (int count) {
    char *error = save_replace("/chosen.sav", "/game.sav", count, backup);
    check("/chosen.sav", 2500, 1);
    check("/game (backup 1).sav", 10, 2);
    check("/save1.tmp", 5, 3);
    assert(lookup("/save2.tmp") < 0);
    return error;
}

int main (void) {
    for (int existing = 0; existing <= 1; existing++) {
        for (int fault = 0; fault < 5; fault++) {
            reset(existing);
            short_write = fault == 0;
            fail_close = fault == 1;
            fail_read = fault == 2;
            out_of_memory = fault == 3;
            fail_rename = fault == 4;
            assert(replace(4));
            assert(lookup("/game (backup 2).sav") < 0);
            if (existing) {
                check("/game.sav", 50, 4);
            } else {
                assert(lookup("/game.sav") < 0);
            }
        }
        reset(existing);
        assert(!replace(255));
        check("/game.sav", 2500, 1);
        if (existing) {
            check("/game (backup 2).sav", 50, 4);
            assert(!strcmp(backup, "game (backup 2).sav"));
        } else {
            assert(!backup[0]);
        }
    }

    reset(true);
    assert(replace(256) && !renames);
    check("/game.sav", 50, 4);
    for (int rollback = 0; rollback <= 1; rollback++) {
        reset(true);
        fail_rename = 2;
        fail_rollback = rollback;
        assert(replace(4));
        check(rollback ? "/game (backup 2).sav" : "/game.sav", 50, 4);
    }

    reset(false);
    char path[257] = "/";
    memset(path + 1, 'a', 239);
    strcpy(path + 240, "€12345678.sav");
    assert(strlen(path) == 255);
    add(path, 50, 4);
    assert(!save_replace("/chosen.sav", path, 4, backup));
    assert(!strcmp(backup + 239, " (backup 1).sav"));
    assert(strlen(backup) <= 255);
    check(path, 2500, 1);
    puts("Save replacement checks passed");
    return 0;
}
