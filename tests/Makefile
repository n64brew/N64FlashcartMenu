.DEFAULT_GOAL := test

CC ?= cc
HOST_BUILD_DIR ?= build/tests
RTC_STUB_SOURCE := tests/stubs/rtc.c
FATFS_UNICODE_SOURCE := libdragon/src/fatfs/ffunicode.c
FATFS_UNICODE_DEPS := $(FATFS_UNICODE_SOURCE) libdragon/src/fatfs/ff.h libdragon/src/fatfs/ffconf.h
HOST_FLAGS := -std=gnu11 -Wall -Wextra -Werror -g -Itests/stubs -Isrc -isystem src/libs/acutest
SANITIZE_FLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer

.PHONY: test test-sanitize
test: test-ed64-pro test-ui-margins test-settings-display test-menu-display
test-sanitize: test-ed64-pro-sanitize test-ui-margins-sanitize test-settings-display-sanitize test-menu-display-sanitize

include tests/ed64_pro/host.mk

ROM_INFO_TEST := $(HOST_BUILD_DIR)/rom_info_test
ROM_INFO_SANITIZE := $(HOST_BUILD_DIR)/rom_info_test_sanitize
ROM_INFO_DEPS := tests/rom_info_test.c src/menu/rom_info.c src/menu/rom_info.h \
	src/menu/ini_parser.c src/menu/ini_parser.h src/menu/path.c src/menu/path.h \
	src/boot/cic.c src/boot/cic.h tests/stubs/libdragon.h tests/stubs/rdk.h src/libs/acutest/acutest.h \
	$(wildcard src/libs/miniz/*.h) src/libs/miniz_export.h tests/Makefile
ROM_INFO_FLAGS := -ffunction-sections -fdata-sections -Isrc/libs -Isrc/libs/miniz
ifeq ($(shell uname -s),Darwin)
ROM_INFO_LINK_FLAGS := -Wl,-dead_strip
else
ROM_INFO_LINK_FLAGS := -Wl,--gc-sections
endif

.PHONY: test-rom-info test-rom-info-sanitize
test-rom-info: $(ROM_INFO_TEST)
	$(ROM_INFO_TEST)

test-rom-info-sanitize: $(ROM_INFO_SANITIZE)
	$(ROM_INFO_SANITIZE)

$(ROM_INFO_TEST): $(ROM_INFO_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(ROM_INFO_FLAGS) -O2 tests/rom_info_test.c $(LDFLAGS) $(ROM_INFO_LINK_FLAGS) -o $@

$(ROM_INFO_SANITIZE): $(ROM_INFO_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(ROM_INFO_FLAGS) -O1 $(SANITIZE_FLAGS) tests/rom_info_test.c $(LDFLAGS) $(ROM_INFO_LINK_FLAGS) -o $@

UI_MARGINS_TEST := $(HOST_BUILD_DIR)/ui_margins_test
UI_MARGINS_SANITIZE := $(HOST_BUILD_DIR)/ui_margins_test_sanitize
UI_MARGINS_DEPS := tests/ui_margins_test.c src/menu/ui_components/ui_margins.c \
	src/menu/ui_components/ui_margins.h src/menu/ui_components/constants.h \
	src/libs/acutest/acutest.h tests/Makefile
UI_MARGINS_FLAGS := -Isrc/menu/ui_components

.PHONY: test-ui-margins test-ui-margins-sanitize
test-ui-margins: $(UI_MARGINS_TEST)
	$(UI_MARGINS_TEST)

test-ui-margins-sanitize: $(UI_MARGINS_SANITIZE)
	$(UI_MARGINS_SANITIZE)

$(UI_MARGINS_TEST): $(UI_MARGINS_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(UI_MARGINS_FLAGS) -O2 tests/ui_margins_test.c src/menu/ui_components/ui_margins.c $(LDFLAGS) -o $@

$(UI_MARGINS_SANITIZE): $(UI_MARGINS_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(UI_MARGINS_FLAGS) -O1 $(SANITIZE_FLAGS) tests/ui_margins_test.c src/menu/ui_components/ui_margins.c $(LDFLAGS) -o $@

SETTINGS_DISPLAY_TEST := $(HOST_BUILD_DIR)/settings_display_test
SETTINGS_DISPLAY_SANITIZE := $(HOST_BUILD_DIR)/settings_display_test_sanitize
SETTINGS_DISPLAY_DEPS := tests/settings_display_test.c src/menu/settings.c src/menu/settings.h \
	src/menu/ini_parser.c src/menu/ini_parser.h src/utils/fs.h tests/stubs/libdragon.h \
	tests/stubs/rdk.h src/libs/acutest/acutest.h tests/Makefile

.PHONY: test-settings-display test-settings-display-sanitize
test-settings-display: $(SETTINGS_DISPLAY_TEST)
	$(SETTINGS_DISPLAY_TEST)

test-settings-display-sanitize: $(SETTINGS_DISPLAY_SANITIZE)
	$(SETTINGS_DISPLAY_SANITIZE)

$(SETTINGS_DISPLAY_TEST): $(SETTINGS_DISPLAY_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 tests/settings_display_test.c $(LDFLAGS) -o $@

$(SETTINGS_DISPLAY_SANITIZE): $(SETTINGS_DISPLAY_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) tests/settings_display_test.c $(LDFLAGS) -o $@

MENU_DISPLAY_TEST := $(HOST_BUILD_DIR)/menu_display_test
MENU_DISPLAY_SANITIZE := $(HOST_BUILD_DIR)/menu_display_test_sanitize
MENU_DISPLAY_DEPS := tests/menu_display_test.c src/menu/menu_display.c src/menu/menu_display.h \
	src/menu/menu_state.h src/menu/settings.h tests/stubs/libdragon.h tests/stubs/rdk.h \
	src/libs/acutest/acutest.h $(wildcard src/libs/miniz/*.h) src/libs/miniz_export.h tests/Makefile
MENU_DISPLAY_FLAGS := -Isrc/menu -Isrc/libs -Isrc/libs/miniz

.PHONY: test-menu-display test-menu-display-sanitize
test-menu-display: $(MENU_DISPLAY_TEST)
	$(MENU_DISPLAY_TEST)

test-menu-display-sanitize: $(MENU_DISPLAY_SANITIZE)
	$(MENU_DISPLAY_SANITIZE)

$(MENU_DISPLAY_TEST): $(MENU_DISPLAY_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(MENU_DISPLAY_FLAGS) -O2 tests/menu_display_test.c $(LDFLAGS) -o $@

$(MENU_DISPLAY_SANITIZE): $(MENU_DISPLAY_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(MENU_DISPLAY_FLAGS) -O1 $(SANITIZE_FLAGS) tests/menu_display_test.c $(LDFLAGS) -o $@
