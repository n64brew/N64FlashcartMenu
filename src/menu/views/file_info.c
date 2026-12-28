#include <sys/stat.h>
#include <inttypes.h>
#include "../rom_integrity.h"
#include "../sound.h"

#include "views.h"

static struct stat st;

static file_info_t info;
static rom_integrity_status_t integrity_status;
static bool can_verify;

static void draw_integrity(void) {
    const char *result = "";
    switch (integrity_status) {
        case ROM_INTEGRITY_RUNNING:
            ui_components_loader_draw(rom_integrity_progress(), "Verifying ROM...");
            break;
        case ROM_INTEGRITY_MATCH: result = "Reference match"; break;
        case ROM_INTEGRITY_UNKNOWN: result = "No reference match"; break;
        case ROM_INTEGRITY_INVALID: result = "Unsupported ROM format"; break;
        case ROM_INTEGRITY_IO_ERROR: result = "Unable to read ROM"; break;
        default: break;
    }
    if (integrity_status != ROM_INTEGRITY_RUNNING) {
        if (integrity_status == ROM_INTEGRITY_MATCH || integrity_status == ROM_INTEGRITY_UNKNOWN) {
            ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_CENTER,
                "Last ROM scan\n\n%s\nCRC32: %08" PRIX32 "\nCRC32 and SHA-1 checked\nRecheck after file changes\n%s\n%s",
                result, rom_integrity_crc32(), rom_integrity_database_source(),
                rom_integrity_database_version());
        } else {
            ui_components_main_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_CENTER,
                "Last ROM scan\n\n%s", result);
        }
    }
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
        integrity_status == ROM_INTEGRITY_RUNNING ? "B: Cancel" : "B: Back");
}

static void process (menu_t *menu) {
    // USB boot can request another mode while this view is open.
    if (menu->next_mode != menu->mode) {
        rom_integrity_cancel();
        integrity_status = ROM_INTEGRITY_IDLE;
        return;
    }
    if (integrity_status != ROM_INTEGRITY_IDLE) {
        if (menu->actions.back) {
            rom_integrity_cancel();
            integrity_status = ROM_INTEGRITY_IDLE;
            sound_play_effect(SFX_EXIT);
        } else if (integrity_status == ROM_INTEGRITY_RUNNING) {
            integrity_status = rom_integrity_step();
        }
        return;
    }
    if (can_verify && menu->actions.enter) {
        path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
        integrity_status = path ? rom_integrity_start(path_get(path)) : ROM_INTEGRITY_IO_ERROR;
        if (path) path_free(path);
        sound_play_effect(SFX_ENTER);
    } else if (info.pak_file_attributes.is_controller_pak_dump && menu->actions.enter) {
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

    if (integrity_status != ROM_INTEGRITY_IDLE) {
        draw_integrity();
        rdpq_detach_show();
        return;
    }

    ui_components_file_info_draw(menu->browser.entry->name, &info);

    if (can_verify) {
        ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
            "A: Verify ROM integrity\nB: Back");
    } else if (info.pak_file_attributes.is_controller_pak_dump) {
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
    rom_integrity_cancel();
    integrity_status = ROM_INTEGRITY_IDLE;
    can_verify = false;
    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);

    if (stat(path_get(path), &st)) {
        menu_show_error(menu, "Couldn't obtain file information");
        info = (file_info_t){0};
    } else {
        info = (file_info_t){
            .directory = S_ISDIR(st.st_mode),
            .mtime = st.st_mtime,
            .size = st.st_size,
            .fat_file_attributes = { .is_read_only = FAT_ATTR_IS_RDO(&st), .is_hidden = FAT_ATTR_IS_HID(&st), .is_system = FAT_ATTR_IS_SYS(&st), .is_archive = FAT_ATTR_IS_ARC(&st) },
            .zip_file_attributes = { .writeable = (st.st_mode & S_IWUSR), .encrypted = false, .compressed_size = 0, .crc32 = 0 },
            .pak_file_attributes = { .is_controller_pak_dump = false, .is_controller_pak_dump_note = false }
        };
    }

    can_verify = !info.directory && !menu->browser.archive &&
        menu->browser.entry->type == ENTRY_TYPE_ROM && info.size >= 4096;
    path_free(path);
}

void view_file_info_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
