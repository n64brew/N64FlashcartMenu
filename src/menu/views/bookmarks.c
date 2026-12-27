#include <stdio.h>
#include <string.h>

#include "../folder_bookmarks.h"
#include "../fonts.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include "views.h"

static int selected;
static const char *status;

static bool current_folder_bookmarkable(menu_t *menu) {
    return menu->browser.valid && !menu->browser.archive &&
           directory_exists(path_get(menu->browser.directory));
}

static void add_current(menu_t *menu) {
    if (!current_folder_bookmarkable(menu)) {
        status = "Return to a real folder before adding a bookmark.";
        sound_play_effect(SFX_ERROR);
        return;
    }
    const char *path = strip_fs_prefix(path_get(menu->browser.directory));
    switch (folder_bookmarks_add(&menu->bookmarks, path)) {
        case FOLDER_BOOKMARK_OK:
            selected = menu->bookmarks.count - 1;
            status = "Folder bookmarked.";
            sound_play_effect(SFX_SETTING);
            break;
        case FOLDER_BOOKMARK_DUPLICATE:
            status = "This folder is already bookmarked.";
            break;
        case FOLDER_BOOKMARK_FULL:
            status = "Bookmarks are full. Remove one first.";
            sound_play_effect(SFX_ERROR);
            break;
        case FOLDER_BOOKMARK_INVALID:
            status = "Folder path is too long or invalid.";
            sound_play_effect(SFX_ERROR);
            break;
        default:
            status = "Couldn't save bookmarks.";
            sound_play_effect(SFX_ERROR);
            break;
    }
}

static void process(menu_t *menu) {
    int count = menu->bookmarks.count;
    if (menu->actions.go_down && selected < count - 1) {
        selected++;
        status = NULL;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_up && selected > 0) {
        selected--;
        status = NULL;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        menu->next_mode = MENU_MODE_FAVORITE;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_right || menu->actions.back) {
        menu->next_mode = MENU_MODE_BROWSER;
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.lz_context) {
        add_current(menu);
    } else if (menu->actions.enter && selected >= 0 && selected < count) {
        switch (view_browser_open_bookmark(menu, menu->bookmarks.entries[selected].path)) {
            case BOOKMARK_OPEN_OK:
                menu->next_mode = MENU_MODE_BROWSER;
                sound_play_effect(SFX_ENTER);
                break;
            case BOOKMARK_OPEN_MISSING:
                status = "Folder missing. R: Remove bookmark.";
                sound_play_effect(SFX_ERROR);
                break;
            case BOOKMARK_OPEN_TOO_LARGE:
                status = "Folder too large for Jumper Pak.";
                sound_play_effect(SFX_ERROR);
                break;
            default:
                status = "Couldn't open bookmarked folder.";
                sound_play_effect(SFX_ERROR);
                break;
        }
    } else if (menu->actions.options && selected >= 0 && selected < count) {
        if (folder_bookmarks_remove(&menu->bookmarks, selected) == FOLDER_BOOKMARK_OK) {
            if (selected >= menu->bookmarks.count) selected = menu->bookmarks.count - 1;
            status = "Bookmark removed. Folder unchanged.";
            sound_play_effect(SFX_SETTING);
        } else {
            status = "Couldn't save bookmarks.";
            sound_play_effect(SFX_ERROR);
        }
    }
}

// User-controlled text may contain the RDP text escape characters.
static void escape_text(char *out, const char *input) {
    while (*input) {
        if (*input == '^' || *input == '$') *out++ = *input;
        *out++ = *input++;
    }
    *out = '\0';
}

static void draw(menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);
    ui_components_background_draw();
    ui_components_tabs_common_draw(3);
    ui_components_layout_draw_tabbed();

    if (!menu->bookmarks.available) {
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_CENTER,
            "Couldn't read menu/bookmarks.ini.\nCheck the SD card and restart the menu.");
    } else if (!menu->bookmarks.count) {
        ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_CENTER,
            "No folder bookmarks yet.\nPress L or Z to bookmark the current folder.");
    } else {
        const int top = VISIBLE_AREA_Y0 + TAB_HEIGHT + BORDER_THICKNESS + 3;
        const int row_height = (LAYOUT_ACTIONS_SEPARATOR_Y - top) / FOLDER_BOOKMARK_COUNT;
        const rdpq_textparms_t params = {
            .width = VISIBLE_AREA_WIDTH - 2 * TEXT_MARGIN_HORIZONTAL,
            .height = row_height,
            .wrap = WRAP_ELLIPSES,
            .style_id = STL_DEFAULT,
        };
        for (int i = 0; i < menu->bookmarks.count; i++) {
            const folder_bookmark_t *entry = &menu->bookmarks.entries[i];
            int y = top + i * row_height;
            if (i == selected) {
                ui_components_box_draw(VISIBLE_AREA_X0, y,
                    VISIBLE_AREA_X1, y + row_height, FILE_LIST_HIGHLIGHT_COLOR);
            }
            char name[2 * FOLDER_BOOKMARK_PATH_MAX + 1];
            char path[2 * FOLDER_BOOKMARK_PATH_MAX + 1];
            escape_text(name, folder_bookmark_display_name(entry));
            escape_text(path, entry->path);
            rdpq_text_printf(&params, FNT_DEFAULT,
                VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL, y + 2,
                "%s\n%s", name, path);
        }
    }
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        "A: Open | R: Remove | L/Z: Add current | B: Files\n%s",
        status ? status : "Up/Down: Select | Left/Right: Tabs");
    rdpq_detach_show();
}

void view_bookmarks_init(menu_t *menu) {
    selected = menu->bookmarks.count > 0 ? 0 : -1;
    status = NULL;
}

void view_bookmarks_display(menu_t *menu, surface_t *display) {
    if (menu->next_mode == MENU_MODE_BOOKMARKS) process(menu);
    draw(menu, display);
}
