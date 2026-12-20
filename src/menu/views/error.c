#include "views.h"
#include "../sound.h"
#include "../shadow_cpak.h"

static void draw_shadow_cpak_progress(float progress, const char *operation) {
    surface_t *display = progress >= 1.0f ? display_get() : display_try_get();
    if (display) {
        rdpq_attach(display, NULL);
        ui_components_background_draw();
        ui_components_loader_draw(progress, operation);
        rdpq_detach_show();
    }
}

static bool confirm_shadow_cpak_abandon;

static void process (menu_t *menu) {
    if (confirm_shadow_cpak_abandon) {
        if (menu->actions.enter) {
            shadow_cpak_err_t abandon_err =
                shadow_cpak_abandon(menu->storage_prefix);
            if (abandon_err == SHADOW_CPAK_OK) {
                sound_play_effect(SFX_ENTER);
                confirm_shadow_cpak_abandon = false;
                menu->load.shadow_cpak_prepared = false;
                menu->next_mode = MENU_MODE_BROWSER;
            } else {
                sound_play_effect(SFX_ERROR);
                menu->error_message = shadow_cpak_error_message(abandon_err);
            }
            return;
        }
        if (menu->actions.back) {
            sound_play_effect(SFX_EXIT);
            confirm_shadow_cpak_abandon = false;
            menu->error_message = shadow_cpak_error_message(
                SHADOW_CPAK_ERR_RECOVERY_NO_PAK
            );
            return;
        }
    }

    if (menu->actions.enter &&
        shadow_cpak_recovery_pending(menu->storage_prefix)) {
        shadow_cpak_err_t recovery_err =
            shadow_cpak_finish(menu->storage_prefix, draw_shadow_cpak_progress);
        if (recovery_err == SHADOW_CPAK_OK) {
            sound_play_effect(SFX_ENTER);
            menu->next_mode = MENU_MODE_BROWSER;
        } else {
            sound_play_effect(SFX_ERROR);
            menu->error_message = shadow_cpak_error_message(recovery_err);
        }
        return;
    }

    if (menu->actions.back) {
        if (shadow_cpak_recovery_pending(menu->storage_prefix)) {
            sound_play_effect(SFX_SETTING);
            confirm_shadow_cpak_abandon = true;
            return;
        }
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    }
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    if (confirm_shadow_cpak_abandon) {
        ui_components_messagebox_draw(
            "Leave Controller Pak recovery?\n\n"
            "The changes from this Shadow Controller Pak session\n"
            "will not be saved.\n\n"
            "A: Leave recovery\n"
            "B: Keep waiting"
        );
    } else if (menu->error_message) {
        ui_components_messagebox_draw(menu->error_message);
    } else {
        ui_components_messagebox_draw("Unspecified error");
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s",
        confirm_shadow_cpak_abandon
            ? "A: Leave recovery\nB: Keep waiting"
            : shadow_cpak_recovery_pending(menu->storage_prefix)
                ? "A: Retry recovery\nB: Leave recovery"
                : "B: Back to browser"
    );

    rdpq_detach_show();
}

static void deinit (menu_t *menu) {
    menu->error_message = NULL;
    menu->flashcart_err = FLASHCART_OK;
}


void view_error_init (menu_t *menu) {
    confirm_shadow_cpak_abandon = false;
    if (menu->flashcart_err != FLASHCART_OK) {
        debugf(
            "Flashcart error [%d]: %s\n",
            menu->flashcart_err,
            flashcart_convert_error_message(menu->flashcart_err)
        );
    }
}

void view_error_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->next_mode != MENU_MODE_ERROR) {
        deinit(menu);
    }
}

void menu_show_error (menu_t *menu, char *error_message) {
    sound_play_effect(SFX_ERROR);
    // Dismissing an error always leads back to the browser (see process() above), so any
    // pending History/Favorites load target must be abandoned here too; otherwise a mode
    // that preserves it across a round-trip (e.g. the ROM info screen handing a
    // description off to the text viewer) could leave it set after an error diverts away
    // from that round-trip, causing a later, unrelated browser selection to be ignored in
    // favor of the stale entry.
    menu->load.load_history_id = -1;
    menu->load.load_favorite_id = -1;
    menu->next_mode = MENU_MODE_ERROR;
    menu->error_message = error_message;
}
