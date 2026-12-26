#include <stdbool.h>
#include <stdlib.h>
#include "../sound.h"
#include "../settings.h"
#include "../menu_display.h"
#include "views.h"
#include "../ui_components/constants.h"
#include "../ui_components/ui_margins.h"

#ifdef BETA_SETTINGS
#define SETTINGS_TAB_COUNT 5
#else
#define SETTINGS_TAB_COUNT 4
#endif
#define SETTINGS_MAX_ROWS 10
#define MARGIN_PRESET_COUNT 7
#define SETTINGS_ENTRY_NAME_LENGTH 256

static bool show_message_reset_settings = false;
static bool show_setting_change_confirmation;
static bool show_setting_help;
static bool pending_pal60_enable;
static bool pending_default_directory_reset;
static int selected_settings_tab;
static int selected_settings_rows[SETTINGS_TAB_COUNT];
static component_context_menu_t *settings_choices_menu;
static const int margin_presets[MARGIN_PRESET_COUNT] = { 16, 24, 32, 40, 48, 56, 64 };

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_loading_progress_bar_enabled_type (menu_t *menu, void *arg) {
    menu->settings.loading_progress_bar_enabled = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}
#endif

static void set_protected_entries_type (menu_t *menu, void *arg) {
    menu->settings.show_protected_entries = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);

    menu->browser.reload = true;
}

static void set_use_saves_folder_type (menu_t *menu, void *arg) {
    menu->settings.use_saves_folder = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}

static void set_show_saves_folder_type (menu_t *menu, void *arg) {
    menu->settings.show_saves_folder = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);

    menu->browser.reload = true;
}

static void set_show_save_files_type (menu_t *menu, void *arg) {
    menu->settings.show_save_files = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);

    menu->browser.reload = true;
}

static void set_show_cheat_files_type (menu_t *menu, void *arg) {
    menu->settings.show_cheat_files = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);

    menu->browser.reload = true;
}
    
static void set_soundfx_enabled_type (menu_t *menu, void *arg) {
    menu->settings.soundfx_enabled = (bool)(uintptr_t)(arg);
    sound_use_sfx(menu->settings.soundfx_enabled);
    settings_save(&menu->settings);
}

static void set_bgm_enabled_type (menu_t *menu, void *arg) {
    menu->settings.bgm_enabled = (bool)(uintptr_t)(arg);
    sound_use_bgm(menu->settings.bgm_enabled);
    settings_save(&menu->settings);
}

static void set_bgm_track_type (menu_t *menu, void *arg) {
    menu->settings.bgm_track = (bgm_track_t)(uintptr_t)(arg);
    sound_set_bgm_track(menu->settings.bgm_track);
    settings_save(&menu->settings);
}

static void request_pal60_enable (menu_t *menu, void *arg) {
    (void)arg;
    if (!menu->settings.pal60_enabled) {
        pending_pal60_enable = true;
        show_setting_change_confirmation = true;
    }
}

static void set_force_progressive_scan_type (menu_t *menu, void *arg) {
    bool enabled = (bool)(uintptr_t)(arg);

    if (menu->settings.force_progressive_scan == enabled) {
        return;
    }

    menu->settings.force_progressive_scan = enabled;
    settings_save(&menu->settings);
    menu_display_schedule_reinit(menu);
}

static void apply_overscan_margins (menu_t *menu) {
    ui_margins_apply(
        menu->settings.overscan_margin_left,
        menu->settings.overscan_margin_right,
        menu->settings.overscan_margin_top,
        menu->settings.overscan_margin_bottom
    );
    settings_save(&menu->settings);
}

static int margin_preset_selection (int value) {
    int best = 0;
    int best_diff = abs(margin_presets[0] - value);

    for (int i = 1; i < MARGIN_PRESET_COUNT; i++) {
        int diff = abs(margin_presets[i] - value);
        if (diff < best_diff) {
            best = i;
            best_diff = diff;
        }
    }

    return best;
}

static void set_overscan_margin_left (menu_t *menu, void *arg) {
    menu->settings.overscan_margin_left = (int)(uintptr_t)(arg);
    apply_overscan_margins(menu);
}

