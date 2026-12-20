#include "boot/boot.h"
#include <fatfs/ff.h>
#include "../cart_load.h"
#include "../rom_patch_info.h"
#include "../sound.h"
#include "../shadow_cpak.h"
#include "utils/fs.h"
#include "views.h"

static bool load_pending;
static bool show_expansion_pak_warning;
static bool show_shadow_cpak_warning;
static bool launch_without_shadow_cpak;
static uint32_t patched_rom_size;
static bool save_after_patch;
static path_t *patched_rom_output_path;
static path_t *patched_rom_final_path;
static path_t *patched_rom_backup_path;
static char patched_rom_export_error[160];
static char shadow_cpak_launch_error[320];
static bool inherited_cic_override;
static rom_cic_type_t inherited_cic_type;
static bool inherited_save_override;
static rom_save_type_t inherited_save_type;
static bool inherited_tv_override;
static rom_tv_type_t inherited_tv_type;

static void draw_saving_patched_rom(float progress);
static void finish_boot(menu_t *menu);
static void apply_save_and_boot(menu_t *menu, void *arg);
static void draw_progress(float progress);

static void draw_shadow_cpak_progress(float progress, const char *operation) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, operation);
        rdpq_detach_show();
    }
}

static void draw_preparing_patched_rom(float progress) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Preparing patched ROM file...");
        rdpq_detach_show();
    }
}

static int find_menu_item_index_by_arg(const component_context_menu_t *menu, void *target_arg) {
    for (int i = 0; menu->list[i].text != NULL; i++) {
        if (menu->list[i].arg == target_arg) return i;
    }
    return 0;
}

static int get_cic_selection(menu_t *menu);
static int get_save_selection(menu_t *menu);
static int get_tv_selection(menu_t *menu);
static int get_clear_rdram_selection(menu_t *menu);

static void set_cic_type(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_override_cic_type(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (rom_cic_type_t)arg
    );
    if ((rom_cic_type_t)arg == ROM_CIC_TYPE_AUTOMATIC && err == ROM_OK) {
        menu->load.rom_info.boot_override.cic = inherited_cic_override;
        menu->load.rom_info.boot_override.cic_type = inherited_cic_type;
    }
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch CIC override");
}

static void set_save_type(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_override_save_type(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (rom_save_type_t)arg
    );
    if ((rom_save_type_t)arg == SAVE_TYPE_AUTOMATIC && err == ROM_OK) {
        menu->load.rom_info.boot_override.save = inherited_save_override;
        menu->load.rom_info.boot_override.save_type = inherited_save_type;
    }
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch save-type override");
}

static void set_tv_type(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_override_tv_type(
        menu->load.rom_patch_path,
        &menu->load.rom_info,
        (rom_tv_type_t)arg
    );
    if ((rom_tv_type_t)arg == ROM_TV_TYPE_AUTOMATIC && err == ROM_OK) {
        menu->load.rom_info.boot_override.tv = inherited_tv_override;
        menu->load.rom_info.boot_override.tv_type = inherited_tv_type;
    }
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch TV override");
}

static void set_clear_rdram(menu_t *menu, void *arg) {
    rom_err_t err = rom_config_patch_setting_set_clear_rdram(
        menu->load.rom_patch_path,
        (bool)arg
    );
    if (err == ROM_OK) menu->load.rom_info.settings.clear_rdram_enabled = (bool)arg;
    if (err != ROM_OK) menu_show_error(menu, "Couldn't save patch RDRAM override");
}

static void add_favorite(menu_t *menu, void *arg) {
    (void)arg;
    bookkeeping_favorite_add(
        &menu->bookkeeping,
        menu->load.rom_patch_path,
        menu->load.rom_path,
        BOOKKEEPING_TYPE_PATCH
    );
}

