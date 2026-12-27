#include <stdarg.h>
#include <string.h>
#include "../bookkeeping.h"
#include "../fonts.h"
#include "../ui_components/constants.h"
#include "../sound.h"
#include "views.h"


typedef enum {
    BOOKKEEPING_TAB_CONTEXT_HISTORY,
    BOOKKEEPING_TAB_CONTEXT_FAVORITE,
    BOOKKEEPING_TAB_CONTEXT_NONE
} bookkeeping_tab_context_t;


static bookkeeping_tab_context_t tab_context = BOOKKEEPING_TAB_CONTEXT_NONE;
static int selected_item = -1;
static bookkeeping_item_t *item_list;
static uint16_t item_max = 0;
#define VISIBLE_ITEMS 8
#define ROW_HEIGHT 38
static int first_visible;
static const char *favorite_status;

// Nonfatal favorite errors must not invoke the global error screen: it
// discards the load target and always returns to the file browser.
static const char *favorite_feedback;

void view_favorite_feedback_reset(void) {
    favorite_feedback = NULL;
}

bool view_favorite_feedback_process(menu_t *menu) {
    if (!favorite_feedback) return false;
    if (menu->actions.enter || menu->actions.back) {
        view_favorite_feedback_reset();
        sound_play_effect(SFX_EXIT);
    }
    return true;
}

void view_favorite_feedback_draw(void) {
    if (favorite_feedback)
        ui_components_messagebox_draw("%s\n\nA/B: Close", favorite_feedback);
}

void view_favorite_add_result(menu_t *menu, favorite_result_t result) {
    (void)menu;
    switch (result) {
        case FAVORITE_OK:
            sound_play_effect(SFX_SETTING);
            return;
        case FAVORITE_FULL:
            favorite_feedback = "Favorites are full.\nRemove an item first.";
            break;
        case FAVORITE_INVALID:
            favorite_feedback = "Cannot add this path to favorites.";
            break;
        case FAVORITE_IO_ERROR:
            favorite_feedback = bookkeeping_is_available()
                ? "Couldn't save favorites."
                : "History and Favorites are read-only.\nCheck storage/recovery files.\nRestart the menu to retry.";
            break;
    }
    sound_play_effect(SFX_ERROR);
}

static int occupied_extent(void) {
    int count = item_max;
    while (count > 0 && item_list[count - 1].bookkeeping_type == BOOKKEEPING_TYPE_EMPTY) count--;
    return count;
}

static void keep_selected_visible(void) {
    if (selected_item < first_visible) first_visible = selected_item < 0 ? 0 : selected_item;
    if (selected_item >= first_visible + VISIBLE_ITEMS) first_visible = selected_item - VISIBLE_ITEMS + 1;
}



static void item_reset_selected(void) {
    selected_item = -1;
    first_visible = 0;

    for(uint16_t i=0; i<item_max; i++) {
        if(item_list[i].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY) {
            selected_item = i;
            keep_selected_visible();
            break;
        }
    }  
}

static void item_move_next() {
    int last = selected_item;

    do
    {
        selected_item++;

        if(selected_item >= item_max) {
            selected_item = last;
            break;
        } else if(item_list[selected_item].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY) {
            break;
        }
    } while (true);  
}

static void item_move_previous() {
    int last = selected_item;
    do
    {
        selected_item--;

        if(selected_item < 0) {
            selected_item = last;
            break;
        } else if(item_list[selected_item].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY) {
            break;
        }
    } while (true);
}