static void set_overscan_margin_right (menu_t *menu, void *arg) {
    menu->settings.overscan_margin_right = (int)(uintptr_t)(arg);
    apply_overscan_margins(menu);
}

static void set_overscan_margin_top (menu_t *menu, void *arg) {
    menu->settings.overscan_margin_top = (int)(uintptr_t)(arg);
    apply_overscan_margins(menu);
}

static void set_overscan_margin_bottom (menu_t *menu, void *arg) {
    menu->settings.overscan_margin_bottom = (int)(uintptr_t)(arg);
    apply_overscan_margins(menu);
}

static void set_pal60_type (menu_t *menu, void *arg) {
    bool pal60_try_enable = (bool)(uintptr_t)(arg);
    tv_type_t tv_type = get_tv_type();
    if (pal60_try_enable && (tv_type == TV_PAL)) {
        vi_set_timing_preset(&VI_TIMING_PAL60);
    }
    else if (!pal60_try_enable && (tv_type == TV_PAL)){
        //disable it without needing to reboot the console.
        // Set VI timing so it will use 50Hz signal.
        vi_set_timing_preset(&VI_TIMING_PAL);
        
    }
    else {
        //not PAL, cannot enable PAL60
        pal60_try_enable = false;
    }
    
    menu->settings.pal60_enabled = pal60_try_enable;
    settings_save(&menu->settings);
}

static void set_wrap_file_list_scrolling_type (menu_t *menu, void *arg) {
    menu->settings.wrap_file_list_scrolling = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}

static void set_show_full_rom_descriptions_type (menu_t *menu, void *arg) {
    menu->settings.show_full_rom_descriptions = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}

static void set_shadow_cpak_enabled_type(menu_t *menu, void *arg) {
    menu->settings.shadow_cpak_enabled = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}

#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_use_rom_fast_reboot_enabled_type (menu_t *menu, void *arg) {
    menu->settings.rom_fast_reboot_enabled = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}
#endif

#ifdef BETA_SETTINGS
static void set_show_browser_file_extensions_type(menu_t *menu, void *arg) {
    menu->settings.show_browser_file_extensions = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
    menu->browser.reload = true;
}

static void set_show_browser_rom_tags_type (menu_t *menu, void *arg) {
    menu->settings.show_browser_rom_tags = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}

static void set_rumble_enabled_type (menu_t *menu, void *arg) {
    menu->settings.rumble_enabled = (bool)(uintptr_t)(arg);
    settings_save(&menu->settings);
}

// static void set_use_default_settings (menu_t *menu, void *arg) {
//     // FIXME: add implementation
//     menu->browser.reload = true;
// }
#endif

static void remove_background_image (menu_t *menu, void *arg) {
    (void)arg;
    (void)menu;
    ui_components_background_clear();
}

static void request_reset_settings(menu_t *menu, void *arg) {
    (void)menu;
    (void)arg;
    show_message_reset_settings = true;
}

static void request_remove_background(menu_t *menu, void *arg) {
    (void)menu;
    (void)arg;
    pending_pal60_enable = false;
    show_setting_change_confirmation = true;
}

static void request_default_directory_reset(menu_t *menu, void *arg) {
    (void)menu;
    (void)arg;
    pending_default_directory_reset = true;
    show_setting_change_confirmation = true;
}