static component_context_menu_t set_cic_type_context_menu = {
    .get_default_selection = get_cic_selection,
    .list = {
        {.text = "Automatic", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_AUTOMATIC},
        {.text = "CIC-6101", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_6101},
        {.text = "CIC-7102", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_7102},
        {.text = "CIC-6102 / 7101", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x102},
        {.text = "CIC-6103 / 7103", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x103},
        {.text = "CIC-6105 / 7105", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x105},
        {.text = "CIC-6106 / 7106", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_x106},
        {.text = "Aleck64 CIC-5101", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_5101},
        {.text = "64DD CIC-5167", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_5167},
        {.text = "NDDJ0 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8301},
        {.text = "NDDJ1 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8302},
        {.text = "NDDJ2 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8303},
        {.text = "NDXJ0 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8401},
        {.text = "NDDE0 64DD IPL", .action = set_cic_type, .arg = (void *)ROM_CIC_TYPE_8501},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_save_type_context_menu = {
    .get_default_selection = get_save_selection,
    .list = {
        {.text = "Automatic", .action = set_save_type, .arg = (void *)SAVE_TYPE_AUTOMATIC},
        {.text = "None", .action = set_save_type, .arg = (void *)SAVE_TYPE_NONE},
        {.text = "EEPROM 4kbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_EEPROM_4KBIT},
        {.text = "EEPROM 16kbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_EEPROM_16KBIT},
        {.text = "SRAM 256kbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_SRAM_256KBIT},
        {.text = "SRAM 768kbit / 3 banks", .action = set_save_type, .arg = (void *)SAVE_TYPE_SRAM_BANKED},
        {.text = "SRAM 1Mbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_SRAM_1MBIT},
        {.text = "FlashRAM 1Mbit", .action = set_save_type, .arg = (void *)SAVE_TYPE_FLASHRAM_1MBIT},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_tv_type_context_menu = {
    .get_default_selection = get_tv_selection,
    .list = {
        {.text = "Automatic", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_AUTOMATIC},
        {.text = "PAL", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_PAL},
        {.text = "NTSC", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_NTSC},
        {.text = "MPAL", .action = set_tv_type, .arg = (void *)ROM_TV_TYPE_MPAL},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_clear_rdram_context_menu = {
    .get_default_selection = get_clear_rdram_selection,
    .list = {
        {.text = "Enabled", .action = set_clear_rdram, .arg = (void *)true},
        {.text = "Disabled", .action = set_clear_rdram, .arg = (void *)false},
        COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t patch_options_context_menu = { .list = {
    {.text = "Set CIC Type", .submenu = &set_cic_type_context_menu},
    {.text = "Set Save Type", .submenu = &set_save_type_context_menu},
    {.text = "Set TV Type", .submenu = &set_tv_type_context_menu},
    {.text = "Clear RDRAM on boot", .submenu = &set_clear_rdram_context_menu},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t rom_patch_options_context_menu = { .list = {
    {.text = "Set CIC Type", .submenu = &set_cic_type_context_menu},
    {.text = "Set Save Type", .submenu = &set_save_type_context_menu},
    {.text = "Set TV Type", .submenu = &set_tv_type_context_menu},
    {.text = "Clear RDRAM on boot", .submenu = &set_clear_rdram_context_menu},
    {.text = "Apply, copy ROM to SD, and boot", .action = apply_save_and_boot},
    {.text = "Add to favorites", .action = add_favorite},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t *get_options_context_menu(menu_t *menu) {
    return menu->load.rom_patch_rom_selected
        ? &rom_patch_options_context_menu
        : &patch_options_context_menu;
}

static int get_cic_selection(menu_t *menu) {
    return menu->load.rom_info.boot_override.cic
        ? find_menu_item_index_by_arg(
            &set_cic_type_context_menu,
            (void *)menu->load.rom_info.boot_override.cic_type
        )
        : 0;
}

static int get_save_selection(menu_t *menu) {
    return menu->load.rom_info.boot_override.save
        ? find_menu_item_index_by_arg(
            &set_save_type_context_menu,
            (void *)menu->load.rom_info.boot_override.save_type
        )
        : 0;
}

static int get_tv_selection(menu_t *menu) {
    return menu->load.rom_info.boot_override.tv
        ? find_menu_item_index_by_arg(
            &set_tv_type_context_menu,
            (void *)menu->load.rom_info.boot_override.tv_type
        )
        : 0;
}

static int get_clear_rdram_selection(menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_clear_rdram_context_menu,
        (void *)menu->load.rom_info.settings.clear_rdram_enabled
    );
}

static bool create_patched_rom_output(menu_t *menu, uint32_t target_size) {
    patched_rom_export_error[0] = '\0';
    path_t *output_path = path_clone(menu->load.rom_patch_path);
    const char *patch_filename = path_last_get(output_path);
    const char *patch_extension = strrchr(patch_filename, '.');
    size_t patch_stem_length = patch_extension
        ? (size_t)(patch_extension - patch_filename)
        : strlen(patch_filename);
    const char *rom_filename = path_last_get(menu->load.rom_path);
    const char *rom_extension = strrchr(rom_filename, '.');
    if (!rom_extension) rom_extension = ".z64";

    mz_ulong identity = mz_crc32(0, NULL, 0);
    identity = mz_crc32(
        identity,
        (const uint8_t *)path_get(menu->load.rom_path),
        strlen(path_get(menu->load.rom_path))
    );
    identity = mz_crc32(
        identity,
        (const uint8_t *)path_get(menu->load.rom_patch_path),
        strlen(path_get(menu->load.rom_patch_path))
    );

    size_t extension_length = strlen(rom_extension);
    size_t stem_limit = 255 - 1 - extension_length - 9;
    if (patch_stem_length > stem_limit) patch_stem_length = stem_limit;
    while (patch_stem_length > 0 && (patch_filename[patch_stem_length] & 0xC0) == 0x80) {
        patch_stem_length--;
    }

    char output_filename[256];
    snprintf(
        output_filename,
        sizeof(output_filename),
        "%.*s-%08lX%s",
        (int)patch_stem_length,
        patch_filename,
        (unsigned long)identity,
        rom_extension
    );
    path_pop(output_path);
    path_push(output_path, output_filename);
    path_t *temporary_path = path_clone(output_path);
    char temporary_filename[32];
    snprintf(temporary_filename, sizeof(temporary_filename), "._patch-%08lX.tmp", (unsigned long)identity);
    path_pop(temporary_path);
    path_push(temporary_path, temporary_filename);
    path_t *backup_path = path_clone(temporary_path);
    path_ext_replace(backup_path, "bak");
    remove(path_get(temporary_path));

    uint64_t total_bytes = 0;
    uint64_t available_bytes = 0;
    FRESULT result = FR_OK;
    if (!filesystem_capacity(&total_bytes, &available_bytes)) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Couldn't read SD free space"
        );
        path_free(backup_path);
        path_free(temporary_path);
        path_free(output_path);
        return false;
    }
    if (available_bytes < target_size) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Not enough free SD space (need %lu MB, have %llu MB)",
            (unsigned long)((target_size + (1024u * 1024u) - 1) / (1024u * 1024u)),
            (unsigned long long)(available_bytes / (1024u * 1024u))
        );
        (void)total_bytes;
        path_free(backup_path);
        path_free(temporary_path);
        path_free(output_path);
        return false;
    }

    FIL output;
    result = f_open(
        &output,
        strip_fs_prefix(path_get(temporary_path)),
        FA_WRITE | FA_CREATE_ALWAYS
    );
    uint8_t zero[4 * 1024] = { 0 };
    uint32_t allocated = 0;
    bool output_opened = result == FR_OK;
    bool allocation_ok = output_opened;
    while (allocation_ok && allocated < target_size) {
        uint32_t chunk = target_size - allocated < sizeof(zero)
            ? target_size - allocated
            : sizeof(zero);
        UINT written = 0;
        result = f_write(&output, zero, chunk, &written);
        if (result != FR_OK || written != chunk) allocation_ok = false;
        allocated += chunk;
        draw_preparing_patched_rom(allocated / (float)target_size);
    }
    if (allocation_ok) {
        result = f_close(&output);
        if (result != FR_OK) allocation_ok = false;
    } else if (output_opened) {
        (void)f_close(&output);
    }
    if (!allocation_ok) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Couldn't create patched ROM at 0x%08lX (FatFs %d)",
            (unsigned long)allocated,
            result
        );
        remove(path_get(temporary_path));
        path_free(backup_path);
        path_free(temporary_path);
        path_free(output_path);
        return false;
    }
    patched_rom_output_path = temporary_path;
    patched_rom_final_path = output_path;
    patched_rom_backup_path = backup_path;
    return true;
}

static void discard_patched_rom_output(void) {
    if (patched_rom_output_path) remove(path_get(patched_rom_output_path));
    path_free(patched_rom_output_path);
    patched_rom_output_path = NULL;
    path_free(patched_rom_backup_path);
    patched_rom_backup_path = NULL;
    path_free(patched_rom_final_path);
    patched_rom_final_path = NULL;
}

static bool save_patched_rom(menu_t *menu) {
    FIL output;
    FRESULT result = f_open(&output, strip_fs_prefix(path_get(patched_rom_output_path)), FA_WRITE);
    if (result != FR_OK) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Couldn't reopen patched ROM on SD (FatFs %d)",
            result
        );
        discard_patched_rom_output();
        return false;
    }

    uint8_t data[4 * 1024];
    uint32_t offset = 0;
    bool ok = true;
    while (offset < patched_rom_size) {
        uint32_t chunk = patched_rom_size - offset < sizeof(data)
            ? patched_rom_size - offset
            : sizeof(data);
        flashcart_err_t read_err = flashcart_read_rom(offset, data, chunk);
        if (read_err != FLASHCART_OK) {
            snprintf(
                patched_rom_export_error,
                sizeof(patched_rom_export_error),
                "Couldn't read patched ROM at 0x%08lX (error %d)",
                (unsigned long)offset,
                read_err
            );
            ok = false;
            break;
        }
        UINT written = 0;
        result = f_write(&output, data, chunk, &written);
        if (result != FR_OK || written != chunk) {
            snprintf(
                patched_rom_export_error,
                sizeof(patched_rom_export_error),
                "Couldn't write patched ROM at 0x%08lX (%u/%lu, FatFs %d)",
                (unsigned long)offset,
                (unsigned int)written,
                (unsigned long)chunk,
                result
            );
            ok = false;
            break;
        }
        offset += chunk;
        draw_saving_patched_rom(offset / (float)patched_rom_size);
    }
    result = f_close(&output);
    if (result != FR_OK) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Couldn't close patched ROM on SD (FatFs %d)",
            result
        );
        ok = false;
    }
    if (!ok) {
        discard_patched_rom_output();
        return false;
    }

    bool export_config = rom_info_needs_exported_config(&menu->load.rom_info);
    path_t *temporary_config_path = path_clone(patched_rom_output_path);
    path_t *final_config_path = path_clone(patched_rom_final_path);
    path_t *backup_config_path = path_clone(patched_rom_backup_path);
    path_ext_replace(temporary_config_path, "ini");
    path_ext_replace(final_config_path, "ini");
    path_ext_replace(backup_config_path, "bak.ini");
    remove(path_get(temporary_config_path));
    if (export_config &&
        rom_config_save_effective_patch_overrides(
            patched_rom_output_path,
            &menu->load.rom_info
        ) != ROM_OK) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Couldn't save patched ROM configuration"
        );
        remove(path_get(temporary_config_path));
        path_free(temporary_config_path);
        path_free(final_config_path);
        path_free(backup_config_path);
        discard_patched_rom_output();
        return false;
    }

    bool had_previous = file_exists(path_get(patched_rom_final_path));
    bool had_previous_config = file_exists(path_get(final_config_path));
    if (had_previous &&
        f_rename(
            strip_fs_prefix(path_get(patched_rom_final_path)),
            strip_fs_prefix(path_get(patched_rom_backup_path))
        ) != FR_OK) {
        snprintf(patched_rom_export_error, sizeof(patched_rom_export_error), "Couldn't replace previous patched ROM");
        discard_patched_rom_output();
        remove(path_get(temporary_config_path));
        path_free(temporary_config_path);
        path_free(final_config_path);
        path_free(backup_config_path);
        return false;
    }
    if (had_previous_config &&
        f_rename(
            strip_fs_prefix(path_get(final_config_path)),
            strip_fs_prefix(path_get(backup_config_path))
        ) != FR_OK) {
        if (had_previous) {
            (void)f_rename(
                strip_fs_prefix(path_get(patched_rom_backup_path)),
                strip_fs_prefix(path_get(patched_rom_final_path))
            );
        }
        snprintf(patched_rom_export_error, sizeof(patched_rom_export_error), "Couldn't replace previous ROM configuration");
        remove(path_get(temporary_config_path));
        path_free(temporary_config_path);
        path_free(final_config_path);
        path_free(backup_config_path);
        discard_patched_rom_output();
        return false;
    }
    if (f_rename(
            strip_fs_prefix(path_get(patched_rom_output_path)),
            strip_fs_prefix(path_get(patched_rom_final_path))
        ) != FR_OK) {
        if (had_previous) {
            (void)f_rename(
                strip_fs_prefix(path_get(patched_rom_backup_path)),
                strip_fs_prefix(path_get(patched_rom_final_path))
            );
        }
        if (had_previous_config) {
            (void)f_rename(
                strip_fs_prefix(path_get(backup_config_path)),
                strip_fs_prefix(path_get(final_config_path))
            );
        }
        remove(path_get(temporary_config_path));
        path_free(temporary_config_path);
        path_free(final_config_path);
        path_free(backup_config_path);
        snprintf(patched_rom_export_error, sizeof(patched_rom_export_error), "Couldn't finalize patched ROM copy");
        discard_patched_rom_output();
        return false;
    }
    if (export_config && f_rename(
            strip_fs_prefix(path_get(temporary_config_path)),
            strip_fs_prefix(path_get(final_config_path))
        ) != FR_OK) {
        snprintf(
            patched_rom_export_error,
            sizeof(patched_rom_export_error),
            "Couldn't finalize patched ROM configuration"
        );
        remove(path_get(patched_rom_final_path));
        if (had_previous) {
            (void)f_rename(
                strip_fs_prefix(path_get(patched_rom_backup_path)),
                strip_fs_prefix(path_get(patched_rom_final_path))
            );
        }
        if (had_previous_config) {
            (void)f_rename(
                strip_fs_prefix(path_get(backup_config_path)),
                strip_fs_prefix(path_get(final_config_path))
            );
        }
        remove(path_get(temporary_config_path));
        path_free(temporary_config_path);
        path_free(final_config_path);
        path_free(backup_config_path);
        discard_patched_rom_output();
        return false;
    }
    if (had_previous) remove(path_get(patched_rom_backup_path));
    if (had_previous_config && backup_config_path) remove(path_get(backup_config_path));
    path_free(temporary_config_path);
    path_free(final_config_path);
    path_free(backup_config_path);
    path_free(patched_rom_output_path);
    patched_rom_output_path = NULL;
    path_free(patched_rom_final_path);
    patched_rom_final_path = NULL;
    path_free(patched_rom_backup_path);
    patched_rom_backup_path = NULL;
    return ok;
}

static void apply_save_and_boot(menu_t *menu, void *arg) {
    (void)arg;
    save_after_patch = true;
    load_pending = true;
}

static char *convert_error_message(rom_patch_err_t err) {
    switch (err) {
        case ROM_PATCH_ERR_NO_FILE: return "Couldn't open patch file";
        case ROM_PATCH_ERR_INVALID: return "Patch file is invalid or malformed";
        case ROM_PATCH_ERR_MISMATCH: return "Patch does not match the selected ROM";
        case ROM_PATCH_ERR_UNSUPPORTED: return "Patch type or source ROM format is not supported";
        case ROM_PATCH_ERR_IO: return "Couldn't patch loaded ROM";
        case ROM_PATCH_ERR_TOO_LARGE: return "ROM is too large to patch";
        default: return "Unknown patch error";
    }
}

static void draw_saving_patched_rom(float progress) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Copying patched ROM to SD...");
        rdpq_detach_show();
    }
}

static void draw_progress(float progress) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Loading ROM...");
        rdpq_detach_show();
    }
}

static void draw_creating_save(float progress) {
    sound_poll();
    surface_t *display = display_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Creating initial save file...");
        rdpq_detach_show();
    }
}

static void draw_applying_patch(float progress) {
    sound_poll();
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Applying ROM patch...");
        rdpq_detach_show();
    }
}

static void draw_checking_patch(float progress) {
    surface_t *display = (progress >= 1.0f) ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, "Checking patch compatibility...");
        rdpq_detach_show();
    }
}

