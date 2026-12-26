#include <acutest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "menu/ini_parser.h"
#include "menu/settings.h"
#include "utils/fs.h"

/* Settings tests use host files and the production INI/settings implementation. */
void debugf (const char *format, ...) {
    (void)format;
}

void *scratch_malloc (size_t size) {
    return malloc(size);
}

void scratch_free (void *pointer) {
    free(pointer);
}

bool file_exists (char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

#include "../src/menu/ini_parser.c"
#include "../src/menu/settings.c"

static char test_directory[] = "/tmp/n64-settings-display-XXXXXX";
static char settings_file[128];

/** @brief Create an isolated config path for one settings test. */
static void begin_settings_fixture (void) {
    TEST_ASSERT(mkdtemp(test_directory) != NULL);
    snprintf(settings_file, sizeof(settings_file), "%s/config.ini", test_directory);
    settings_init(settings_file);
}

/** @brief Remove the fixture config and directory. */
static void end_settings_fixture (settings_t *settings) {
    free(settings->default_directory);
    settings->default_directory = NULL;
    unlink(settings_file);
    TEST_CHECK(rmdir(test_directory) == 0);
    /* mkdtemp rewrites the template, so restore it for the next case. */
    snprintf(test_directory, sizeof(test_directory), "/tmp/n64-settings-display-XXXXXX");
}

/** @brief A missing config is created with 480i and the default CRT margins. */
static void test_missing_config_writes_defaults (void) {
    settings_t settings = {0};

    begin_settings_fixture();
    TEST_CHECK(access(settings_file, F_OK) == -1);

    settings_load(&settings);
    TEST_CHECK(!settings.force_progressive_scan);
    TEST_CHECK(settings.overscan_margin_left == 32);
    TEST_CHECK(settings.overscan_margin_right == 32);
    TEST_CHECK(settings.overscan_margin_top == 24);
    TEST_CHECK(settings.overscan_margin_bottom == 24);
    TEST_CHECK(file_exists(settings_file));

    ini_t *ini = ini_load(settings_file);
    TEST_ASSERT(ini != NULL);
    TEST_CHECK(!ini_get_bool(ini, "menu", "force_progressive_scan", true));
    TEST_CHECK(ini_get_int(ini, "menu", "overscan_margin_left", 0) == 32);
    TEST_CHECK(ini_get_int(ini, "menu", "overscan_margin_right", 0) == 32);
    TEST_CHECK(ini_get_int(ini, "menu", "overscan_margin_top", 0) == 24);
    TEST_CHECK(ini_get_int(ini, "menu", "overscan_margin_bottom", 0) == 24);
    ini_free(ini);

    end_settings_fixture(&settings);
}

/** @brief 240p and independent CRT margins round-trip through config.ini. */
static void test_load_and_save_display_settings (void) {
    settings_t settings = {0};
    FILE *file;

    begin_settings_fixture();
    file = fopen(settings_file, "w");
    TEST_ASSERT(file != NULL);
    fputs(
        "[menu]\n"
        "force_progressive_scan = true\n"
        "overscan_margin_left = 56\n"
        "overscan_margin_right = 48\n"
        "overscan_margin_top = 16\n"
        "overscan_margin_bottom = 40\n",
        file
    );
    TEST_CHECK(fclose(file) == 0);

    settings_load(&settings);
    TEST_CHECK(settings.force_progressive_scan);
    TEST_CHECK(settings.overscan_margin_left == 56);
    TEST_CHECK(settings.overscan_margin_right == 48);
    TEST_CHECK(settings.overscan_margin_top == 16);
    TEST_CHECK(settings.overscan_margin_bottom == 40);

    settings.force_progressive_scan = false;
    settings.overscan_margin_left = 24;
    settings.overscan_margin_right = 24;
    settings.overscan_margin_top = 16;
    settings.overscan_margin_bottom = 16;
    settings_save(&settings);

    free(settings.default_directory);
    memset(&settings, 0, sizeof(settings));
    settings_load(&settings);
    TEST_CHECK(!settings.force_progressive_scan);
    TEST_CHECK(settings.overscan_margin_left == 24);
    TEST_CHECK(settings.overscan_margin_right == 24);
    TEST_CHECK(settings.overscan_margin_top == 16);
    TEST_CHECK(settings.overscan_margin_bottom == 16);

    end_settings_fixture(&settings);
}

/** @brief Config margins outside 0–96 clamp instead of being applied raw. */
static void test_load_clamps_margins (void) {
    settings_t settings = {0};
    FILE *file;

    begin_settings_fixture();
    file = fopen(settings_file, "w");
    TEST_ASSERT(file != NULL);
    fputs(
        "[menu]\n"
        "overscan_margin_left = -12\n"
        "overscan_margin_right = 200\n"
        "overscan_margin_top = -1\n"
        "overscan_margin_bottom = 96\n",
        file
    );
    TEST_CHECK(fclose(file) == 0);

    settings_load(&settings);
    TEST_CHECK(settings.overscan_margin_left == 0);
    TEST_CHECK(settings.overscan_margin_right == 96);
    TEST_CHECK(settings.overscan_margin_top == 0);
    TEST_CHECK(settings.overscan_margin_bottom == 96);

    end_settings_fixture(&settings);
}

/** @brief Unparsable integer margins fall back to the defaults instead of clamping. */
static void test_load_rejects_unparsable_margins (void) {
    settings_t settings = {0};
    FILE *file;

    begin_settings_fixture();
    file = fopen(settings_file, "w");
    TEST_ASSERT(file != NULL);
    fputs(
        "[menu]\n"
        "overscan_margin_left = 999999999999999999999999999\n"
        "overscan_margin_right = not-a-number\n"
        "overscan_margin_top = 12px\n"
        "overscan_margin_bottom = \n",
        file
    );
    TEST_CHECK(fclose(file) == 0);

    settings_load(&settings);
    TEST_CHECK(settings.overscan_margin_left == 32);
    TEST_CHECK(settings.overscan_margin_right == 32);
    TEST_CHECK(settings.overscan_margin_top == 24);
    TEST_CHECK(settings.overscan_margin_bottom == 24);

    end_settings_fixture(&settings);
}

/** @brief Older configs without the new keys keep 480i and default margins. */
static void test_missing_keys_keep_defaults (void) {
    settings_t settings = {0};
    FILE *file;

    begin_settings_fixture();
    file = fopen(settings_file, "w");
    TEST_ASSERT(file != NULL);
    fputs("[menu]\npal60 = true\n", file);
    TEST_CHECK(fclose(file) == 0);

    settings_load(&settings);
    TEST_CHECK(settings.pal60_enabled);
    TEST_CHECK(!settings.force_progressive_scan);
    TEST_CHECK(settings.overscan_margin_left == 32);
    TEST_CHECK(settings.overscan_margin_right == 32);
    TEST_CHECK(settings.overscan_margin_top == 24);
    TEST_CHECK(settings.overscan_margin_bottom == 24);

    end_settings_fixture(&settings);
}

TEST_LIST = {
    {"missing config writes 480i and default CRT margins", test_missing_config_writes_defaults},
    {"240p and CRT margins load and save through config.ini", test_load_and_save_display_settings},
    {"config margins clamp to 0-96", test_load_clamps_margins},
    {"unparsable config margins keep the defaults", test_load_rejects_unparsable_margins},
    {"older configs without display keys keep defaults", test_missing_keys_keep_defaults},
    {NULL, NULL},
};