static void process(menu_t *menu) {
    if(menu->actions.go_down) {
        favorite_status = NULL;
        int previous = selected_item;
        for (int i = 0; i < (menu->actions.go_fast ? VISIBLE_ITEMS : 1); i++) item_move_next();
        keep_selected_visible();
        if (previous != selected_item) sound_play_effect(SFX_CURSOR);
    } else if(menu->actions.go_up) {
        favorite_status = NULL;
        int previous = selected_item;
        for (int i = 0; i < (menu->actions.go_fast ? VISIBLE_ITEMS : 1); i++) item_move_previous();
        keep_selected_visible();
        if (previous != selected_item) sound_play_effect(SFX_CURSOR);
    } else if(menu->actions.enter && selected_item != -1) {
                
        if (tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE &&
            item_list[selected_item].bookkeeping_type == BOOKKEEPING_TYPE_FOLDER) {
            switch (view_browser_open_favorite_folder(menu, path_get(item_list[selected_item].primary_path))) {
                case FAVORITE_FOLDER_OPEN_OK:
                    menu->next_mode = MENU_MODE_BROWSER;
                    sound_play_effect(SFX_ENTER);
                    break;
                case FAVORITE_FOLDER_OPEN_MISSING:
                    favorite_status = "Folder missing. R: Remove item";
                    sound_play_effect(SFX_ERROR);
                    break;
                case FAVORITE_FOLDER_OPEN_TOO_LARGE:
                    favorite_status = "Folder too large for Jumper Pak";
                    sound_play_effect(SFX_ERROR);
                    break;
                case FAVORITE_FOLDER_OPEN_RESTORE_FAILED:
                    favorite_status = "Folder open and previous location restore failed";
                    sound_play_effect(SFX_ERROR);
                    break;
                case FAVORITE_FOLDER_OPEN_TOO_LARGE_RESTORE_FAILED:
                    favorite_status = "Folder too large; previous location restore failed";
                    sound_play_effect(SFX_ERROR);
                    break;
                default:
                    favorite_status = "Couldn't open favorite folder";
                    sound_play_effect(SFX_ERROR);
                    break;
            }
            return;
        }

        if(tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE) {
            menu->load.load_favorite_id = selected_item;
            menu->load.load_history_id = -1;
        } else if(tab_context == BOOKKEEPING_TAB_CONTEXT_HISTORY) {
            menu->load.load_history_id = selected_item;
            menu->load.load_favorite_id = -1;
        }           

        if(item_list[selected_item].bookkeeping_type == BOOKKEEPING_TYPE_DISK) {
            menu->next_mode = MENU_MODE_LOAD_DISK;
            sound_play_effect(SFX_ENTER);
        } else if(item_list[selected_item].bookkeeping_type == BOOKKEEPING_TYPE_PATCH) {
            menu->next_mode = MENU_MODE_LOAD_ROM_PATCH;
            sound_play_effect(SFX_ENTER);
        } else if(item_list[selected_item].bookkeeping_type == BOOKKEEPING_TYPE_ROM) {
            if (menu->load.rom_patch_selecting_rom) {
                rom_info_free_meta(&menu->load.rom_info);
                path_free(menu->load.rom_path);
                menu->load.rom_path = path_clone(item_list[selected_item].primary_path);
                menu->load.load_history_id = -1;
                menu->load.load_favorite_id = -1;
                menu->load.rom_patch_selecting_rom = false;
                menu->load.rom_patch_rom_selected = true;
                menu->next_mode = MENU_MODE_LOAD_ROM_PATCH;
            } else {
                menu->next_mode = MENU_MODE_LOAD_ROM;
            }
            sound_play_effect(SFX_ENTER);
        }
    } else if (menu->actions.go_left) {
        if(tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE) {
            menu->next_mode = MENU_MODE_HISTORY;
        } else if(tab_context == BOOKKEEPING_TAB_CONTEXT_HISTORY) {
            menu->next_mode = MENU_MODE_BROWSER;
        }
        sound_play_effect(SFX_CURSOR);       
    } else if (menu->actions.go_right) {
        if(tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE) {
            menu->next_mode = MENU_MODE_BROWSER;
        } else if(tab_context == BOOKKEEPING_TAB_CONTEXT_HISTORY) {
            menu->next_mode = MENU_MODE_FAVORITE;
        }
        sound_play_effect(SFX_CURSOR);
    }else if(tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE && menu->actions.options && selected_item != -1) {
        if (bookkeeping_favorite_remove(&menu->bookkeeping, selected_item) == FAVORITE_OK) {
            int previous = selected_item;
            item_reset_selected();
            if (selected_item >= 0) {
                int extent = occupied_extent();
                if (previous >= extent) previous = extent - 1;
                if (item_list[previous].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY) selected_item = previous;
                keep_selected_visible();
            }
            favorite_status = NULL;
            sound_play_effect(SFX_SETTING);
        } else {
            favorite_status = bookkeeping_is_available() ? "Couldn't save favorites" : "Read-only: restart the menu to retry";
            sound_play_effect(SFX_ERROR);
        }
    }
}