static void process(menu_t *menu) {
    if (ui_components_context_menu_process(menu, get_options_context_menu(menu))) return;
    if (show_expansion_pak_warning) {
        if (menu->actions.enter) {
            show_expansion_pak_warning = false;
            load_pending = true;
        } else if (menu->actions.back) {
            show_expansion_pak_warning = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }
    if (show_shadow_cpak_warning) {
        if (menu->actions.enter) {
            show_shadow_cpak_warning = false;
            launch_without_shadow_cpak = true;
            discard_patched_rom_output();
            load_pending = true;
        } else if (menu->actions.back) {
            show_shadow_cpak_warning = false;
            discard_patched_rom_output();
            launch_without_shadow_cpak = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (menu->actions.enter) {
        if (!menu->load.rom_patch_path) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "Select a patch from the browser first");
            return;
        }
        if (!menu->load.rom_patch_rom_selected) {
            menu->load.rom_patch_selecting_rom = true;
            menu->next_mode = MENU_MODE_BROWSER;
            return;
        }
        if (!menu->load.rom_path) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "Choose a ROM before applying this patch");
            return;
        }
        if (menu->load.rom_info.features.expansion_pak == EXPANSION_PAK_REQUIRED &&
            !is_memory_expanded()) {
            show_expansion_pak_warning = true;
            sound_play_effect(SFX_ERROR);
        } else {
            save_after_patch = false;
            load_pending = true;
        }
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        if (menu->load.rom_patch_rom_selected) {
            menu->load.rom_patch_rom_selected = false;
            menu->load.rom_patch_selecting_rom = true;
            menu->next_mode = MENU_MODE_BROWSER;
        } else {
            path_free(menu->load.rom_patch_path);
            menu->load.rom_patch_path = NULL;
            menu->load.rom_patch_selecting_rom = false;
            menu->next_mode = MENU_MODE_BROWSER;
        }
        discard_patched_rom_output();
    } else if (menu->actions.options) {
        ui_components_context_menu_show(get_options_context_menu(menu));
        sound_play_effect(SFX_SETTING);
    }
}

