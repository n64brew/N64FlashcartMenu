/**
 * @file file_list.c
 * @brief Implementation of the file list UI component.
 * @ingroup ui_components
 */

#include <stdlib.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "../ui_components.h"
#include "../fonts.h"
#include "../rom_search.h"
#include "constants.h"

/**
 * @brief Icon string for directory entries in the file list.
 */
static const char *directory_icon = "[DIR] ";
// static const char *archive_icon = "[Zip] ";
// static const char *rom_icon = "[Rom] ";
// static const char *disk_icon = "[Disk] ";
// static const char *music_icon = "[Mp3] ";
// static const char *text_icon = "[Txt] ";
// static const char *image_icon = "[Png] ";
// static const char *save_icon = "[Save] ";
// static const char *other_icon = "[?] ";

#define FILE_ENTRY_TICKER_SCROLL_SPEED  (0.5f)
#define FILE_ENTRY_TICKER_START_DELAY   (20)

static float file_list_ticker_offset = 0.0f;
static int file_list_ticker_delay_frames = FILE_ENTRY_TICKER_START_DELAY;
static int file_list_ticker_selected = -1;
static char *file_list_ticker_name = NULL;
static bool file_list_ticker_widths_valid = false;
static const rdpq_font_t *file_list_ticker_font = NULL;
static menu_font_style_t file_list_ticker_style = STL_DEFAULT;
static bool file_list_ticker_search = false;
static char file_list_ticker_query[ROM_SEARCH_QUERY_MAX + 1];
static int file_list_ticker_name_width = 0;
static int file_list_ticker_padding_width = 0;

static rdpq_paragraph_t *file_list_layout_buffer;
static size_t file_list_layout_capacity;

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
    free(file_list_ticker_name);
    file_list_ticker_name = NULL;
    file_list_ticker_selected = -1;
    file_list_ticker_widths_valid = false;
}

/**
 * @brief Format the file size into a human-readable string.
 *
 * @param buffer Buffer to store the formatted string.
 * @param size Size of the file in bytes.
 * @return Number of characters written to the buffer.
 */
static int format_file_size(char *buffer, int64_t size) {
    if (size < 0) {
        return sprintf(buffer, "unknown");
    } else if (size == 0) {
        return sprintf(buffer, "empty");
    } else if (size < 8 * 1024) {
        return sprintf(buffer, "%lld B", size);
    } else if (size < 4 * 1024 * 1024) {
        return sprintf(buffer, "%lld kB", size / 1024);
    } else if (size < 1 * 1024 * 1024 * 1024) {
        return sprintf(buffer, "%lld MB", size / 1024 / 1024);
    } else {
        return sprintf(buffer, "%lld GB", size / 1024 / 1024 / 1024);
    }
}

void ui_components_search_name_span(const char *name, const char *query) {
    size_t length = strlen(name);
    size_t offset = 0, start, end;
    while (rom_search_highlight_next(name, length, query, offset, &start, &end)) {
        rdpq_paragraph_builder_style(STL_DEFAULT);
        if (start > offset) rdpq_paragraph_builder_span(name + offset, start - offset);
        rdpq_paragraph_builder_style(STL_YELLOW);
        rdpq_paragraph_builder_span(name + start, end - start);
        offset = end;
    }
    rdpq_paragraph_builder_style(STL_DEFAULT);
    if (offset < length) rdpq_paragraph_builder_span(name + offset, length - offset);
}

/**
 * @brief Draw the file list UI component.
 *
 * @param list Pointer to the list of file entries.
 * @param entries Number of entries in the list.
 * @param selected Index of the currently selected entry.
 * @param visible_items Maximum number of entries to display.
 * @param show_size Whether to draw the size column.
 * @param column_header Optional column labels drawn above the scrolling entries.
 * @param empty_message Optional message to draw when the list is empty.
 */