// Escape user-controlled names before passing them to libdragon's text renderer.
static void escape_text(char *out, size_t capacity, const char *input) {
    size_t n = 0;
    while (*input && n + 2 < capacity) {
        if (*input == '^' || *input == '$') out[n++] = *input;
        out[n++] = *input++;
    }
    out[n] = 0;
}

static void draw_list(menu_t *menu, surface_t *display) {
    (void)menu;
    (void)display;
    int top = VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TAB_HEIGHT + TEXT_OFFSET_VERTICAL;
    int extent = occupied_extent();
    int rows = tab_context == BOOKKEEPING_TAB_CONTEXT_HISTORY ? HISTORY_COUNT : extent;
    int end = first_visible + VISIBLE_ITEMS;
    if (end > rows) end = rows;

    for (int i = first_visible; i < end; i++) {
        int y = top + (i - first_visible) * ROW_HEIGHT;
        if (i == selected_item) {
            ui_components_box_draw(VISIBLE_AREA_X0, y, VISIBLE_AREA_X0 + FILE_LIST_HIGHLIGHT_WIDTH,
                y + ROW_HEIGHT, FILE_LIST_HIGHLIGHT_COLOR);
        }

        const bookkeeping_item_t *item = &item_list[i];
        bool folder = item->bookkeeping_type == BOOKKEEPING_TYPE_FOLDER;
        char name[512], detail[512];
        const char *primary = path_has_value(item->primary_path) ? path_last_get(item->primary_path) : "";
        if (folder && !*primary) primary = "SD card root";
        escape_text(name, sizeof(name), primary);
        escape_text(detail, sizeof(detail), folder ? path_get(item->primary_path) :
            (path_has_value(item->secondary_path) ? path_last_get(item->secondary_path) : ""));

        rdpq_text_printf(&(rdpq_textparms_t) {
            .width = VISIBLE_AREA_WIDTH - 2 * TEXT_MARGIN_HORIZONTAL - LIST_SCROLLBAR_WIDTH,
            .height = ROW_HEIGHT,
            .align = ALIGN_LEFT,
            .valign = VALIGN_TOP,
            .wrap = WRAP_ELLIPSES,
            .line_spacing = TEXT_OFFSET_VERTICAL,
        }, FNT_DEFAULT, VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL, y,
            "%d  : %s%s\n     %s", i + 1, folder ? "^03[DIR]^00 " : "", name, detail);
    }
    if (tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE && extent > VISIBLE_ITEMS) {
        ui_components_list_scrollbar_draw(selected_item, extent, VISIBLE_ITEMS);
    }
}

static void draw(menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);

    ui_components_background_draw();

    if(tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE) {
        ui_components_tabs_common_draw(2);
    } else if(tab_context == BOOKKEEPING_TAB_CONTEXT_HISTORY) {
        ui_components_tabs_common_draw(1);
    }

    ui_components_layout_draw_tabbed();

    draw_list(menu, display);

    if(selected_item != -1) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "%s\n\n",
            item_list[selected_item].bookkeeping_type == BOOKKEEPING_TYPE_FOLDER ? "A: Open folder" : "A: Load Game"
        );
        
        if(tab_context == BOOKKEEPING_TAB_CONTEXT_FAVORITE && selected_item != -1) {
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT, VALIGN_TOP,
                "R: Remove item\n"
                "\n"
            );
        }
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "C-▼/▲ Fast Scroll | ◀ Tabs ▶\n"
        "%s",
        favorite_status ? favorite_status : !bookkeeping_is_available()
            ? "History/Favorites read-only: check storage" : ctime(&menu->current_time)
    );    

    rdpq_detach_show();   
}

void view_favorite_init (menu_t *menu) {
    favorite_status = NULL;
    tab_context = BOOKKEEPING_TAB_CONTEXT_FAVORITE;
    item_list = menu->bookkeeping.favorite_items;
    item_max = FAVORITES_COUNT;

    item_reset_selected();
}

void view_favorite_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display); 
}

void view_history_init (menu_t *menu) {
    favorite_status = NULL;
    tab_context = BOOKKEEPING_TAB_CONTEXT_HISTORY;
    item_list = menu->bookkeeping.history_items;
    item_max = HISTORY_COUNT;

    item_reset_selected();
}

void view_history_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display); 
}
