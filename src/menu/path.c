/**
 * @file path.c
 * @brief 路径操作函数
 * @ingroup menu
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "path.h"

#define PATH_CAPACITY_INITIAL   255
#define PATH_CAPACITY_ALIGNMENT 32

/**
 * @brief 调整路径缓冲区大小以容纳指定的最小长度。
 * 
 * @param path 指向路径结构体的指针。
 * @param min_length 要容纳的最小长度。
 */
static void path_resize (path_t *path, size_t min_length) {
    size_t root_offset = path->buffer && path->root ? (size_t)(path->root - path->buffer) : 0;
    path->capacity = min_length > PATH_CAPACITY_INITIAL ? min_length : PATH_CAPACITY_INITIAL;
    size_t alignment = path->capacity % PATH_CAPACITY_ALIGNMENT;
    if (alignment != (PATH_CAPACITY_ALIGNMENT - 1)) {
        path->capacity += PATH_CAPACITY_ALIGNMENT - alignment;
    }
    path->buffer = realloc(path->buffer, (path->capacity + 1) * sizeof(char));
    assert(path->buffer != NULL);
    path->root = path->buffer + root_offset;
}

/**
 * @brief 创建新的路径结构体。
 * 
 * @param string 初始路径字符串。
 * @return path_t* 指向已创建路径结构体的指针。
 */
path_t *path_create (const char *string) {
    if (string == NULL) {
        string = "";
    }
    path_t *path = calloc(1, sizeof(path_t));
    assert(path != NULL);
    path_resize(path, strlen(string));
    memset(path->buffer, 0, path->capacity + 1);
    strcpy(path->buffer, string);
    path->root = path->buffer;
    return path;
}

/**
 * @brief 向路径追加字符串。
 * 
 * @param path 指向路径结构体的指针。
 * @param string 要追加的字符串。
 */
static void path_append (path_t *path, char *string) {
    size_t buffer_length = strlen(path->buffer);
    size_t string_length = strlen(string);
    size_t new_path_length = buffer_length + string_length;
    if (new_path_length > path->capacity) {
        path_resize(path, new_path_length);
    }
    strcat(path->buffer, string);
}

/**
 * @brief 使用前缀和初始字符串初始化新的路径结构体。
 * 
 * @param prefix 路径前缀。
 * @param string 初始路径字符串。
 * @return path_t* 指向已初始化路径结构体的指针。
 */
path_t *path_init (const char *prefix, char *string) {
    path_t *path = path_create(prefix);
    size_t prefix_length = strlen(prefix);
    if ((prefix_length > 0) && (prefix[prefix_length - 1] == '/')) {
        path->root = path->buffer + prefix_length - 1;
    } else {
        path->root = path->buffer + prefix_length;
        path_append(path, "/");
    }
    path_push(path, string);
    return path;
}

/**
 * @brief 释放为路径结构体分配的内存。
 * 
 * @param path 指向路径结构体的指针。
 */
void path_free (path_t *path) {
    if (path != NULL) {
        free(path->buffer);
        free(path);
    }
}

/**
 * @brief 克隆路径结构体。
 * 
 * @param path 指向要克隆的路径结构体的指针。
 * @return path_t* 指向克隆后的路径结构体的指针。
 */
path_t *path_clone (path_t *path) {
    path_t *cloned = path_create(path->buffer);
    cloned->root = cloned->buffer + (path->root - path->buffer);
    return cloned;
}

/**
 * @brief 克隆路径结构体并向克隆的路径压入字符串。
 * 
 * @param path 指向要克隆的路径结构体的指针。
 * @param string 要压入克隆路径的字符串。
 * @return path_t* 指向克隆并修改后的路径结构体的指针。
 */
path_t *path_clone_push (path_t *path, char *string) {
    path_t *cloned = path_clone(path);
    path_push(cloned, string);
    return cloned;
}

/**
 * @brief 获取当前路径字符串。
 * 
 * @param path 指向路径结构体的指针。
 * @return char* 指向当前路径字符串的指针。
 */
