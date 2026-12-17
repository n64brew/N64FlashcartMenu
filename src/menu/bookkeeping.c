/**
 * @file bookkeeping.c
 * @brief 历史与收藏的记录管理函数
 * @ingroup menu
 */

#include <string.h>
#include <libdragon.h>
#include "ini_parser.h"

#include "bookkeeping.h"
#include "utils/fs.h"
#include "path.h"

/** @brief 旧版菜单写入的固定大小格式中，一个列表拥有的条目数。 */
#define BOOKKEEPING_OLD_COUNT 8

static char *history_path = NULL;
static bookkeeping_t init;

/**
 * @brief 使用指定路径初始化记录管理系统。
 *
 * @param path 历史文件的路径。
 */
void bookkeeping_init (char *path) {
    if (history_path) {
        free(history_path);
    }
    history_path = strdup(path);
}

/**
 * @brief 清空一个记录项，释放其路径。
 *
 * @param item 指向记录项的指针。
 */
static void bookkeeping_free_item(bookkeeping_item_t *item) {
    if (item->primary_path != NULL) {
        path_free(item->primary_path);
    }
    if (item->secondary_path != NULL) {
        path_free(item->secondary_path);
    }
    item->primary_path = NULL;
    item->secondary_path = NULL;
    item->bookkeeping_type = BOOKKEEPING_TYPE_EMPTY;
}

/**
 * @brief 从 INI 文件加载记录项列表。
 *
 * 使用中的条目紧凑排列在列表开头。旧版菜单的文件每个列表
 * 保存八个条目，包括空条目；超过这些条目后，列表在
 * 第一个空条目处结束。
 *
 * @param list 指向记录项列表的指针。
 * @param count 列表中的条目数。
 * @param ini 指向 INI 文件结构的指针。
 * @param group INI 文件中组的名称。
 */
static void bookkeeping_ini_load_list(bookkeeping_item_t *list, uint16_t count, ini_t *ini, const char *group) {
    char buf[64];
    uint16_t used = 0;
    for(uint16_t i = 0; i < count; i++) {
        snprintf(buf, sizeof(buf), "%d_primary_path", i);
        const char *primary = ini_get_string(ini, group, buf, "");

        snprintf(buf, sizeof(buf), "%d_type", i);
        int type = ini_get_int(ini, group, buf, BOOKKEEPING_TYPE_EMPTY);

        if ((primary[0] == '\0') || (type == BOOKKEEPING_TYPE_EMPTY)) {
            if (i >= BOOKKEEPING_OLD_COUNT) {
                break;
            }
            continue;
        }

        snprintf(buf, sizeof(buf), "%d_secondary_path", i);
        const char *secondary = ini_get_string(ini, group, buf, "");

        list[used].primary_path = path_create(primary);
        list[used].secondary_path = (secondary[0] != '\0') ? path_create(secondary) : NULL;
        list[used].bookkeeping_type = type;
        used++;
    }
    for(; used < count; used++) {
        list[used].primary_path = NULL;
        list[used].secondary_path = NULL;
        list[used].bookkeeping_type = BOOKKEEPING_TYPE_EMPTY;
    }
}

/**
 * @brief 从历史文件加载记录历史与收藏。
 *
 * @param history 指向记录结构的指针。
 */
void bookkeeping_load (bookkeeping_t *history) {
    if (!file_exists(history_path)) {
        bookkeeping_save(&init);
    }

    ini_t *bookkeeping_ini = ini_try_load(history_path);
    if (bookkeeping_ini == NULL) {
        debugf("[BOOKKEEPING] Failed to load INI from %s\n", history_path);
        return;
    }
    bookkeeping_ini_load_list(history->history_items, HISTORY_COUNT, bookkeeping_ini, "history");
    bookkeeping_ini_load_list(history->favorite_items, FAVORITES_COUNT, bookkeeping_ini, "favorite");

    ini_free(bookkeeping_ini);
}

/**
 * @brief 将记录项列表保存到 INI 文件，仅保存使用中的条目。
 *
 * @param list 指向记录项列表的指针。
 * @param count 列表中的条目数。
 * @param ini 指向 INI 文件结构的指针。
 * @param group INI 文件中组的名称。
 */