static component_context_menu_t options_context_menu = { .list = {
    { .text = "Reset Settings", .action = request_reset_settings },
    { .text = "Remove Background", .action = request_remove_background },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static int get_loading_progress_bar_enabled_current_selection (menu_t *menu) {
    return menu->settings.loading_progress_bar_enabled ? 0 : 1;
}

static component_context_menu_t set_loading_progress_bar_enabled_context_menu = {
    .get_default_selection = get_loading_progress_bar_enabled_current_selection,
    .list = {
        {.text = "On", .action = set_loading_progress_bar_enabled_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_loading_progress_bar_enabled_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};
#endif

static int get_protected_entries_current_selection (menu_t *menu) {
    return menu->settings.show_protected_entries ? 0 : 1;
}

static component_context_menu_t set_protected_entries_type_context_menu = {
    .get_default_selection = get_protected_entries_current_selection,
    .list = {
        {.text = "On", .action = set_protected_entries_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_protected_entries_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_soundfx_enabled_current_selection (menu_t *menu) {
    return menu->settings.soundfx_enabled ? 0 : 1;
}

static component_context_menu_t set_soundfx_enabled_type_context_menu = {
    .get_default_selection = get_soundfx_enabled_current_selection,
    .list = {
        {.text = "On", .action = set_soundfx_enabled_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_soundfx_enabled_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_bgm_enabled_current_selection (menu_t *menu) {
    return menu->settings.bgm_enabled ? 0 : 1;
}

static component_context_menu_t set_bgm_enabled_type_context_menu = {
    .get_default_selection = get_bgm_enabled_current_selection,
    .list = {
        {.text = "On", .action = set_bgm_enabled_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_bgm_enabled_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_bgm_track_current_selection (menu_t *menu) {
    return menu->settings.bgm_track;
}

static component_context_menu_t set_bgm_track_type_context_menu = {
    .get_default_selection = get_bgm_track_current_selection,
    .list = {
        {.text = "Flying Dreams", .action = set_bgm_track_type, .arg = (void *)(uintptr_t)(BGM_TRACK_FLYING_DREAMS) },
        {.text = "Warm Waves", .action = set_bgm_track_type, .arg = (void *)(uintptr_t)(BGM_TRACK_WARM_WAVES) },
        {.text = "Blue Horizon", .action = set_bgm_track_type, .arg = (void *)(uintptr_t)(BGM_TRACK_BLUE_HORIZON) },
        {.text = "White Stones", .action = set_bgm_track_type, .arg = (void *)(uintptr_t)(BGM_TRACK_WHITE_STONES) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_use_saves_folder_current_selection (menu_t *menu) {
    return menu->settings.use_saves_folder ? 0 : 1;
}

static component_context_menu_t set_use_saves_folder_type_context_menu = {
    .get_default_selection = get_use_saves_folder_current_selection,
    .list = {
        {.text = "On", .action = set_use_saves_folder_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_use_saves_folder_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_show_saves_folder_current_selection (menu_t *menu) {
    return menu->settings.show_saves_folder ? 0 : 1;
}

static component_context_menu_t set_show_saves_folder_type_context_menu = {
    .get_default_selection = get_show_saves_folder_current_selection,
    .list = {
        {.text = "On", .action = set_show_saves_folder_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_show_saves_folder_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_show_save_files_current_selection (menu_t *menu) {
    return menu->settings.show_save_files ? 0 : 1;
}

static component_context_menu_t set_show_save_files_type_context_menu = {
    .get_default_selection = get_show_save_files_current_selection,
    .list = {
        {.text = "On", .action = set_show_save_files_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_show_save_files_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_show_cheat_files_current_selection (menu_t *menu) {
    return menu->settings.show_cheat_files ? 0 : 1;
}

static component_context_menu_t set_show_cheat_files_type_context_menu = {
    .get_default_selection = get_show_cheat_files_current_selection,
    .list = {
        {.text = "On", .action = set_show_cheat_files_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_show_cheat_files_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_force_progressive_scan_current_selection (menu_t *menu) {
    return menu->settings.force_progressive_scan ? 0 : 1;
}

static component_context_menu_t set_force_progressive_scan_context_menu = {
    .get_default_selection = get_force_progressive_scan_current_selection,
    .list = {
        {.text = "On", .action = set_force_progressive_scan_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_force_progressive_scan_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_overscan_margin_left_selection (menu_t *menu) {
    return margin_preset_selection(menu->settings.overscan_margin_left);
}

static component_context_menu_t set_overscan_margin_left_context_menu = {
    .get_default_selection = get_overscan_margin_left_selection,
    .list = {
        { .text = "16", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(16) },
        { .text = "24", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(24) },
        { .text = "32 (default)", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(32) },
        { .text = "40", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(40) },
        { .text = "48", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(48) },
        { .text = "56", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(56) },
        { .text = "64", .action = set_overscan_margin_left, .arg = (void *)(uintptr_t)(64) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_overscan_margin_right_selection (menu_t *menu) {
    return margin_preset_selection(menu->settings.overscan_margin_right);
}

static component_context_menu_t set_overscan_margin_right_context_menu = {
    .get_default_selection = get_overscan_margin_right_selection,
    .list = {
        { .text = "16", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(16) },
        { .text = "24", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(24) },
        { .text = "32 (default)", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(32) },
        { .text = "40", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(40) },
        { .text = "48", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(48) },
        { .text = "56", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(56) },
        { .text = "64", .action = set_overscan_margin_right, .arg = (void *)(uintptr_t)(64) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_overscan_margin_top_selection (menu_t *menu) {
    return margin_preset_selection(menu->settings.overscan_margin_top);
}

static component_context_menu_t set_overscan_margin_top_context_menu = {
    .get_default_selection = get_overscan_margin_top_selection,
    .list = {
        { .text = "16", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(16) },
        { .text = "24 (default)", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(24) },
        { .text = "32", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(32) },
        { .text = "40", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(40) },
        { .text = "48", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(48) },
        { .text = "56", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(56) },
        { .text = "64", .action = set_overscan_margin_top, .arg = (void *)(uintptr_t)(64) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_overscan_margin_bottom_selection (menu_t *menu) {
    return margin_preset_selection(menu->settings.overscan_margin_bottom);
}

static component_context_menu_t set_overscan_margin_bottom_context_menu = {
    .get_default_selection = get_overscan_margin_bottom_selection,
    .list = {
        { .text = "16", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(16) },
        { .text = "24 (default)", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(24) },
        { .text = "32", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(32) },
        { .text = "40", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(40) },
        { .text = "48", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(48) },
        { .text = "56", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(56) },
        { .text = "64", .action = set_overscan_margin_bottom, .arg = (void *)(uintptr_t)(64) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_pal60_current_selection (menu_t *menu) {
    return menu->settings.pal60_enabled ? 0 : 1;
}

static component_context_menu_t set_pal60_type_context_menu = {
    .get_default_selection = get_pal60_current_selection,
    .list = {
        {.text = "On", .action = request_pal60_enable },
        {.text = "Off", .action = set_pal60_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_wrap_file_list_scrolling_current_selection (menu_t *menu) {
    return menu->settings.wrap_file_list_scrolling ? 0 : 1;
}

static component_context_menu_t set_wrap_file_list_scrolling_context_menu = {
    .get_default_selection = get_wrap_file_list_scrolling_current_selection,
    .list = {
        {.text = "On", .action = set_wrap_file_list_scrolling_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_wrap_file_list_scrolling_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_show_full_rom_descriptions_current_selection (menu_t *menu) {
    return menu->settings.show_full_rom_descriptions ? 0 : 1;
}

static component_context_menu_t set_show_full_rom_descriptions_context_menu = {
    .get_default_selection = get_show_full_rom_descriptions_current_selection,
    .list = {
        {.text = "On", .action = set_show_full_rom_descriptions_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_show_full_rom_descriptions_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_shadow_cpak_enabled_current_selection(menu_t *menu) {
    return menu->settings.shadow_cpak_enabled ? 0 : 1;
}

static component_context_menu_t set_shadow_cpak_enabled_context_menu = {
    .get_default_selection = get_shadow_cpak_enabled_current_selection,
    .list = {
        {.text = "On", .action = set_shadow_cpak_enabled_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_shadow_cpak_enabled_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
static int get_use_rom_fast_reboot_current_selection (menu_t *menu) {
    return menu->settings.rom_fast_reboot_enabled ? 0 : 1;
}

static component_context_menu_t set_use_rom_fast_reboot_context_menu = {
    .get_default_selection = get_use_rom_fast_reboot_current_selection,
    .list = {
        {.text = "On", .action = set_use_rom_fast_reboot_enabled_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_use_rom_fast_reboot_enabled_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};
#endif

#ifdef BETA_SETTINGS
static int get_show_browser_file_extensions_current_selection (menu_t *menu) {
    return menu->settings.show_browser_file_extensions ? 0 : 1;
}

static component_context_menu_t set_show_browser_file_extensions_context_menu = {
    .get_default_selection = get_show_browser_file_extensions_current_selection,
    .list = {
        { .text = "On", .action = set_show_browser_file_extensions_type, .arg = (void *)(uintptr_t)(true) },
        { .text = "Off", .action = set_show_browser_file_extensions_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_show_browser_rom_tags_current_selection (menu_t *menu) {
    return menu->settings.show_browser_rom_tags ? 0 : 1;
}

static component_context_menu_t set_show_browser_rom_tags_context_menu = {
    .get_default_selection = get_show_browser_rom_tags_current_selection,
    .list = {
        {.text = "On", .action = set_show_browser_rom_tags_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_show_browser_rom_tags_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static int get_rumble_enabled_current_selection (menu_t *menu) {
    return menu->settings.rumble_enabled ? 0 : 1;
}

static component_context_menu_t set_rumble_enabled_type_context_menu = {
    .get_default_selection = get_rumble_enabled_current_selection,
    .list = {
        {.text = "On", .action = set_rumble_enabled_type, .arg = (void *)(uintptr_t)(true) },
        {.text = "Off", .action = set_rumble_enabled_type, .arg = (void *)(uintptr_t)(false) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};
#endif

typedef struct {
    const char *label;
    component_context_menu_t *choices;
    const char *(*get_value)(menu_t *menu);
    void (*action)(menu_t *menu, void *arg);
    const char *description;
} settings_row_t;

typedef struct {
    const settings_row_t *rows;
    int row_count;
} settings_tab_t;

#define SETTINGS_ROW_COUNT(rows) (sizeof(rows) / sizeof((rows)[0]))

static const char *get_default_directory_value(menu_t *menu) {
    return menu->settings.default_directory;
}

static char overscan_margin_left_value[8];
static char overscan_margin_right_value[8];
static char overscan_margin_top_value[8];
static char overscan_margin_bottom_value[8];

static const char *get_overscan_margin_left_value(menu_t *menu) {
    snprintf(overscan_margin_left_value, sizeof(overscan_margin_left_value), "%d", menu->settings.overscan_margin_left);
    return overscan_margin_left_value;
}

static const char *get_overscan_margin_right_value(menu_t *menu) {
    snprintf(overscan_margin_right_value, sizeof(overscan_margin_right_value), "%d", menu->settings.overscan_margin_right);
    return overscan_margin_right_value;
}

static const char *get_overscan_margin_top_value(menu_t *menu) {
    snprintf(overscan_margin_top_value, sizeof(overscan_margin_top_value), "%d", menu->settings.overscan_margin_top);
    return overscan_margin_top_value;
}

static const char *get_overscan_margin_bottom_value(menu_t *menu) {
    snprintf(overscan_margin_bottom_value, sizeof(overscan_margin_bottom_value), "%d", menu->settings.overscan_margin_bottom);
    return overscan_margin_bottom_value;
}

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static const char *get_rom_autoload_value(menu_t *menu) {
    return menu->settings.rom_autoload_enabled ? "On" : "Off";
}
#endif

static const settings_row_t general_settings[] = {
    { "Default Directory", NULL, get_default_directory_value, request_default_directory_reset,
      "Set this from a folder in the browser using R and \"Set current directory as default\".\n"
      "Press A here to reset it to / immediately." },
    { "Use Saves Folder", &set_use_saves_folder_type_context_menu, NULL, NULL,
      "Store game saves in a Saves subfolder beside each ROM." },
    { "Wrap File List", &set_wrap_file_list_scrolling_context_menu, NULL, NULL,
      "Continue from the last file to the first, and vice versa." },
    { "Show Full ROM Descriptions", &set_show_full_rom_descriptions_context_menu, NULL, NULL,
      "Allow opening a ROM's full metadata description when available." },
    { "Shadow Controller Pak", &set_shadow_cpak_enabled_context_menu, NULL, NULL,
      "Backs up and restores the physical Controller Pak through an SD image." },
};

static const settings_row_t browser_settings[] = {
    { "Show Hidden Files", &set_protected_entries_type_context_menu, NULL, NULL,
      "Show files and folders normally filtered as hidden or protected." },
    { "Show Saves Folder", &set_show_saves_folder_type_context_menu, NULL, NULL,
      "Show the automatic Saves folders in the file browser." },
    { "Show Save Files", &set_show_save_files_type_context_menu, NULL, NULL,
      "Show flashcart save files in the file browser." },
    { "Show Cheat Files", &set_show_cheat_files_type_context_menu, NULL, NULL,
      "Show supported cheat files in the file browser." },
};

static const settings_row_t audio_settings[] = {
    { "Sound Effects", &set_soundfx_enabled_type_context_menu, NULL, NULL,
      "Play sounds for menu navigation and actions." },
    { "Background Music", &set_bgm_enabled_type_context_menu, NULL, NULL,
      "Play the selected background music while browsing the menu." },
    { "Background Music Track", &set_bgm_track_type_context_menu, NULL, NULL,
      "Choose which built-in track plays as background music." },
};

#ifdef BETA_SETTINGS
static const settings_row_t beta_settings[] = {
    { "Show ROM Extensions", &set_show_browser_file_extensions_context_menu, NULL, NULL,
      "Show each ROM filename extension in the browser." },
    { "Show ROM Tags", &set_show_browser_rom_tags_context_menu, NULL, NULL,
      "Show ROM region and other detected tags in the browser." },
    { "Rumble Feedback", &set_rumble_enabled_type_context_menu, NULL, NULL,
      "Use a connected Rumble Pak for menu feedback." },
};
#endif

static const settings_row_t system_settings[] = {
    { "PAL60 Mode", &set_pal60_type_context_menu, NULL, NULL,
      "Changes PAL menu output from 50 Hz to 60 Hz. Unsupported TVs or video mods may show no picture." },
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    { "Autoload ROM", NULL, get_rom_autoload_value, NULL,
      "Starts the configured ROM automatically at power-on unless Start is held." },
    { "ROM Loading Bar", &set_loading_progress_bar_enabled_context_menu, NULL, NULL,
      "Show progress while copying a ROM into flashcart memory." },
#else
    { "Fast Reboot ROM", &set_use_rom_fast_reboot_context_menu, NULL, NULL,
      "On supported flashcarts, return to the last ROM when the N64 reset button is pressed." },
#endif
    { "240p Video", &set_force_progressive_scan_context_menu, NULL, NULL,
      "Output progressive 240p instead of interlaced 480i. Useful on CRTs to avoid interlacing jitter, and on scalers that handle 240p better than 480i." },
    { "CRT Margin Left", &set_overscan_margin_left_context_menu, get_overscan_margin_left_value, NULL,
      "Safe-area margin on the left edge. Increasing left and right margins narrows the menu." },
    { "CRT Margin Right", &set_overscan_margin_right_context_menu, get_overscan_margin_right_value, NULL,
      "Safe-area margin on the right edge. Increasing left and right margins narrows the menu." },
    { "CRT Margin Top", &set_overscan_margin_top_context_menu, get_overscan_margin_top_value, NULL,
      "Safe-area margin on the top edge of the menu." },
    { "CRT Margin Bottom", &set_overscan_margin_bottom_context_menu, get_overscan_margin_bottom_value, NULL,
      "Safe-area margin on the bottom edge of the menu." },
};

static const char *settings_tab_labels[SETTINGS_TAB_COUNT] = {
    "General",
    "Browser",
    "Audio",
    "System",
#ifdef BETA_SETTINGS
    "Beta",
#endif
};

static const settings_tab_t settings_tabs[SETTINGS_TAB_COUNT] = {
    { general_settings, SETTINGS_ROW_COUNT(general_settings) },
    { browser_settings, SETTINGS_ROW_COUNT(browser_settings) },
    { audio_settings, SETTINGS_ROW_COUNT(audio_settings) },
    { system_settings, SETTINGS_ROW_COUNT(system_settings) },
#ifdef BETA_SETTINGS
    { beta_settings, SETTINGS_ROW_COUNT(beta_settings) },
#endif
};

static entry_t settings_entries[SETTINGS_MAX_ROWS];
static char settings_entry_names[SETTINGS_MAX_ROWS][SETTINGS_ENTRY_NAME_LENGTH];

static const char *setting_row_value(menu_t *menu, const settings_row_t *row) {
    if (row->choices == &set_pal60_type_context_menu && get_tv_type() != TV_PAL) {
        return "Unavailable";
    }

    if (row->get_value) {
        return row->get_value(menu);
    }

    if (row->choices) {
        int selected = row->choices->get_default_selection(menu);
        return row->choices->list[selected].text;
    }

    return row->action ? "Apply" : "";
}

static void populate_settings_list(menu_t *menu, const settings_tab_t *tab) {
    int row_count = tab->row_count;
    if (row_count > SETTINGS_MAX_ROWS) {
        row_count = SETTINGS_MAX_ROWS;
    }
    for (int i = 0; i < row_count; i++) {
        const settings_row_t *row = &tab->rows[i];
        snprintf(
            settings_entry_names[i],
            sizeof(settings_entry_names[i]),
            "%-28s  %s",
            row->label,
            setting_row_value(menu, row)
        );
        settings_entries[i] = (entry_t) {
            .name = settings_entry_names[i],
            .type = (
                (row->choices || row->action) &&
                !(row->choices == &set_pal60_type_context_menu && get_tv_type() != TV_PAL)
            ) ? ENTRY_TYPE_ROM : ENTRY_TYPE_OTHER,
            .size = 0,
            .index = i,
        };
    }
}


static void process (menu_t *menu) {
    if (show_message_reset_settings) {
        if (menu->actions.enter) {
            settings_reset_to_defaults();
            menu_show_error(menu, "Reboot N64 to take effect!");
            show_message_reset_settings = false;
            sound_play_effect(SFX_ENTER);
        } else if (menu->actions.back) {
            show_message_reset_settings = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (show_setting_change_confirmation) {
        if (menu->actions.enter) {
            if (pending_pal60_enable) {
                set_pal60_type(menu, (void *)(uintptr_t)(true));
            } else if (pending_default_directory_reset) {
                free(menu->settings.default_directory);
                menu->settings.default_directory = strdup("/");
                settings_save(&menu->settings);
                path_free(menu->browser.directory);
                menu->browser.directory = path_init(menu->storage_prefix, "/");
                menu->browser.reload = false;
                menu->browser.valid = false;
            } else {
                remove_background_image(menu, NULL);
            }
            pending_pal60_enable = false;
            pending_default_directory_reset = false;
            show_setting_change_confirmation = false;
            sound_play_effect(SFX_ENTER);
        } else if (menu->actions.back) {
            pending_pal60_enable = false;
            pending_default_directory_reset = false;
            show_setting_change_confirmation = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (show_setting_help) {
        if (menu->actions.lz_context) {
            show_setting_help = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (settings_choices_menu) {
        ui_components_context_menu_process(menu, settings_choices_menu);
        if (menu->actions.enter || menu->actions.back) {
            settings_choices_menu = NULL;
        }
        return;
    }

    if (ui_components_context_menu_process(menu, &options_context_menu)) {
        return;
    }

    const settings_tab_t *tab = &settings_tabs[selected_settings_tab];

    if (menu->actions.go_left) {
        selected_settings_tab = (selected_settings_tab + SETTINGS_TAB_COUNT - 1) % SETTINGS_TAB_COUNT;
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_right) {
        selected_settings_tab = (selected_settings_tab + 1) % SETTINGS_TAB_COUNT;
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_up && tab->row_count > 0) {
        if (menu->settings.wrap_file_list_scrolling) {
            selected_settings_rows[selected_settings_tab] =
                (selected_settings_rows[selected_settings_tab] + tab->row_count - 1) % tab->row_count;
        } else if (selected_settings_rows[selected_settings_tab] > 0) {
            selected_settings_rows[selected_settings_tab]--;
        }
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_down && tab->row_count > 0) {
        if (menu->settings.wrap_file_list_scrolling) {
            selected_settings_rows[selected_settings_tab] =
                (selected_settings_rows[selected_settings_tab] + 1) % tab->row_count;
        } else if (selected_settings_rows[selected_settings_tab] < tab->row_count - 1) {
            selected_settings_rows[selected_settings_tab]++;
        }
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.enter && tab->row_count > 0) {
        int selected_row = selected_settings_rows[selected_settings_tab];
        const settings_row_t *row = &tab->rows[selected_row];
        if (row->choices) {
            if (row->choices == &set_pal60_type_context_menu && get_tv_type() != TV_PAL) {
                return;
            }
            settings_choices_menu = row->choices;
            ui_components_context_menu_init(settings_choices_menu);
            ui_components_context_menu_show(settings_choices_menu);
            settings_choices_menu->row_selected = settings_choices_menu->get_default_selection(menu);
            sound_play_effect(SFX_SETTING);
        } else if (row->action) {
            row->action(menu, NULL);
            sound_play_effect(SFX_SETTING);
        }
    } else if (menu->actions.back) {
        menu->next_mode = MENU_MODE_BROWSER;
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.options) {
        sound_play_effect(SFX_SETTING);
        ui_components_context_menu_show(&options_context_menu);
    } else if (menu->actions.lz_context) {
        const settings_row_t *row = &tab->rows[selected_settings_rows[selected_settings_tab]];
        if (row->description) {
            show_setting_help = true;
            sound_play_effect(SFX_SETTING);
        }
    }
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    const settings_tab_t *tab = &settings_tabs[selected_settings_tab];
    populate_settings_list(menu, tab);

    ui_components_tabs_draw(
        settings_tab_labels,
        SETTINGS_TAB_COUNT,
        selected_settings_tab,
        (VISIBLE_AREA_X1 - VISIBLE_AREA_X0) / (float)SETTINGS_TAB_COUNT
    );
    ui_components_layout_draw_tabbed();
    /* LIST_ENTRIES is sized for a tabbed list with no extra column header. */
    int visible_rows = LIST_ENTRIES > 1 ? LIST_ENTRIES - 1 : 1;
    if (visible_rows > SETTINGS_MAX_ROWS) {
        visible_rows = SETTINGS_MAX_ROWS;
    }
    ui_components_file_list_draw(
        settings_entries,
        tab->row_count,
        selected_settings_rows[selected_settings_tab],
        visible_rows,
        false,
        "Setting                       Value",
        NULL
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "A: Change\n"
        "B: Exit"
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "R: Options\n"
        "^%02XL|Z: Help^00",
        tab->rows[selected_settings_rows[selected_settings_tab]].description
            ? STL_DEFAULT
            : STL_GRAY
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "◀ Tabs ▶ | ▼/▲: Settings"
    );

    if (settings_choices_menu) {
        ui_components_context_menu_draw(settings_choices_menu);
    } else {
        ui_components_context_menu_draw(&options_context_menu);
    }

    if (show_message_reset_settings) {
        ui_components_messagebox_draw(
            "Reset settings?\n\n"
            "A: Yes, B: Back"
        );
    } else if (show_setting_change_confirmation) {
        if (pending_pal60_enable) {
            ui_components_messagebox_draw(
                "Enable PAL60?\n\n"
                "Video may be lost if the TV does not support 60 Hz PAL.\n"
                "Edit menu/config.ini to recover.\n\n"
                "A: Yes        B: No"
            );
        } else if (pending_default_directory_reset) {
            ui_components_messagebox_draw(
                "Reset the default directory to /?\n\n"
                "A: Yes        B: No"
            );
        } else {
            ui_components_messagebox_draw(
                "Remove the background image?\n\n"
                "A: Yes        B: No"
            );
        }
    } else if (show_setting_help) {
        const settings_row_t *row = &tab->rows[selected_settings_rows[selected_settings_tab]];
        ui_components_messagebox_draw(
            "%s\n\n"
            "%s\n\n"
            "L|Z: Close",
            row->label,
            row->description
        );
    }

    rdpq_detach_show();
}


void view_settings_init (menu_t *menu) {
    (void)menu;
    show_message_reset_settings = false;
    show_setting_change_confirmation = false;
    show_setting_help = false;
    pending_pal60_enable = false;
    pending_default_directory_reset = false;
    settings_choices_menu = NULL;
    selected_settings_tab = 0;
    for (int i = 0; i < SETTINGS_TAB_COUNT; i++) {
        selected_settings_rows[i] = 0;
    }
    ui_components_context_menu_init(&options_context_menu);
}

void view_settings_display (menu_t *menu, surface_t *display) {
    process(menu);
    
    draw(menu, display);
}