static void draw(menu_t *menu, surface_t *display) {
    rdpq_attach(display, NULL);
    ui_components_background_draw();

    if (load_pending) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
        ui_components_layout_draw();
        if (menu->load.rom_patch_rom_selected && menu->load.rom_path) {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_CENTER,
                VALIGN_TOP,
                "Apply ROM Patch?\n\n%s",
                path_last_get(menu->load.rom_patch_path)
            );
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT,
                VALIGN_TOP,
                "\n\n\n\n\n ROM: %s",
                path_last_get(menu->load.rom_path)
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT,
                VALIGN_TOP,
                "A: Apply and boot\nB: Choose another ROM"
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT,
                VALIGN_TOP,
                "R: Options"
            );
        } else {
            ui_components_main_text_draw(
                STL_DEFAULT,
                ALIGN_CENTER,
                VALIGN_TOP,
                "Choose an N64 ROM to patch\n\n%s",
                menu->load.rom_patch_path ? path_last_get(menu->load.rom_patch_path) : ""
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_LEFT,
                VALIGN_TOP,
                "A: Choose ROM\nB: Cancel"
            );
            ui_components_actions_bar_text_draw(
                STL_DEFAULT,
                ALIGN_RIGHT,
                VALIGN_TOP,
                "R: Options"
            );
        }
        if (show_expansion_pak_warning) {
            ui_components_messagebox_draw(
                "This ROM requires an Expansion Pak\n"
                "which was not detected.\n\n"
                "It may not run correctly without one.\n\n"
                "A: Continue anyway, B: Cancel\n"
            );
        }
        if (show_shadow_cpak_warning) {
            ui_components_messagebox_draw(
                "No Controller Pak was found in Controller 1.\n\n"
                "Shadow Controller Pak will be disabled for this launch.\n\n"
                "A: Launch without it, B: Cancel"
            );
        }
        ui_components_context_menu_draw(get_options_context_menu(menu));
    }

    rdpq_detach_show();
}

