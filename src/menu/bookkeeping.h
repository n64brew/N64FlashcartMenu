/**
 * @file bookkeeping.h
 * @brief 已加载 ROM 的记录管理。
 * @ingroup menu
 */

#ifndef BOOKKEEPING_H__
#define BOOKKEEPING_H__

#include "path.h"

#define FAVORITES_COUNT 256 /**< 收藏项的最大数量 */
#define HISTORY_COUNT 50 /**< 历史项的最大数量 */

/** @brief 记录项类型枚举 */
typedef enum {
    BOOKKEEPING_TYPE_EMPTY, /**< 空项 */
    BOOKKEEPING_TYPE_ROM, /**< ROM 项 */
    BOOKKEEPING_TYPE_DISK, /**< 磁盘项 */
    BOOKKEEPING_TYPE_PATCH, /**< 带基础 ROM 的补丁项 */
} bookkeeping_item_types_t;

/** @brief 记录项结构体 */
typedef struct {
    path_t *primary_path; /**< 主路径 */
    path_t *secondary_path; /**< 次路径 */
    bookkeeping_item_types_t bookkeeping_type; /**< 记录项类型 */
} bookkeeping_item_t;

/** @brief ROM 记录结构体（每个列表都将有效项排在最前面，中间无空隙） */
typedef struct {
    bookkeeping_item_t history_items[HISTORY_COUNT]; /**< 历史项 */
    bookkeeping_item_t favorite_items[FAVORITES_COUNT]; /**< 收藏项 */
} bookkeeping_t;

/** @brief 添加收藏项的结果 */
typedef enum {
    BOOKKEEPING_FAVORITE_ADDED, /**< 已添加到列表末尾 */
    BOOKKEEPING_FAVORITE_PRESENT, /**< 已在列表中，保持原位 */
    BOOKKEEPING_FAVORITE_FULL, /**< 列表已满 */
} bookkeeping_favorite_result_t;

/**
 * @brief 初始化 ROM 记录管理路径。
 *
 * @param path 要初始化的路径。
 */
void bookkeeping_init(char *path);

/**
 * @brief 加载 ROM 记录管理数据。
 *
 * @param history 指向要加载的记录管理结构体的指针。
 */
void bookkeeping_load(bookkeeping_t *history);

/**
 * @brief 保存 ROM 记录管理数据。
 *
 * @param history 指向要保存的记录管理结构体的指针。
 */
void bookkeeping_save(bookkeeping_t *history);

/**
 * @brief 将 ROM 添加到历史记录。
 *
 * @param bookkeeping 记录管理结构体。
 * @param primary_path ROM 的主路径。
 * @param secondary_path ROM 的次路径。
 * @param type 记录项的类型。
 */
void bookkeeping_history_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type);

/**
 * @brief 将 ROM 添加到收藏列表末尾。
 *
 * @param bookkeeping 记录管理结构体。
 * @param primary_path ROM 的主路径。
 * @param secondary_path ROM 的次路径。
 * @param type 记录项的类型。
 * @return 执行结果：已添加、已存在或列表已满。
 */
bookkeeping_favorite_result_t bookkeeping_favorite_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type);

/**
 * @brief 在收藏列表中查找 ROM。
 *
 * @param bookkeeping 记录管理结构体。
 * @param primary_path ROM 的主路径。
 * @param secondary_path ROM 的次路径。
 * @param type 记录项的类型。
 * @return 其索引；如果不是收藏项则返回 -1。
 */
int bookkeeping_favorite_find(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type);

/**
 * @brief 统计列表开头处于使用状态的项数。
 *
 * @param list 记录项列表。
 * @param count 列表的大小。
 * @return 使用中的项数。
 */
int bookkeeping_count(bookkeeping_item_t *list, int count);

/**
 * @brief 从收藏列表中移除 ROM。
 *
 * @param bookkeeping 记录管理结构体。
 * @param selection 要移除的收藏项的索引。
 */
void bookkeeping_favorite_remove(bookkeeping_t *bookkeeping, int selection);

/**
 * @brief 从历史记录中移除 ROM。
 *
 * @param bookkeeping 记录管理结构体。
 * @param selection 要移除的历史项的索引。
 */
void bookkeeping_history_remove(bookkeeping_t *bookkeeping, int selection);

/**
 * @brief 交换两个收藏项（不会保存列表：由 bookkeeping_save 完成）。
 *
 * @param bookkeeping 记录管理结构体。
 * @param a 一个收藏项的索引。
 * @param b 另一个收藏项的索引。
 */
void bookkeeping_favorite_swap(bookkeeping_t *bookkeeping, int a, int b);

#endif /* BOOKKEEPING_H__ */