static void bookkeeping_ini_save_list(bookkeeping_item_t *list, uint16_t count, ini_t *ini, const char *group) {
    char buf[64];
    uint16_t used = 0;
    for(uint16_t i = 0; i < count; i++) {
        if (list[i].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY) {
            continue;
        }

        snprintf(buf, sizeof(buf), "%d_primary_path", used);
        path_t* path = list[i].primary_path;
        ini_set_string(ini, group, buf, path != NULL ? path_get(path) : "");

        snprintf(buf, sizeof(buf), "%d_secondary_path", used);
        path = list[i].secondary_path;
        ini_set_string(ini, group, buf, path != NULL ? path_get(path) : "");

        snprintf(buf, sizeof(buf), "%d_type", used);
        ini_set_int(ini, group, buf, list[i].bookkeeping_type);
        used++;
    }
}

/**
 * @brief 将记录历史与收藏保存到历史文件。
 *
 * @param history 指向记录结构的指针。
 */
void bookkeeping_save (bookkeeping_t *history) {
    ini_t *bookkeeping_ini = ini_create();
    if (bookkeeping_ini == NULL) {
        debugf("[BOOKKEEPING] Failed to create INI structure\n");
        return;
    }
    bookkeeping_ini_save_list(history->history_items, HISTORY_COUNT, bookkeeping_ini, "history");
    bookkeeping_ini_save_list(history->favorite_items, FAVORITES_COUNT, bookkeeping_ini, "favorite");
    if (!ini_save(bookkeeping_ini, history_path)) {
        debugf("[BOOKKEEPING] Failed to save history to %s\n", history_path);
    }
    ini_free(bookkeeping_ini);
}

/**
 * @brief 检查两个记录项是否匹配。
 *
 * @param left 指向第一个记录项的指针。
 * @param right 指向第二个记录项的指针。
 * @return 若条目匹配返回 true，否则返回 false。
 */
static bool bookkeeping_item_match(bookkeeping_item_t *left, bookkeeping_item_t *right) {
    if(left != NULL && right != NULL) {
        return path_are_match(left->primary_path, right->primary_path) && path_are_match(left->secondary_path, right->secondary_path) && left->bookkeeping_type == right->bookkeeping_type;
    }

    return false;
}

/**
 * @brief 在列表中查找条目。
 *
 * @param list 指向记录项列表的指针。
 * @param count 列表中的条目数。
 * @param item 指向要查找的条目的指针。
 * @return 其索引，未找到则返回 -1。
 */
static int bookkeeping_find(bookkeeping_item_t *list, int count, bookkeeping_item_t *item) {
    for(int i = 0; i < count; i++) {
        if(list[i].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY) {
            break;
        }
        if(bookkeeping_item_match(&list[i], item)) {
            return i;
        }
    }
    return -1;
}

/**
 * @brief 用条目的副本填充列表条目。
 *
 * @param destination 指向（空）列表条目的指针。
 * @param source 指向条目的指针，其路径仍归调用者所有。
 */
static void bookkeeping_fill_item(bookkeeping_item_t *destination, bookkeeping_item_t *source) {
    destination->primary_path = path_clone(source->primary_path);
    destination->secondary_path = path_has_value(source->secondary_path) ? path_clone(source->secondary_path) : NULL;
    destination->bookkeeping_type = source->bookkeeping_type;
}

/**
 * @brief 将记录项插入列表顶部。已在列表中的条目会移到顶部；
 * 列表已满时丢弃最后一项。
 *
 * @param list 指向记录项列表的指针。
 * @param count 列表中的条目数。
 * @param new_item 指向新记录项的指针。
 */
static void bookkeeping_insert_top(bookkeeping_item_t *list, int count, bookkeeping_item_t *new_item) {
    int found_at = bookkeeping_find(list, count, new_item);
    if(found_at == 0) {
        return;
    }

    bookkeeping_item_t top;
    int shifted;
    if(found_at > 0) {
        top = list[found_at];
        shifted = found_at;
    } else {
        bookkeeping_free_item(&list[count - 1]);
        bookkeeping_fill_item(&top, new_item);
        shifted = count - 1;
    }
    memmove(&list[1], &list[0], shifted * sizeof(list[0]));
    list[0] = top;
}

/**
 * @brief 从列表中移除一个条目，其后的条目依次上移一位。
 *
 * @param list 指向记录项列表的指针。
 * @param count 列表中的条目数。
 * @param selection 要移除条目的索引。
 * @return 若移除了条目则返回 true。
 */
static bool bookkeeping_remove(bookkeeping_item_t *list, int count, int selection) {
    if((selection < 0) || (selection >= count) || (list[selection].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY)) {
        return false;
    }
    bookkeeping_free_item(&list[selection]);
    memmove(&list[selection], &list[selection + 1], (count - 1 - selection) * sizeof(list[0]));
    list[count - 1].primary_path = NULL;
    list[count - 1].secondary_path = NULL;
    list[count - 1].bookkeeping_type = BOOKKEEPING_TYPE_EMPTY;
    return true;
}

