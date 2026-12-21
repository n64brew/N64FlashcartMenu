/**
 * @file gameinfo.c
 * @brief 读取随 ROM 内置的游戏资料表。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gameinfo.h"

#define GAMEINFO_ROM_PATH "rom:/menu/gameinfo.db"

typedef struct {
    char key[9];
    gameinfo_t info;
} gameinfo_entry_t;

static gameinfo_entry_t *entries;
static size_t entry_count;
static size_t entry_capacity;
static gameinfo_t region_fallback;

static void free_info(gameinfo_t *info) {
    free((void *)info->developers);
    free((void *)info->publishers);
    free((void *)info->release);
    free((void *)info->genre);
    memset(info, 0, sizeof(*info));
}

void gameinfo_free(void) {
    for (size_t i = 0; i < entry_count; i++) {
        free_info(&entries[i].info);
    }
    free(entries);
    entries = NULL;
    entry_count = 0;
    entry_capacity = 0;
    memset(&region_fallback, 0, sizeof(region_fallback));
}

static gameinfo_entry_t *find_key(const char *key) {
    for (size_t i = 0; i < entry_count; i++) {
        if (strcmp(entries[i].key, key) == 0) return &entries[i];
    }
    return NULL;
}

static char *next_field(char **cursor) {
    if (!cursor || !*cursor) return "";
    char *field = *cursor;
    char *tab = strchr(field, '\t');
    if (tab) {
        *tab = '\0';
        *cursor = tab + 1;
    } else {
        *cursor = NULL;
    }
    size_t length = strlen(field);
    while (length && (field[length - 1] == '\r' || field[length - 1] == '\n' ||
                      field[length - 1] == ' ')) {
        field[--length] = '\0';
    }
    return field;
}

static bool load_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;

    char line[512];
    while (fgets(line, sizeof(line), file)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        char *copy = strdup(line);
        if (!copy) continue;
        char *cursor = copy;
        char *key = next_field(&cursor);
        size_t key_length = strlen(key);
        if (key_length != 4 && key_length != 8) {
            free(copy);
            continue;
        }

        char *developers = next_field(&cursor);
        char *publishers = next_field(&cursor);
        char *release = next_field(&cursor);
        char *players = next_field(&cursor);
        char *genre = next_field(&cursor);

        char *developer_copy = strdup(developers);
        char *publisher_copy = strdup(publishers);
        char *release_copy = strdup(release);
        char *genre_copy = strdup(genre);
        if (!developer_copy || !publisher_copy || !release_copy || !genre_copy) {
            free(developer_copy);
            free(publisher_copy);
            free(release_copy);
            free(genre_copy);
            free(copy);
            continue;
        }

        gameinfo_entry_t *entry = find_key(key);
        if (!entry) {
            if (entry_count == entry_capacity) {
                size_t new_capacity = entry_capacity ? entry_capacity * 2 : 128;
                gameinfo_entry_t *new_entries = realloc(
                    entries, new_capacity * sizeof(*entries));
                if (!new_entries) {
                    free(developer_copy);
                    free(publisher_copy);
                    free(release_copy);
                    free(genre_copy);
                    free(copy);
                    continue;
                }
                entries = new_entries;
                entry_capacity = new_capacity;
            }
            entry = &entries[entry_count++];
            memset(entry, 0, sizeof(*entry));
        } else {
            free_info(&entry->info);
        }

        snprintf(entry->key, sizeof(entry->key), "%s", key);
        entry->info.developers = developer_copy;
        entry->info.publishers = publisher_copy;
        entry->info.release = release_copy;
        entry->info.players = atoi(players);
        entry->info.genre = genre_copy;
        free(copy);
    }

    fclose(file);
    return true;
}

void gameinfo_init(void) {
    gameinfo_free();
    load_file(GAMEINFO_ROM_PATH);
}

int gameinfo_count(void) {
    return (int)entry_count;
}

const gameinfo_t *gameinfo_find(const char game_code[4], const char *signature) {
    if (signature && signature[0]) {
        gameinfo_entry_t *entry = find_key(signature);
        if (entry) return &entry->info;
    }
    if (!game_code) return NULL;

    char key[5] = { game_code[0], game_code[1], game_code[2], game_code[3], '\0' };
    gameinfo_entry_t *entry = find_key(key);
    if (entry) return &entry->info;

    for (size_t i = 0; i < entry_count; i++) {
        if (strlen(entries[i].key) == 4 && strncmp(entries[i].key, key, 3) == 0) {
            region_fallback = entries[i].info;
            region_fallback.release = "";
            return &region_fallback;
        }
    }
    return NULL;
}

const char *gameinfo_year(const gameinfo_t *info, char *buffer, int length) {
    if (!info || !info->release || strlen(info->release) < 4 || !buffer || length < 5) {
        return NULL;
    }
    snprintf(buffer, (size_t)length, "%.4s", info->release);
    return buffer;
}