static void load(menu_t *menu) {
    sound_suspend_for_rom_load();
    rom_patch_err_t preflight_err = ROM_PATCH_OK;
    uint32_t preflight_target_size = 0;
    rom_patch_bps_validation_t bps_validation;
    rom_patch_ups_validation_t ups_validation;
    if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ips", NULL })) {
        preflight_err = rom_patch_preflight_ips(menu->load.rom_path, menu->load.rom_patch_path, draw_checking_patch, &preflight_target_size);
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "bps", NULL })) {
        preflight_err = rom_patch_preflight_bps(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_checking_patch,
            &bps_validation,
            &preflight_target_size
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ups", NULL })) {
        preflight_err = rom_patch_preflight_ups(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_checking_patch,
            &ups_validation,
            &preflight_target_size
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "aps", NULL })) {
        preflight_err = rom_patch_preflight_aps(menu->load.rom_path, menu->load.rom_patch_path, draw_checking_patch, &preflight_target_size);
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "xdelta", "vcdiff", NULL })) {
        preflight_err = rom_patch_preflight_xdelta(menu->load.rom_path, menu->load.rom_patch_path, draw_checking_patch, &preflight_target_size);
    }
    if (preflight_err != ROM_PATCH_OK) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        sound_resume_after_rom_load();
        menu_show_error(menu, convert_error_message(preflight_err));
        return;
    }

    if (save_after_patch &&
        (preflight_target_size == 0 ||
         !create_patched_rom_output(menu, preflight_target_size))) {
        sound_resume_after_rom_load();
        menu_show_error(
            menu,
            patched_rom_export_error[0]
                ? patched_rom_export_error
                : "Couldn't create patched ROM file on SD card"
        );
        return;
    }

    sound_invalidate_rom_sources();
    cart_load_err_t cart_err = cart_load_n64_rom(menu, draw_progress);
    if (cart_err != CART_LOAD_OK) {
        discard_patched_rom_output();
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, cart_load_convert_error_message(cart_err));
        return;
    }

    rom_patch_err_t patch_err;
    uint32_t target_size = 0;
    if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ips", NULL })) {
        patch_err = rom_patch_apply_ips(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &target_size
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "bps", NULL })) {
        patch_err = rom_patch_apply_bps(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &bps_validation,
            &target_size
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "ups", NULL })) {
        patch_err = rom_patch_apply_ups(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &ups_validation,
            &target_size
        );
    } else if (file_has_extensions(path_get(menu->load.rom_patch_path), (const char *[]){ "aps", NULL })) {
        patch_err = rom_patch_apply_aps(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &target_size
        );
    } else if (file_has_extensions(
            path_get(menu->load.rom_patch_path),
            (const char *[]){ "xdelta", "vcdiff", NULL }
        )) {
        patch_err = rom_patch_apply_xdelta(
            menu->load.rom_path,
            menu->load.rom_patch_path,
            draw_applying_patch,
            &target_size
        );
    } else {
        patch_err = ROM_PATCH_ERR_UNSUPPORTED;
    }

    if (patch_err != ROM_PATCH_OK) {
        discard_patched_rom_output();
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, convert_error_message(patch_err));
        return;
    }

    if (rom_info_refresh_from_flashcart(&menu->load.rom_info) != ROM_OK) {
        discard_patched_rom_output();
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, "Couldn't load patched ROM information");
        return;
    }
    if (rom_config_load_patch_overrides(
            menu->load.rom_patch_path,
            &menu->load.rom_info
        ) != ROM_OK) {
        discard_patched_rom_output();
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, "Couldn't load patch ROM overrides");
        return;
    }

    bool shadow_cpak_prepared = false;
    if (!launch_without_shadow_cpak &&
        menu->settings.shadow_cpak_enabled &&
        menu->load.rom_info.features.controller_pak) {
        shadow_cpak_err_t shadow_err = shadow_cpak_prepare(
            menu->storage_prefix,
            menu->load.rom_info.game_code,
            JOYPAD_PORT_1,
            draw_shadow_cpak_progress
        );
        if (shadow_err != SHADOW_CPAK_OK) {
            if (shadow_err == SHADOW_CPAK_ERR_NO_PAK) {
                sound_resume_after_rom_load();
                show_shadow_cpak_warning = true;
                sound_play_effect(SFX_ERROR);
                return;
            }
            discard_patched_rom_output();
            path_free(menu->load.rom_patch_path);
            menu->load.rom_patch_path = NULL;
            menu->load.rom_patch_rom_selected = false;
            menu->load.rom_patch_selecting_rom = false;
            if (shadow_cpak_recovery_pending(menu->storage_prefix)) {
                snprintf(
                    shadow_cpak_launch_error,
                    sizeof(shadow_cpak_launch_error),
                    "%s\n\nController Pak recovery is pending.\n"
                    "Insert the original Controller Pak and restart the menu.",
                    shadow_cpak_error_message(shadow_err)
                );
                menu_show_error(menu, shadow_cpak_launch_error);
            } else {
                menu_show_error(menu, shadow_cpak_error_message(shadow_err));
            }
            return;
        }
        shadow_cpak_prepared = true;
        menu->load.shadow_cpak_prepared = true;
    }

    cart_err = cart_load_n64_save(menu, draw_creating_save, menu->load.rom_patch_path);
    if (cart_err != CART_LOAD_OK) {
        if (shadow_cpak_prepared) {
            shadow_cpak_err_t cancel_err = shadow_cpak_cancel(
                menu->storage_prefix,
                draw_shadow_cpak_progress
            );
            if (cancel_err != SHADOW_CPAK_OK) {
                menu->load.shadow_cpak_prepared = false;
                snprintf(
                    shadow_cpak_launch_error,
                    sizeof(shadow_cpak_launch_error),
                    "%s\n\nController Pak recovery error:\n%s",
                    cart_load_convert_error_message(cart_err),
                    shadow_cpak_error_message(cancel_err)
                );
                menu_show_error(menu, shadow_cpak_launch_error);
                return;
            }
            menu->load.shadow_cpak_prepared = false;
        }
        discard_patched_rom_output();
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_rom_selected = false;
        menu->load.rom_patch_selecting_rom = false;
        menu_show_error(menu, cart_load_convert_error_message(cart_err));
        return;
    }

    bookkeeping_history_add(
        &menu->bookkeeping,
        menu->load.rom_patch_path,
        menu->load.rom_path,
        BOOKKEEPING_TYPE_PATCH
    );

    patched_rom_size = target_size;
    if (save_after_patch && !save_patched_rom(menu)) {
        if (shadow_cpak_prepared) {
            shadow_cpak_err_t cancel_err = shadow_cpak_cancel(
                menu->storage_prefix,
                draw_shadow_cpak_progress
            );
            if (cancel_err != SHADOW_CPAK_OK) {
                menu->load.shadow_cpak_prepared = false;
                snprintf(
                    shadow_cpak_launch_error,
                    sizeof(shadow_cpak_launch_error),
                    "%s\n\nController Pak recovery error:\n%s",
                    patched_rom_export_error,
                    shadow_cpak_error_message(cancel_err)
                );
                menu_show_error(menu, shadow_cpak_launch_error);
                return;
            }
            menu->load.shadow_cpak_prepared = false;
        }
        menu_show_error(menu, patched_rom_export_error);
        return;
    }
    finish_boot(menu);
}

