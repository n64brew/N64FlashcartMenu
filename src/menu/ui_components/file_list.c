/**
 * @file file_list.c
 * @brief Implementation of the file list UI component.
 * @ingroup ui_components
 */

#include <stdlib.h>
#include <stdint.h>

#include "../ui_components.h"
#include "../fonts.h"
#include "../lang.h"
#include "constants.h"

/**
 * @brief Icon string for directory entries in the file list.
 */
static const char *directory_icon = NULL; // 在 init 中赋值
// static const char *archive_icon = "[Zip] ";
// static const char *rom_icon = "[Rom] ";
// static const char *disk_icon = "[Disk] ";
// static const char *music_icon = "[Mp3] ";
// static const char *text_icon = "[Txt] ";
// static const char *image_icon = "[Png] ";
// static const char *save_icon = "[Save] ";
// static const char *other_icon = "[?] ";

/* =========================
   初始化（在合适的地方调用，比如程序启动时）
   ========================= */

void ui_components_file_list_text_init(void) {
    directory_icon = _T(STR_FILE_LIST_DIR_ICON);
}

static rdpq_paragraph_t *file_list_layout_buffer;
static size_t file_list_layout_capacity;

// SC64SS: the list's text width: narrower while the browser shows a preview beside it
static int file_list_width = FILE_LIST_MAX_WIDTH;

void ui_components_file_list_set_width (int width) {
    file_list_width = width ? width : FILE_LIST_MAX_WIDTH;
}

static rdpq_paragraph_t *file_list_layout_get(size_t required_capacity) {
    if (required_capacity == 0) {
        required_capacity = 1;
    }

    if (required_capacity <= file_list_layout_capacity) {
        memset(file_list_layout_buffer, 0, sizeof(rdpq_paragraph_t));
        file_list_layout_buffer->capacity = required_capacity;
        return file_list_layout_buffer;
    }

    size_t new_capacity = file_list_layout_capacity > 0 ? file_list_layout_capacity : 64;
    while (new_capacity < required_capacity) {
        size_t prev = new_capacity;
        new_capacity += new_capacity / 2;
        if (new_capacity <= prev) {
            return NULL;
        }
    }

    if (new_capacity > (SIZE_MAX - sizeof(rdpq_paragraph_t)) / sizeof(rdpq_paragraph_char_t)) {
        return NULL;
    }

    size_t bytes = sizeof(rdpq_paragraph_t) + (sizeof(rdpq_paragraph_char_t) * new_capacity);
    rdpq_paragraph_t *grown = realloc(file_list_layout_buffer, bytes);
    if (!grown) {
        return NULL;
    }

    file_list_layout_buffer = grown;
    file_list_layout_capacity = new_capacity;

    memset(file_list_layout_buffer, 0, sizeof(rdpq_paragraph_t));
    file_list_layout_buffer->capacity = required_capacity;
    return file_list_layout_buffer;
}

void ui_components_file_list_free(void) {
    free(file_list_layout_buffer);
    file_list_layout_buffer = NULL;
    file_list_layout_capacity = 0;
}

/**
 * @brief 将文件大小格式化为人类可读的字符串
 *
 * @param buffer 用于存储格式化结果的缓冲区
 * @param size 文件大小（字节）
 * @return 写入缓冲区的字符数
 */
static int format_file_size(char *buffer, int64_t size) {
    if (size < 0) {
        return sprintf(buffer, "%s", _T(STR_FILE_LIST_SIZE_UNKNOWN));
    } else if (size == 0) {
        return sprintf(buffer, "%s", _T(STR_FILE_LIST_SIZE_EMPTY));
    } else if (size < 8 * 1024) {
        return sprintf(buffer, _T(STR_FILE_LIST_SIZE_BYTES), size);
    } else if (size < 4 * 1024 * 1024) {
        return sprintf(buffer, _T(STR_FILE_LIST_SIZE_KB), size / 1024);
    } else if (size < 1 * 1024 * 1024 * 1024) {
        return sprintf(buffer, _T(STR_FILE_LIST_SIZE_MB), size / 1024 / 1024);
    } else {
        return sprintf(buffer, _T(STR_FILE_LIST_SIZE_GB), size / 1024 / 1024 / 1024);
    }
}

/**
 * @brief Draw the file list UI component.
 *
 * @param list Pointer to the list of file entries.
 * @param entries Number of entries in the list.
 * @param selected Index of the currently selected entry.
 */
