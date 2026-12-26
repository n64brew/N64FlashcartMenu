#include <acutest.h>
#include <stdbool.h>
#include <stdint.h>

#include "menu/settings.h"

typedef enum {
    INTERLACE_OFF,
    INTERLACE_HALF,
    INTERLACE_FULL,
} interlace_mode_t;

typedef struct {
    int32_t width;
    int32_t height;
    interlace_mode_t interlaced;
} resolution_t;

typedef enum {
    DEPTH_16_BPP = 2,
    DEPTH_32_BPP = 4,
} bitdepth_t;

typedef enum {
    GAMMA_NONE = 0,
    GAMMA_CORRECT = 1,
    GAMMA_CORRECT_DITHER = 2,
} gamma_t;

typedef enum {
    FILTERS_DISABLED = 0,
    FILTERS_RESAMPLE = 1,
} filter_options_t;

typedef enum {
    TV_PAL = 0,
    TV_NTSC = 1,
    TV_MPAL = 2,
} tv_type_t;

typedef int vi_timing_preset_t;

const vi_timing_preset_t VI_TIMING_PAL60 = 60;

static uint32_t buffer_count;
static unsigned init_calls, change_calls, pal60_calls, fps_limit_calls;
static resolution_t last_resolution;
static bitdepth_t last_bitdepth;
static uint32_t last_num_buffers;
static gamma_t last_gamma;
static filter_options_t last_filters;
static float last_fps_limit;
static tv_type_t tv_type = TV_NTSC;
static const vi_timing_preset_t *last_timing_preset;

void debugf (const char *format, ...) {
    (void)format;
}

uint32_t display_get_num_buffers (void) {
    return buffer_count;
}

void display_init (resolution_t res, bitdepth_t bit, uint32_t num_buffers, gamma_t gamma, filter_options_t filters) {
    init_calls++;
    last_resolution = res;
    last_bitdepth = bit;
    last_num_buffers = num_buffers;
    last_gamma = gamma;
    last_filters = filters;
    buffer_count = num_buffers;
}

void display_change (resolution_t res, bitdepth_t bit, uint32_t num_buffers, gamma_t gamma, filter_options_t filters) {
    change_calls++;
    last_resolution = res;
    last_bitdepth = bit;
    last_num_buffers = num_buffers;
    last_gamma = gamma;
    last_filters = filters;
}

tv_type_t get_tv_type (void) {
    return tv_type;
}

void vi_set_timing_preset (const vi_timing_preset_t *preset) {
    pal60_calls++;
    last_timing_preset = preset;
}

void display_set_fps_limit (float fps) {
    fps_limit_calls++;
    last_fps_limit = fps;
}

#include "../src/menu/menu_display.c"

/** @brief Clear recorded display calls between cases. */
static void reset_display_state (void) {
    buffer_count = 0;
    init_calls = change_calls = pal60_calls = fps_limit_calls = 0;
    last_resolution = (resolution_t){0};
    last_bitdepth = 0;
    last_num_buffers = 0;
    last_gamma = GAMMA_NONE;
    last_filters = FILTERS_DISABLED;
    last_fps_limit = 0.0f;
    tv_type = TV_NTSC;
    last_timing_preset = NULL;
}

/** @brief First configure allocates framebuffers with interlaced 480i by default. */
static void test_first_configure_uses_display_init (void) {
    settings_t settings = {
        .force_progressive_scan = false,
        .pal60_enabled = false,
    };

    reset_display_state();
    menu_display_configure(&settings);

    TEST_CHECK(init_calls == 1);
    TEST_CHECK(change_calls == 0);
    TEST_CHECK(last_resolution.width == 640);
    TEST_CHECK(last_resolution.height == 480);
    TEST_CHECK(last_resolution.interlaced == INTERLACE_HALF);
    TEST_CHECK(last_bitdepth == DEPTH_16_BPP);
    TEST_CHECK(last_num_buffers == 2);
    TEST_CHECK(last_gamma == GAMMA_NONE);
    TEST_CHECK(last_filters == FILTERS_DISABLED);
    TEST_CHECK(fps_limit_calls == 1);
    TEST_CHECK(last_fps_limit == 30.0f);
    TEST_CHECK(pal60_calls == 0);
}

/** @brief Later 240p toggles reuse the existing buffers through display_change(). */
static void test_live_toggle_uses_display_change (void) {
    settings_t settings = {
        .force_progressive_scan = false,
        .pal60_enabled = false,
    };

    reset_display_state();
    menu_display_configure(&settings);

    settings.force_progressive_scan = true;
    menu_display_configure(&settings);

    TEST_CHECK(init_calls == 1);
    TEST_CHECK(change_calls == 1);
    TEST_CHECK(last_resolution.width == 640);
    TEST_CHECK(last_resolution.height == 480);
    TEST_CHECK(last_resolution.interlaced == INTERLACE_OFF);
    TEST_CHECK(last_filters == FILTERS_RESAMPLE);
    TEST_CHECK(buffer_count == 2);
}

/** @brief PAL60 is reapplied after a live display change on a PAL console. */
static void test_pal60_reapplied_after_change (void) {
    settings_t settings = {
        .force_progressive_scan = true,
        .pal60_enabled = true,
    };

    reset_display_state();
    tv_type = TV_PAL;
    menu_display_configure(&settings);
    TEST_CHECK(init_calls == 1);
    TEST_CHECK(pal60_calls == 1);
    TEST_CHECK(last_timing_preset == &VI_TIMING_PAL60);

    settings.force_progressive_scan = false;
    menu_display_configure(&settings);
    TEST_CHECK(change_calls == 1);
    TEST_CHECK(pal60_calls == 2);
    TEST_CHECK(last_resolution.interlaced == INTERLACE_HALF);
}

/** @brief PAL60 stays off on NTSC even when the setting is enabled. */
static void test_pal60_ignored_on_ntsc (void) {
    settings_t settings = {
        .force_progressive_scan = false,
        .pal60_enabled = true,
    };

    reset_display_state();
    tv_type = TV_NTSC;
    menu_display_configure(&settings);

    TEST_CHECK(pal60_calls == 0);
}

/** @brief Scheduling a reconfigure only marks the menu for the next frame. */
static void test_schedule_reinit_sets_pending_flag (void) {
    menu_t menu = {0};

    menu_display_schedule_reinit(&menu);
    TEST_CHECK(menu.display_reinit_pending);
}

TEST_LIST = {
    {"first display configure uses display_init with 480i", test_first_configure_uses_display_init},
    {"live 240p toggle uses display_change and keeps buffers", test_live_toggle_uses_display_change},
    {"PAL60 is reapplied after a live display change", test_pal60_reapplied_after_change},
    {"PAL60 is ignored on NTSC", test_pal60_ignored_on_ntsc},
    {"schedule reinit marks the next frame", test_schedule_reinit_sets_pending_flag},
    {NULL, NULL},
};
