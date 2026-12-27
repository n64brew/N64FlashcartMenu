// Exercise the production Favorites view with narrow, host-side menu and
// renderer stubs. The actual result enum and view declarations are included.
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "menu/bookkeeping.h"

#define MENU_STRUCT_H__
#define UI_COMPONENTS_H__
#define SOUND_H__
#define RGBA32(r, g, b, a) 0

typedef struct { int unused; } surface_t;
typedef struct { int width, height, align, valign, wrap, line_spacing; } rdpq_textparms_t;
enum { ALIGN_LEFT, ALIGN_RIGHT, ALIGN_CENTER, VALIGN_TOP, WRAP_ELLIPSES };
enum { SFX_CURSOR, SFX_ERROR, SFX_ENTER, SFX_EXIT, SFX_SETTING };
enum {
    MENU_MODE_BROWSER, MENU_MODE_HISTORY, MENU_MODE_FAVORITE,
    MENU_MODE_LOAD_ROM, MENU_MODE_LOAD_DISK, MENU_MODE_LOAD_ROM_PATCH
};

typedef struct {
    bookkeeping_t bookkeeping;
    struct { bool go_down, go_up, go_fast, enter, back, go_left, go_right, options; } actions;
    struct {
        int load_favorite_id, load_history_id;
        bool rom_patch_selecting_rom, rom_patch_rom_selected;
        path_t *rom_path;
        int rom_info;
    } load;
    int next_mode;
    time_t current_time;
} menu_t;

#include "../src/menu/views/views.h"

static bool available = true;
static char dialog_text[256], status_text[256];
static favorite_folder_open_result_t open_result;
static favorite_result_t remove_result;

bool bookkeeping_is_available(void) { return available; }
favorite_result_t bookkeeping_favorite_remove(bookkeeping_t *b, int selection) {
    (void)b;
    (void)selection;
    return remove_result;
}
favorite_folder_open_result_t view_browser_open_favorite_folder(menu_t *m, const char *path) {
    (void)m;
    assert(strcmp(path, "/Games") == 0);
    return open_result;
}

static void sound_play_effect(int effect) { (void)effect; }
static void rom_info_free_meta(int *info) { (void)info; }
static void rdpq_attach(surface_t *display, void *z) { (void)display; (void)z; }
static void rdpq_detach_show(void) {}
static void ui_components_background_draw(void) {}
static void ui_components_tabs_common_draw(int tab) { (void)tab; }
static void ui_components_layout_draw_tabbed(void) {}
static void ui_components_box_draw(int x0, int y0, int x1, int y1, int color) {
    (void)x0; (void)y0; (void)x1; (void)y1; (void)color;
}
static void ui_components_list_scrollbar_draw(int position, int items, int visible) {
    (void)position; (void)items; (void)visible;
}
static void rdpq_text_printf(const rdpq_textparms_t *params, int font, int x, int y, const char *fmt, ...) {
    (void)params; (void)font; (void)x; (void)y; (void)fmt;
}
static void ui_components_messagebox_draw(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(dialog_text, sizeof(dialog_text), fmt, args);
    va_end(args);
}
static void ui_components_actions_bar_text_draw(int style, int align, int valign, const char *fmt, ...) {
    (void)style; (void)align; (void)valign;
    va_list args;
    va_start(args, fmt);
    vsnprintf(status_text, sizeof(status_text), fmt, args);
    va_end(args);
}

#include "../src/menu/views/history_favorites.c"

static void test_nonfatal_feedback(void) {
    const int screens[] = {
        MENU_MODE_BROWSER, MENU_MODE_LOAD_ROM, MENU_MODE_LOAD_DISK, MENU_MODE_LOAD_ROM_PATCH
    };
    const favorite_result_t results[] = { FAVORITE_FULL, FAVORITE_INVALID, FAVORITE_IO_ERROR };
    for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
        for (size_t j = 0; j < sizeof(results) / sizeof(results[0]); j++) {
            menu_t m = { .next_mode = screens[i] };
            m.load.load_favorite_id = 3;
            m.load.load_history_id = 5;
            m.load.rom_path = path_create("sd:/Game.z64");
            view_favorite_feedback_reset();
            view_favorite_add_result(&m, results[j]);
            dialog_text[0] = 0;
            view_favorite_feedback_draw();
            assert(strstr(dialog_text, "A/B: Close"));
            assert(view_favorite_feedback_process(&m)); // no input: stay open
            m.actions.enter = true;
            assert(view_favorite_feedback_process(&m)); // consumes dismiss input
            assert(!view_favorite_feedback_process(&m));
            assert(m.next_mode == screens[i]);
            assert(m.load.load_favorite_id == 3 && m.load.load_history_id == 5);
            assert(strcmp(path_get(m.load.rom_path), "sd:/Game.z64") == 0);
            path_free(m.load.rom_path);
        }
    }
    menu_t m = { .next_mode = MENU_MODE_LOAD_DISK };
    view_favorite_add_result(&m, FAVORITE_FULL);
    m.actions.back = true;
    assert(view_favorite_feedback_process(&m));
    assert(!view_favorite_feedback_process(&m));
    assert(m.next_mode == MENU_MODE_LOAD_DISK);

    available = false;
    view_favorite_add_result(&m, FAVORITE_IO_ERROR);
    view_favorite_feedback_draw();
    assert(strstr(dialog_text, "read-only") && strstr(dialog_text, "Restart"));
    view_favorite_feedback_reset();
}

static void test_restore_and_read_only_status(void) {
    menu_t m = { .next_mode = MENU_MODE_FAVORITE };
    m.bookkeeping.favorite_items[0] = (bookkeeping_item_t){
        .primary_path = path_create("/Games"), .bookkeeping_type = BOOKKEEPING_TYPE_FOLDER
    };
    view_favorite_init(&m);
    m.actions.enter = true;
    open_result = FAVORITE_FOLDER_OPEN_RESTORE_FAILED;
    process(&m);
    assert(strstr(favorite_status, "previous location restore failed"));
    assert(m.next_mode == MENU_MODE_FAVORITE && selected_item == 0);
    open_result = FAVORITE_FOLDER_OPEN_TOO_LARGE_RESTORE_FAILED;
    process(&m);
    assert(strstr(favorite_status, "too large") && strstr(favorite_status, "restore failed"));

    open_result = FAVORITE_FOLDER_OPEN_OK;
    process(&m);
    assert(m.next_mode == MENU_MODE_BROWSER);

    m.actions.enter = false;
    view_favorite_init(&m);
    draw(&m, NULL);
    assert(strstr(status_text, "read-only"));
    m.actions.options = true;
    remove_result = FAVORITE_IO_ERROR;
    process(&m);
    assert(strstr(favorite_status, "Read-only") && selected_item == 0);
    path_free(m.bookkeeping.favorite_items[0].primary_path);
}

int main(void) {
    test_nonfatal_feedback();
    test_restore_and_read_only_status();
    puts("Favorite view: nonfatal modal, input consumption, read-only and restore failure feedback passed");
    return 0;
}