void ui_components_file_list_draw(entry_t *list, int entries, int selected) {
    int starting_position = 0;

    if (entries > LIST_ENTRIES && selected >= (LIST_ENTRIES / 2)) {
        starting_position = selected - (LIST_ENTRIES / 2);
        if (starting_position >= entries - LIST_ENTRIES) {
            starting_position = entries - LIST_ENTRIES;
        }
    }

    ui_components_list_scrollbar_draw(selected, entries, LIST_ENTRIES);

    if (entries == 0) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            _T(STR_FILE_LIST_EMPTY),
            STL_GRAY
        );
    } else {
        rdpq_paragraph_t *file_list_layout;
        rdpq_paragraph_t *layout;
        int visible_entries = entries - starting_position;
        if (visible_entries > LIST_ENTRIES) {
            visible_entries = LIST_ENTRIES;
        }

        size_t name_lengths[LIST_ENTRIES];
        size_t total_length = 1;

        for (int i = 0; i < visible_entries; i++) {
            int entry_index = starting_position + i;
            size_t length = strlen(list[entry_index].name);
            name_lengths[i] = length;
            total_length += length;
        }

        file_list_layout = file_list_layout_get(total_length);
        if (!file_list_layout) {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT, VALIGN_TOP,
	            "%s",
	            _T(STR_FILE_LIST_EMPTY),
                STL_GRAY
            );
            return;
        }

        rdpq_paragraph_builder_begin(
            &(rdpq_textparms_t) {
                .width = file_list_width - (TEXT_MARGIN_HORIZONTAL * 2),
                .height = LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0  - (TEXT_MARGIN_VERTICAL * 2),
                .wrap = WRAP_ELLIPSES,
                .line_spacing = TEXT_LINE_SPACING_ADJUST,
            },
            FNT_DEFAULT,
            file_list_layout
        );

        for (int i = 0; i < visible_entries; i++) {
            int entry_index = starting_position + i;

            entry_t *entry = &list[entry_index];

            menu_font_style_t style;

            switch (entry->type) {
                case ENTRY_TYPE_DIR: style = STL_YELLOW; break;
                case ENTRY_TYPE_ROM: style = STL_DEFAULT; break;
                case ENTRY_TYPE_DISK: style = STL_DEFAULT; break;
                case ENTRY_TYPE_EMULATOR: style = STL_DEFAULT; break;
                case ENTRY_TYPE_SAVE: style = STL_GREEN; break;
                case ENTRY_TYPE_IMAGE: style = STL_BLUE; break;
                case ENTRY_TYPE_MUSIC: style = STL_BLUE; break;
                case ENTRY_TYPE_TEXT: style = STL_ORANGE; break;
                case ENTRY_TYPE_ARCHIVE: style = STL_ORANGE; break;
                case ENTRY_TYPE_ARCHIVED: style = STL_DEFAULT; break;
                case ENTRY_TYPE_ROM_PATCH: style = STL_GREEN; break;
                case ENTRY_TYPE_ROM_CHEAT: style = STL_GREEN; break;
                case ENTRY_TYPE_ROM_META: style = STL_GREEN; break;
                case ENTRY_TYPE_OTHER: style = STL_GRAY; break;
                default: style = STL_GRAY; break;
            }

            rdpq_paragraph_builder_style(style);

            rdpq_paragraph_builder_span(entry->name, name_lengths[i]);

            if ((i + 1) >= visible_entries) {
                break;
            }

            rdpq_paragraph_builder_newline();
        }

        layout = rdpq_paragraph_builder_end();

        int highlight_height = (layout->bbox.y1 - layout->bbox.y0) / layout->nlines;
        int highlight_y = VISIBLE_AREA_Y0 + TAB_HEIGHT + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL + ((selected - starting_position) * highlight_height);

        ui_components_box_draw(
            FILE_LIST_HIGHLIGHT_X,
            highlight_y,
            FILE_LIST_HIGHLIGHT_X + FILE_LIST_HIGHLIGHT_WIDTH,
            highlight_y + highlight_height,
            FILE_LIST_HIGHLIGHT_COLOR
        );

        rdpq_paragraph_render(
            layout,
            VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
            VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL
        );

        rdpq_paragraph_builder_begin(
            &(rdpq_textparms_t) {
                .width = VISIBLE_AREA_WIDTH - LIST_SCROLLBAR_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
                .height = LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0  - (TEXT_MARGIN_VERTICAL * 2),
                .align = ALIGN_RIGHT,
                .wrap = WRAP_ELLIPSES,
                .line_spacing = TEXT_LINE_SPACING_ADJUST,
            },
            FNT_DEFAULT,
            NULL
        );

        char file_size[16];

        for (int i = 0; i < visible_entries; i++) {
            entry_t *entry = &list[starting_position + i];

            if (entry->type != ENTRY_TYPE_DIR) {
                /* 显示文件大小 */
                rdpq_paragraph_builder_span(
                    file_size,
                    format_file_size(file_size, entry->size));
            } else {
                /* 目录显示“[目录]” */
                rdpq_paragraph_builder_span(directory_icon, strlen(directory_icon));
            }

            if ((i + 1) >= visible_entries) {
                break;
            }

            rdpq_paragraph_builder_newline();
        }

        layout = rdpq_paragraph_builder_end();

        rdpq_paragraph_render(
            layout,
            VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
            VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL
        );

        rdpq_paragraph_free(layout);
    }
}
