/**
 * @file gameinfo.h
 * @brief 从 ROM 内置的 /menu/gameinfo.db 读取游戏开发商、发行商和类型等信息。
 */
#ifndef GAMEINFO_H__
#define GAMEINFO_H__

#include <stdbool.h>

typedef struct {
    const char *developers;
    const char *publishers;
    const char *release;
    int players;
    const char *genre;
} gameinfo_t;

void gameinfo_init(void);
void gameinfo_free(void);
int gameinfo_count(void);
const gameinfo_t *gameinfo_find(const char game_code[4], const char *signature);
const char *gameinfo_year(const gameinfo_t *info, char *buffer, int length);

#endif
