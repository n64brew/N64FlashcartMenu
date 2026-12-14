/**
 * @file view_text_viewer.c
 * @brief 文本查看器界面
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../ui_components/constants.h"
#include "../fonts.h"
#include "../sound.h"
#include "../lang.h"
#include "utils/utils.h"
#include "views.h"

/* =========================
   常量定义
   ========================= */

/** @brief 最大可显示文本大小（128 KB） */
#define MAX_FILE_SIZE KiB(128)

/* =========================
   文本文件结构
   ========================= */

typedef struct {
    FILE *f;                  /**< 文件指针 */
    char *contents;            /**< 文件内容 */
    size_t length;            /**< 文件长度 */
    int lines;                /**< 总行数 */
    int current_line;         /**< 当前行号 */
    int offset;               /**< 当前偏移量 */
    bool vertical_scroll_possible; /**< 是否允许垂直滚动 */
} text_file_t;

static text_file_t *text = NULL;

/* =========================
   垂直滚动
   ========================= */

static void perform_vertical_scroll(int lines) {
    if (!text->vertical_scroll_possible) {
        return;
    }

    int direction = (lines < 0) ? -1 : 1;
    int next_offset = text->offset;

    for (int i = 0; i < abs(lines); i++) {
        while (true) {
            next_offset += direction;

            if (next_offset <= 0) {
                text->current_line = 0;
                text->offset = 0;
                return;
            }

            if (next_offset > (int)text->length) {
                return;
            }

            if (text->contents[next_offset - 1] == '\n') {
                break;
            }
        }

        text->current_line += direction;
        text->offset = next_offset;
    }
}

/* =========================
   输入处理
   ========================= */

static void process(menu_t *menu) {
    if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (text) {
        if (menu->actions.go_up) {
            perform_vertical_scroll(
                menu->actions.go_fast ? -10 : -1);
        } else if (menu->actions.go_down) {
            perform_vertical_scroll(
                menu->actions.go_fast ? 10 : 1);
        }
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n",
        text->contents + text->offset
    );

    ui_components_list_scrollbar_draw(
        text->current_line,
        text->lines,
        LIST_ENTRIES
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s%s\n%s",
        text->vertical_scroll_possible
            ? _T(STR_TEXT_ACT_SCROLL)
            : "",
        _T(STR_TEXT_ACT_SCROLL_HINT),
        _T(STR_TEXT_ACT_BACK)
    );

    rdpq_detach_show();
}

/* =========================
   资源清理
   ========================= */

static void deinit(void) {
    if (text) {
        if (text->f) {
            fclose(text->f);
        }
        if (text->contents) {
            free(text->contents);
        }
        free(text);
        text = NULL;
    }
}

/* =========================
   文本初始化（多语言注入）
   ========================= */

void view_text_viewer_text_init(void) {
    /* 本 view 无 context_menu，无需 strdup 填充 */
}

/* =========================
   视图初始化
   ========================= */

void view_text_viewer_init(menu_t *menu) {
    if ((text = calloc(1, sizeof(text_file_t))) == NULL) {
        return menu_show_error(menu, _T(STR_TEXT_ERR_ALLOC));
    }

    path_t *path = path_clone_push(
        menu->browser.directory,
        menu->browser.entry->name);

    text->f = fopen(path_get(path), "r");
    path_free(path);

    if (text->f == NULL) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_OPEN));
    }

    struct stat st;
    if (fstat(fileno(text->f), &st)) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_STAT));
    }

    text->length = st.st_size;

    if (text->length <= 0) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_EMPTY));
    }

    if (text->length > MAX_FILE_SIZE) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_TOO_LARGE));
    }

    if ((text->contents = malloc(
             (text->length + 1) * sizeof(char))) == NULL) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_ALLOC));
    }

    if (fread(text->contents, text->length, 1, text->f) != 1) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_READ));
    }

    text->contents[text->length] = '\0';

    int close_err = fclose(text->f);
    text->f = NULL;
    if (close_err) {
        deinit();
        return menu_show_error(menu, _T(STR_TEXT_ERR_CLOSE));
    }

    text->f = NULL;

    /* 统计行数 */
    text->lines = 1;
    for (size_t i = 0; i < text->length; i++) {
        if (text->contents[i] == '\n') {
            text->lines++;
        }
    }

    text->vertical_scroll_possible =
        (text->lines > LIST_ENTRIES);
}

/* =========================
   视图显示
   ========================= */

void view_text_viewer_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    if (menu->next_mode != MENU_MODE_TEXT_VIEWER) {
        deinit();
    }
}