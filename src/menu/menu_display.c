#include <rdk.h>

#include "menu_display.h"

#define MENU_DISPLAY_FPS_LIMIT      (30.0f)

void menu_display_configure (const settings_t *settings) {
    bool interlaced = !settings->force_progressive_scan;
    filter_options_t filters = interlaced ? FILTERS_DISABLED : FILTERS_RESAMPLE;

    resolution_t resolution = {
        .width = 640,
        .height = 480,
        .interlaced = interlaced ? INTERLACE_HALF : INTERLACE_OFF,
    };

    /*
     * Same FB size for 480i and 240p. Use display_change() on live toggles so
     * we don't free/realloc ~1.2MB framebuffers (heap fragmentation → OOM).
     */
    if (display_get_num_buffers() == 0) {
        display_init(resolution, DEPTH_16_BPP, 2, GAMMA_NONE, filters);
    } else {
        display_change(resolution, DEPTH_16_BPP, 2, GAMMA_NONE, filters);
    }

    if (settings->pal60_enabled) {
        tv_type_t tv_type = get_tv_type();
        if (tv_type == TV_PAL) {
            vi_set_timing_preset(&VI_TIMING_PAL60);
        }
    }

    display_set_fps_limit(MENU_DISPLAY_FPS_LIMIT);
}

void menu_display_schedule_reinit (menu_t *menu) {
    menu->display_reinit_pending = true;
}