static void file_list_draw(
    entry_t *list,
    int entries,
    int selected,
    int visible_items,
    bool show_size,
    const char *column_header,
    const char *empty_message,
    const char *query
) {
    int starting_position = 0;
    bool show_scrollbar = entries > visible_items;
    int header_height = column_header ? TAB_HEIGHT : 0;
    int name_x = VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL;
    int header_y = VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL;
    int name_y = header_y + header_height;
    int name_width = (show_size ? FILE_LIST_MAX_WIDTH : VISIBLE_AREA_WIDTH - (show_scrollbar ? LIST_SCROLLBAR_WIDTH : 0))
        - (TEXT_MARGIN_HORIZONTAL * 2);

    if (selected < 0 || selected >= entries) {
        file_list_ticker_selected = -1;
        free(file_list_ticker_name);
        file_list_ticker_name = NULL;
        file_list_ticker_widths_valid = false;
    } else if (selected != file_list_ticker_selected ||
               !file_list_ticker_name ||
               strcmp(list[selected].name, file_list_ticker_name) != 0) {
        char *new_name = strdup(list[selected].name);
        free(file_list_ticker_name);
        file_list_ticker_name = new_name;
        file_list_ticker_selected = selected;
        file_list_ticker_offset = 0.0f;
        file_list_ticker_delay_frames = FILE_ENTRY_TICKER_START_DELAY;
        file_list_ticker_widths_valid = false;
    }

    if (entries > visible_items && selected >= (visible_items / 2)) {
        starting_position = selected - (visible_items / 2);
        if (starting_position >= entries - visible_items) {
            starting_position = entries - visible_items;
        }
    }

    if (column_header) {
        rdpq_text_print(
            &(rdpq_textparms_t) {
                .style_id = STL_GRAY,
                .width = name_width,
                .height = header_height,
                .wrap = WRAP_NONE,
            },
            FNT_DEFAULT,
            name_x,
            header_y,
            column_header
        );
        if (show_scrollbar) {
            ui_components_scrollbar_draw(
                LIST_SCROLLBAR_X,
                LIST_SCROLLBAR_Y + header_height,
                LIST_SCROLLBAR_WIDTH,
                LIST_SCROLLBAR_HEIGHT - header_height,
                selected,
                entries,
                visible_items
            );
        }
    } else if (show_scrollbar) {
        ui_components_list_scrollbar_draw(selected, entries, visible_items);
    }

    if (entries == 0) {
        if (column_header || empty_message) {
            rdpq_text_print(
                &(rdpq_textparms_t) {
                    .style_id = STL_GRAY,
                    .width = name_width,
                    .height = TAB_HEIGHT,
                    .wrap = WRAP_NONE,
                },
                FNT_DEFAULT,
                name_x,
                name_y,
                empty_message ? empty_message : "** no entries **"
            );
        } else {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT, VALIGN_TOP,
                "\n"
                "^%02X** empty directory **",
                STL_GRAY
            );
        }
    } else {
        rdpq_paragraph_t *file_list_layout;
        rdpq_paragraph_t *layout;
        int visible_entries = entries - starting_position;
        if (visible_entries > visible_items) {
            visible_entries = visible_items;
        }

        size_t name_lengths[LIST_ENTRIES];
        size_t total_length = 1;
        menu_font_style_t selected_style = STL_DEFAULT;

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
                "\n"
                "^%02X** out of memory **",
                STL_GRAY
            );
            return;
        }

        rdpq_paragraph_builder_begin(
            &(rdpq_textparms_t) {
                .width = name_width,
                .height = LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0  - (TEXT_MARGIN_VERTICAL * 2) - header_height,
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

            if (entry_index == selected) {
                selected_style = style;
            }

            if (query) ui_components_search_name_span(entry->name, query);
            else rdpq_paragraph_builder_span(entry->name, name_lengths[i]);

            if ((i + 1) >= visible_entries) {
                break;
            }

            rdpq_paragraph_builder_newline();
        }

        layout = rdpq_paragraph_builder_end();

        int highlight_height = (layout->bbox.y1 - layout->bbox.y0) / layout->nlines;
        int highlight_y = name_y + ((selected - starting_position) * highlight_height);

        ui_components_box_draw(
            FILE_LIST_HIGHLIGHT_X,
            highlight_y,
            FILE_LIST_HIGHLIGHT_X + VISIBLE_AREA_WIDTH - (show_scrollbar ? LIST_SCROLLBAR_WIDTH : 0),
            highlight_y + highlight_height,
            FILE_LIST_HIGHLIGHT_COLOR
        );

        rdpq_paragraph_render(
            layout,
            name_x,
            name_y
        );

        if (selected >= starting_position && selected < starting_position + visible_entries) {
            const char *selected_name = list[selected].name;
            const char *wrap_pad = "     ";
            const rdpq_font_t *font = rdpq_text_get_font(FNT_DEFAULT);

            // Kerning can depend on the span boundaries introduced by the query.
            bool search_changed = file_list_ticker_search != (query != NULL) ||
                (query && strcmp(query, file_list_ticker_query) != 0);
            if (file_list_ticker_name && (!file_list_ticker_widths_valid ||
                strcmp(selected_name, file_list_ticker_name) != 0 ||
                font != file_list_ticker_font || selected_style != file_list_ticker_style ||
                search_changed)) {
                file_list_ticker_widths_valid = false;
                int name_bytes = (int)strlen(selected_name);
                int padding_bytes = (int)strlen(wrap_pad);
                rdpq_paragraph_t *name_layout;
                if (query) {
                    rdpq_paragraph_builder_begin(
                        &(rdpq_textparms_t) { .wrap = WRAP_NONE }, FNT_DEFAULT, NULL);
                    ui_components_search_name_span(selected_name, query);
                    name_layout = rdpq_paragraph_builder_end();
                } else {
                    name_layout = rdpq_paragraph_build(
                        &(rdpq_textparms_t) { .style_id = selected_style, .wrap = WRAP_NONE },
                        FNT_DEFAULT, selected_name, &name_bytes);
                }
                rdpq_paragraph_t *padding_layout = rdpq_paragraph_build(
                    &(rdpq_textparms_t) { .style_id = selected_style, .wrap = WRAP_NONE },
                    FNT_DEFAULT,
                    wrap_pad, &padding_bytes
                );

                if (name_layout && padding_layout) {
                    file_list_ticker_name_width = (int)name_layout->advance_x;
                    file_list_ticker_padding_width = (int)padding_layout->advance_x;
                    file_list_ticker_font = font;
                    file_list_ticker_style = selected_style;
                    file_list_ticker_search = query != NULL;
                    snprintf(file_list_ticker_query, sizeof(file_list_ticker_query),
                             "%s", query ? query : "");
                    if (search_changed) {
                        file_list_ticker_offset = 0.0f;
                        file_list_ticker_delay_frames = FILE_ENTRY_TICKER_START_DELAY;
                    }
                    file_list_ticker_widths_valid = true;
                }

                if (name_layout) rdpq_paragraph_free(name_layout);
                if (padding_layout) rdpq_paragraph_free(padding_layout);
            }

            if (file_list_ticker_widths_valid && file_list_ticker_name_width > name_width) {
                int first_baseline = INT_MAX;
                for (int i = 0; i < layout->nchars; i++) {
                    if (layout->chars[i].y < first_baseline) {
                        first_baseline = layout->chars[i].y;
                    }
                }

                int line_step = layout->nlines > 1
                    ? (int)((layout->advance_y - first_baseline) / (layout->nlines - 1))
                    : 0;
                int row = selected - starting_position;
                int ticker_y = name_y + first_baseline + row * line_step;
                int cycle_width = file_list_ticker_name_width + file_list_ticker_padding_width;

                if (file_list_ticker_delay_frames > 0) {
                    file_list_ticker_delay_frames--;
                } else {
                    file_list_ticker_offset += FILE_ENTRY_TICKER_SCROLL_SPEED;
                }
                if ((int)file_list_ticker_offset >= cycle_width) {
                    file_list_ticker_offset -= (float)cycle_width;
                }

                ui_components_box_draw(
                    name_x, highlight_y,
                    name_x + name_width, highlight_y + highlight_height,
                    FILE_LIST_HIGHLIGHT_COLOR
                );
                rdpq_set_scissor(name_x, highlight_y, name_x + name_width, highlight_y + highlight_height);
                if (query) {
                    rdpq_paragraph_builder_begin(
                        &(rdpq_textparms_t) { .wrap = WRAP_NONE }, FNT_DEFAULT, NULL);
                    for (int i = 0; i < 2; i++) {
                        ui_components_search_name_span(selected_name, query);
                        rdpq_paragraph_builder_span(wrap_pad, strlen(wrap_pad));
                    }
                    rdpq_paragraph_t *ticker = rdpq_paragraph_builder_end();
                    if (ticker) {
                        rdpq_paragraph_render(ticker, name_x - (int)file_list_ticker_offset, ticker_y);
                        rdpq_paragraph_free(ticker);
                    }
                } else {
                    char scroll_name[576];
                    snprintf(scroll_name, sizeof(scroll_name), "%s%s%s%s",
                             selected_name, wrap_pad, selected_name, wrap_pad);
                    size_t scroll_len = strlen(scroll_name);
                    rdpq_text_printn(
                        &(rdpq_textparms_t) { .style_id = selected_style },
                        FNT_DEFAULT,
                        name_x - (int)file_list_ticker_offset, ticker_y,
                        scroll_name, scroll_len
                    );
                }
                rdpq_set_scissor(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT);
            }
        }

        if (show_size) {
            rdpq_paragraph_builder_begin(
                &(rdpq_textparms_t) {
                    .width = VISIBLE_AREA_WIDTH - (show_scrollbar ? LIST_SCROLLBAR_WIDTH : 0)
                        - (TEXT_MARGIN_HORIZONTAL * 2),
                    .height = LAYOUT_ACTIONS_SEPARATOR_Y - VISIBLE_AREA_Y0  - (TEXT_MARGIN_VERTICAL * 2) - header_height,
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
                    // TODO: add option to use font icons instead of file sizes.
                    rdpq_paragraph_builder_span(file_size, format_file_size(file_size, entry->size));
                }
                else {
                    rdpq_paragraph_builder_span(directory_icon, 5);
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
                name_y
            );

            rdpq_paragraph_free(layout);
        }
    }
}

void ui_components_file_list_draw(
    entry_t *list, int entries, int selected, int visible_items, bool show_size,
    const char *column_header, const char *empty_message
) {
    file_list_draw(list, entries, selected, visible_items, show_size, column_header, empty_message, NULL);
}

void ui_components_file_list_draw_search(
    entry_t *list, int entries, int selected, int visible_items,
    const char *column_header, const char *empty_message, const char *query
) {
    file_list_draw(list, entries, selected, visible_items, false, column_header, empty_message, query);
}