char *path_get (path_t *path) {
    return path->buffer;
}

/**
 * @brief 获取路径的最后一个组成部分。
 * 
 * @param path 指向路径结构体的指针。
 * @return char* 指向路径最后一个组成部分的指针。
 */
char *path_last_get (path_t *path) {
    char *last_slash = strrchr(path->root, '/');
    return (last_slash == NULL) ? path->root : (last_slash + 1);
}

/**
 * @brief 检查路径是否为根路径。
 * 
 * @param path 指向路径结构体的指针。
 * @return 如果路径是根路径则返回 true，否则返回 false。
 */
bool path_is_root (path_t *path) {
    return (strcmp(path->root, "/") == 0);
}

/**
 * @brief 从路径中弹出最后一个组成部分。
 * 
 * @param path 指向路径结构体的指针。
 */
void path_pop (path_t *path) {
    if (path_is_root(path)) {
        return;
    }
    char *last_slash = strrchr(path->root, '/');
    if (last_slash == path->root) {
        *(last_slash + 1) = '\0';
    } else if (last_slash != NULL) {
        *last_slash = '\0';
    }
}

/**
 * @brief 向路径压入字符串。
 * 
 * @param path 指向路径结构体的指针。
 * @param string 要压入路径的字符串。
 */
void path_push (path_t *path, char *string) {
    size_t len = strlen(path->buffer);
    if (len == 0 || path->buffer[len - 1] != '/') {
        path_append(path, "/");
    }
    if (string[0] == '/') {
        string += 1;
    }
    path_append(path, string);
}

/**
 * @brief 向路径压入子目录。
 * 
 * @param path 指向路径结构体的指针。
 * @param string 要压入路径的子目录字符串。
 */
void path_push_subdir (path_t *path, char *string) {
    char *file = path_last_get(path);
    char *tmp = alloca(strlen(file) + 1);
    strcpy(tmp, file);
    path_pop(path);
    path_push(path, string);
    path_push(path, tmp);
}

/**
 * @brief 从路径获取文件扩展名。
 * 
 * @param path 指向路径结构体的指针。
 * @return char* 指向文件扩展名的指针。
 */
char *path_ext_get (path_t *path) {
    char *buffer = path_last_get(path);
    char *last_dot = strrchr(buffer, '.');
    if (last_dot != NULL) {
        return last_dot + 1;
    }
    return NULL;
}

/**
 * @brief 从路径中移除文件扩展名。
 * 
 * @param path 指向路径结构体的指针。
 */
void path_ext_remove (path_t *path) {
    char *buffer = path_last_get(path);
    char *last_dot = strrchr(buffer, '.');
    if (last_dot != NULL) {
        *last_dot = '\0';
    }
}

/**
 * @brief 替换路径中的文件扩展名。
 * 
 * @param path 指向路径结构体的指针。
 * @param ext 新的文件扩展名。
 */
void path_ext_replace (path_t *path, char *ext) {
    path_ext_remove(path);
    path_append(path, ".");
    path_append(path, ext);
}

/**
 * @brief 检查路径是否有值。
 * 
 * @param path 指向路径结构体的指针。
 * @return 如果路径有值则返回 true，否则返回 false。
 */
bool path_has_value(path_t *path) {
    if(path != NULL) {
        if(strlen(path->buffer) > 0) {
            return true;
        }
    }
    return false;
}

/**
 * @brief 检查两个路径是否匹配。
 * 
 * @param left 指向第一个路径结构体的指针。
 * @param right 指向第二个路径结构体的指针。
 * @return 如果路径匹配则返回 true，否则返回 false。
 */
bool path_are_match(path_t *left, path_t *right) {
    if(!path_has_value(left) && !path_has_value(right)) {
        return true;
    } else if(path_has_value(left) && path_has_value(right)) {
        return (strcmp(path_get(left), path_get(right)) == 0);
    } else {
        return false;
    }
}