/**
 * @brief 统计列表开头使用中的条目数。
 *
 * @param list 指向记录项列表的指针。
 * @param count 列表中的条目数。
 * @return 使用中的条目数。
 */
int bookkeeping_count(bookkeeping_item_t *list, int count) {
    int used = 0;
    while((used < count) && (list[used].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY)) {
        used++;
    }
    return used;
}

/**
 * @brief 向记录历史添加新条目。
 *
 * @param bookkeeping 指向记录结构的指针。
 * @param primary_path 指向主路径的指针。
 * @param secondary_path 指向次路径的指针。
 * @param type 记录项的类型。
 */
void bookkeeping_history_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type) {
    bookkeeping_item_t new_item = {
        .primary_path = primary_path,
        .secondary_path = secondary_path,
        .bookkeeping_type = type
    };

    bookkeeping_insert_top(bookkeeping->history_items, HISTORY_COUNT, &new_item);
    bookkeeping_save(bookkeeping);
}

/**
 * @brief 向记录收藏末尾添加新条目。
 *
 * @param bookkeeping 指向记录结构的指针。
 * @param primary_path 指向主路径的指针。
 * @param secondary_path 指向次路径的指针。
 * @param type 记录项的类型。
 * @return 执行结果：已添加、已存在或列表已满。
 */
bookkeeping_favorite_result_t bookkeeping_favorite_add(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type) {
    bookkeeping_item_t new_item = {
        .primary_path = primary_path,
        .secondary_path = secondary_path,
        .bookkeeping_type = type
    };

    if(bookkeeping_find(bookkeeping->favorite_items, FAVORITES_COUNT, &new_item) >= 0) {
        return BOOKKEEPING_FAVORITE_PRESENT;
    }
    int used = bookkeeping_count(bookkeeping->favorite_items, FAVORITES_COUNT);
    if(used >= FAVORITES_COUNT) {
        return BOOKKEEPING_FAVORITE_FULL;
    }
    bookkeeping_fill_item(&bookkeeping->favorite_items[used], &new_item);
    bookkeeping_save(bookkeeping);
    return BOOKKEEPING_FAVORITE_ADDED;
}

/**
 * @brief 在收藏中查找条目。
 *
 * @param bookkeeping 指向记录结构的指针。
 * @param primary_path 指向主路径的指针。
 * @param secondary_path 指向次路径的指针。
 * @param type 记录项的类型。
 * @return 其索引，未找到则返回 -1。
 */
int bookkeeping_favorite_find(bookkeeping_t *bookkeeping, path_t *primary_path, path_t *secondary_path, bookkeeping_item_types_t type) {
    bookkeeping_item_t item = {
        .primary_path = primary_path,
        .secondary_path = secondary_path,
        .bookkeeping_type = type
    };

    return bookkeeping_find(bookkeeping->favorite_items, FAVORITES_COUNT, &item);
}

/**
 * @brief 从记录收藏中移除条目。
 *
 * @param bookkeeping 指向记录结构的指针。
 * @param selection 要移除条目的索引。
 */
void bookkeeping_favorite_remove(bookkeeping_t *bookkeeping, int selection) {
    if(bookkeeping_remove(bookkeeping->favorite_items, FAVORITES_COUNT, selection)) {
        bookkeeping_save(bookkeeping);
    }
}

/**
 * @brief 从记录历史中移除条目。
 *
 * @param bookkeeping 指向记录结构的指针。
 * @param selection 要移除条目的索引。
 */
void bookkeeping_history_remove(bookkeeping_t *bookkeeping, int selection) {
    if(bookkeeping_remove(bookkeeping->history_items, HISTORY_COUNT, selection)) {
        bookkeeping_save(bookkeeping);
    }
}

/**
 * @brief 交换两个收藏项。此处不保存列表。
 *
 * @param bookkeeping 指向记录结构的指针。
 * @param a 一个收藏项的索引。
 * @param b 另一个收藏项的索引。
 */
void bookkeeping_favorite_swap(bookkeeping_t *bookkeeping, int a, int b) {
    if((a < 0) || (b < 0) || (a >= FAVORITES_COUNT) || (b >= FAVORITES_COUNT)) {
        return;
    }
    bookkeeping_item_t item = bookkeeping->favorite_items[a];
    bookkeeping->favorite_items[a] = bookkeeping->favorite_items[b];
    bookkeeping->favorite_items[b] = item;
}
