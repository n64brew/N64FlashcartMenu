/**
 * @file bookkeeping.h
 * @brief Bookkeeping of loaded ROMs.
 * @ingroup menu 
 */

#ifndef BOOKKEEPING_H__
#define BOOKKEEPING_H__

#include "path.h"

#define FAVORITES_COUNT 32 /**< Maximum number of favorite items */
#define HISTORY_COUNT 8 /**< Maximum number of history items */

/** @brief Bookkeeping item types enumeration */
typedef enum {
    BOOKKEEPING_TYPE_EMPTY, /**< Empty item */
    BOOKKEEPING_TYPE_ROM, /**< ROM item */
    BOOKKEEPING_TYPE_DISK, /**< Disk item */
    BOOKKEEPING_TYPE_PATCH, /**< ROM patch item with base ROM */
    BOOKKEEPING_TYPE_FOLDER, /**< Root-relative directory favorite */
} bookkeeping_item_types_t;

/** @brief Bookkeeping item structure */
typedef struct {
    path_t *primary_path; /**< Primary path */
    path_t *secondary_path; /**< Secondary path */
    bookkeeping_item_types_t bookkeeping_type; /**< Bookkeeping item type */
} bookkeeping_item_t;

/** @brief ROM bookkeeping structure */
typedef struct {
    bookkeeping_item_t history_items[HISTORY_COUNT]; /**< History items */
    bookkeeping_item_t favorite_items[FAVORITES_COUNT]; /**< Favorite items */
} bookkeeping_t;

/**
 * @brief Initialize ROM bookkeeping path.
 * 
 * @param path The path to initialize.
 */
void bookkeeping_init(char *path);

/**
 * @brief Load ROM bookkeeping.
 * 
 * @param history Pointer to the bookkeeping structure to load.
 */
void bookkeeping_load(bookkeeping_t *history);

/**
 * @brief Save ROM bookkeeping.
 * 
 * @param history Pointer to the bookkeeping structure to save.
 */
bool bookkeeping_save(bookkeeping_t *history);

/** @brief Whether history and favorites can be persisted in this session. */
bool bookkeeping_is_available(void);

/**
 * @brief Add a ROM to the history.
 * 
 * @param bookkeeping The bookkeeping structure.
 * @param primary_path The primary path of the ROM.
 * @param secondary_path The secondary path of the ROM.
 * @param type The type of the bookkeeping item.
 */
void bookkeeping_history_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type);

/** @brief Result of adding or removing a favorite. */
typedef enum {
    FAVORITE_OK,
    FAVORITE_FULL,
    FAVORITE_INVALID,
    FAVORITE_IO_ERROR,
} favorite_result_t;

/** @brief True if a folder path can be safely persisted and opened. */
bool bookkeeping_folder_path_valid(const char *path);

/**
 * @brief Add a ROM, disk, patch or folder to favorites.
 * 
 * @param bookkeeping The bookkeeping structure.
 * @param primary_path The primary path of the ROM.
 * @param secondary_path The secondary path of the ROM.
 * @param type The type of the bookkeeping item.
 * @return Result of the operation.
 */
favorite_result_t bookkeeping_favorite_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type);

/**
 * @brief Remove an item from the favorites.
 * 
 * @param bookkeeping The bookkeeping structure.
 * @param selection The index of the favorite item to remove.
 */
favorite_result_t bookkeeping_favorite_remove(bookkeeping_t *bookkeeping, int selection);

#endif /* BOOKKEEPING_H__ */