static void finish_boot(menu_t *menu) {
    menu->next_mode = MENU_MODE_BOOT;
    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->detect_cic_seed = rom_info_get_cic_seed(&menu->load.rom_info, &menu->boot_params->cic_seed);
    switch (rom_info_get_tv_type(&menu->load.rom_info)) {
        case ROM_TV_TYPE_NTSC: menu->boot_params->tv_type = BOOT_TV_TYPE_NTSC; break;
        case ROM_TV_TYPE_PAL: menu->boot_params->tv_type = BOOT_TV_TYPE_PAL; break;
        case ROM_TV_TYPE_MPAL: menu->boot_params->tv_type = BOOT_TV_TYPE_MPAL; break;
        default: menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH; break;
    }
    menu->boot_params->cheat_list = NULL;
    menu->boot_params->clear_rdram = menu->load.rom_info.settings.clear_rdram_enabled;
    menu->load.rom_patch_selecting_rom = false;
    menu->load.rom_patch_rom_selected = false;
    path_free(menu->load.rom_patch_path);
    menu->load.rom_patch_path = NULL;
}

void view_load_rom_patch_init(menu_t *menu) {
    load_pending = false;
    save_after_patch = false;
    show_shadow_cpak_warning = false;
    launch_without_shadow_cpak = false;

    if (menu->load.load_history_id != -1 || menu->load.load_favorite_id != -1) {
        bookkeeping_item_t *item = NULL;
        int32_t selected = menu->load.load_history_id;
        if (selected >= 0 && selected < HISTORY_COUNT) {
            item = &menu->bookkeeping.history_items[selected];
        } else {
            selected = menu->load.load_favorite_id;
            if (selected >= 0 && selected < FAVORITES_COUNT) {
                item = &menu->bookkeeping.favorite_items[selected];
            }
        }
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;

        if (!item || item->bookkeeping_type != BOOKKEEPING_TYPE_PATCH ||
            !path_has_value(item->primary_path) || !path_has_value(item->secondary_path)) {
            menu_show_error(menu, "Invalid patched ROM history entry");
            return;
        }
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = path_clone(item->primary_path);
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
        menu->load.rom_path = path_clone(item->secondary_path);
        menu->load.rom_patch_selecting_rom = false;
        menu->load.rom_patch_rom_selected = true;
    }

    if (!menu->load.rom_patch_path) {
        menu_show_error(menu, "Select a patch from the browser first");
        return;
    }

    if (menu->load.rom_patch_rom_selected && menu->load.rom_path) {
        rom_info_free_meta(&menu->load.rom_info);
        if (rom_config_load(menu->load.rom_path, &menu->load.rom_info) != ROM_OK) {
            menu->load.rom_patch_rom_selected = false;
            menu->load.rom_patch_selecting_rom = true;
            menu_show_error(menu, "Couldn't load selected ROM information");
            return;
        }
        inherited_cic_override = menu->load.rom_info.boot_override.cic;
        inherited_cic_type = menu->load.rom_info.boot_override.cic_type;
        inherited_save_override = menu->load.rom_info.boot_override.save;
        inherited_save_type = menu->load.rom_info.boot_override.save_type;
        inherited_tv_override = menu->load.rom_info.boot_override.tv;
        inherited_tv_type = menu->load.rom_info.boot_override.tv_type;
    }
    rom_config_load_patch_overrides(menu->load.rom_patch_path, &menu->load.rom_info);
    ui_components_context_menu_init(&set_cic_type_context_menu);
    ui_components_context_menu_init(&set_save_type_context_menu);
    ui_components_context_menu_init(&set_tv_type_context_menu);
    ui_components_context_menu_init(&set_clear_rdram_context_menu);
    ui_components_context_menu_init(&patch_options_context_menu);
    ui_components_context_menu_init(&rom_patch_options_context_menu);
}

void view_load_rom_patch_display(menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);

    if (load_pending) {
        load_pending = false;
        load(menu);
    }

}
