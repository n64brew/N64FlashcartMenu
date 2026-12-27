#include <sys/stat.h>
#include "../sound.h"
#include "utils/cpakfs_utils.h"
#include "utils/fs.h"

#include "views.h"

static struct stat st;

static file_info_t info;
static uint8_t pak_serial[CPAKFS_SERIAL_SIZE];
static bool pak_serial_valid;
static char pak_serial_hex[CPAKFS_SERIAL_SIZE * 2 + 1];
static char pak_random_hex[33];
static char pak_marker[7];
static uint16_t pak_flags;

static void process (menu_t *menu) {
    if (info.pak_file_attributes.is_controller_pak_dump && menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        menu->next_mode = MENU_MODE_CONTROLLER_PAK_DUMP_INFO;
    } else if (info.pak_file_attributes.is_controller_pak_dump_note  && menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        menu->next_mode = MENU_MODE_CONTROLLER_PAK_DUMP_NOTE_INFO;
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_layout_draw();

    ui_components_file_info_draw(menu->browser.entry->name, &info);

    if (pak_serial_valid) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT,
            VALIGN_TOP,
            "\n"
            "\n"
            "\n"
            "\n"
            "\n"
            "\n"
            "\n"
            "\n"
            "\n"
            " C-Pak ID (hex): %.16s\n"
            "                 %.16s\n"
            "                 %.16s\n"
            " Bytes 00-15: %s\n"
            " Bytes 16-21: %s\n"
            " Bytes 22-23: %04X",
            pak_serial_hex,
            pak_serial_hex + 16,
            pak_serial_hex + 32,
            pak_random_hex,
            pak_marker,
            pak_flags
        );
    }

    if (info.pak_file_attributes.is_controller_pak_dump) {
        ui_components_actions_bar_text_draw(STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "A: Restore to Controller Pak\n"
            "B: Back"
        );
    } else if (info.pak_file_attributes.is_controller_pak_dump_note) {
        ui_components_actions_bar_text_draw(STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "A: Restore note to Controller Pak\n"
            "B: Back"
        );
    } else {
        ui_components_actions_bar_text_draw(STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n"
            "B: Exit"
        );
    }

    rdpq_detach_show();
}


void view_file_info_init (menu_t *menu) {
    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
    pak_serial_valid = false;

    if (stat(path_get(path), &st)) {
        menu_show_error(menu, "Couldn't obtain file information");
        info = (file_info_t){0};
    } else {
        bool is_controller_pak_dump = file_has_extensions(
            path_get(path),
            (const char *[]){"pak", "mpk", NULL}
        );
        info = (file_info_t){
            .directory = S_ISDIR(st.st_mode),
            .mtime = st.st_mtime,
            .size = st.st_size,
            .fat_file_attributes = { .is_read_only = FAT_ATTR_IS_RDO(&st), .is_hidden = FAT_ATTR_IS_HID(&st), .is_system = FAT_ATTR_IS_SYS(&st), .is_archive = FAT_ATTR_IS_ARC(&st) },
            .zip_file_attributes = { .writeable = (st.st_mode & S_IWUSR), .encrypted = false, .compressed_size = 0, .crc32 = 0 },
            .pak_file_attributes = {
                .is_controller_pak_dump = is_controller_pak_dump,
                .is_controller_pak_dump_note = false
            }
        };
        pak_serial_valid =
            is_controller_pak_dump &&
            cpakfs_image_serial(path_get(path), pak_serial);
        if (pak_serial_valid) {
            cpakfs_serial_format(
                pak_serial,
                pak_serial_hex,
                sizeof(pak_serial_hex)
            );
            cpakfs_serial_format_parts(
                pak_serial,
                pak_random_hex,
                sizeof(pak_random_hex),
                pak_marker,
                &pak_flags
            );
        }
    }

    path_free(path);
}

void view_file_info_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
