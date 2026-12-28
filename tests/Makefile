.DEFAULT_GOAL := test

CC ?= cc
HOST_BUILD_DIR ?= build/tests
RTC_STUB_SOURCE := tests/stubs/rtc.c
FATFS_UNICODE_SOURCE := libdragon/src/fatfs/ffunicode.c
FATFS_UNICODE_DEPS := $(FATFS_UNICODE_SOURCE) libdragon/src/fatfs/ff.h libdragon/src/fatfs/ffconf.h
HOST_FLAGS := -std=gnu11 -Wall -Wextra -Werror -g -Itests/stubs -Isrc -isystem src/libs/acutest
SANITIZE_FLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer

.PHONY: test test-sanitize
test: test-ed64-pro
test-sanitize: test-ed64-pro-sanitize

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

EMU_OFFSET_TEST := $(HOST_BUILD_DIR)/emulator_file_offset_test
EMU_OFFSET_SANITIZE := $(HOST_BUILD_DIR)/emulator_file_offset_test_sanitize
EMU_OFFSET_SOURCE := tests/emulator_file_offset_test.c
EMU_OFFSET_DEPS := $(EMU_OFFSET_SOURCE) src/menu/cart_load.c src/menu/cart_load.h \
	src/menu/ini_parser.c src/menu/ini_parser.h src/menu/menu_state.h src/menu/disk_info.h \
	src/menu/path.c src/menu/path.h src/menu/rom_info.h src/menu/settings.h src/menu/bookkeeping.h \
	src/boot/boot.h src/flashcart/flashcart.h src/utils/fs.c src/utils/fs.h src/utils/utils.h \
	tests/stubs/rdk.h tests/stubs/libdragon.h tests/stubs/fatfs/ff.h src/libs/acutest/acutest.h \
	$(wildcard src/libs/miniz/*.h) tests/Makefile

.PHONY: test-emulator-file-offset test-emulator-file-offset-sanitize
test: test-emulator-file-offset
test-sanitize: test-emulator-file-offset-sanitize

test-emulator-file-offset: $(EMU_OFFSET_TEST)
	$(EMU_OFFSET_TEST)

test-emulator-file-offset-sanitize: $(EMU_OFFSET_SANITIZE)
	$(EMU_OFFSET_SANITIZE)

$(EMU_OFFSET_TEST): $(EMU_OFFSET_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(ROM_INFO_FLAGS) -O2 $(EMU_OFFSET_SOURCE) $(LDFLAGS) $(ROM_INFO_LINK_FLAGS) -o $@

$(EMU_OFFSET_SANITIZE): $(EMU_OFFSET_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(ROM_INFO_FLAGS) -O1 $(SANITIZE_FLAGS) $(EMU_OFFSET_SOURCE) $(LDFLAGS) $(ROM_INFO_LINK_FLAGS) -o $@
