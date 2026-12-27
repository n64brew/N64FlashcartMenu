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
	src/menu/ini_parser.c src/menu/ini_parser.h src/menu/path.c src/menu/path.h src/utils/file_position.h \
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

USB_COMM_TEST := $(HOST_BUILD_DIR)/usb_comm_test
USB_COMM_SANITIZE := $(HOST_BUILD_DIR)/usb_comm_test_sanitize
USB_COMM_SRCS := tests/usb_comm_test.c src/menu/path.c
USB_COMM_DEPS := $(USB_COMM_SRCS) src/menu/usb_comm.c src/menu/usb_comm.h src/menu/path.h \
	src/menu/text_format.h src/menu/sound.h src/menu/menu_state.h src/menu/views/views.h \
	src/utils/utils.h tests/stubs/usb.h libdragon/src/fatfs/ff.h libdragon/src/fatfs/ffconf.h tests/Makefile
# Use the pinned SDK FatFs header instead of the reduced host-test stub.
# This include directory must precede tests/stubs in HOST_FLAGS.
USB_COMM_FLAGS := -Ilibdragon/src

.PHONY: test-usb-comm test-usb-comm-sanitize
test: test-usb-comm
test-sanitize: test-usb-comm-sanitize

test-usb-comm: $(USB_COMM_TEST)
	$(USB_COMM_TEST)

test-usb-comm-sanitize: $(USB_COMM_SANITIZE)
	$(USB_COMM_SANITIZE)

$(USB_COMM_TEST): $(USB_COMM_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(USB_COMM_FLAGS) $(HOST_FLAGS) -O2 $(USB_COMM_SRCS) $(LDFLAGS) -o $@

$(USB_COMM_SANITIZE): $(USB_COMM_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(USB_COMM_FLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) $(USB_COMM_SRCS) $(LDFLAGS) -o $@

IMPORT_HARDENING_TEST := $(HOST_BUILD_DIR)/import_hardening_test
IMPORT_HARDENING_SANITIZE := $(HOST_BUILD_DIR)/import_hardening_test_sanitize
IMPORT_HARDENING_SRCS := tests/import_hardening_test.c src/menu/path.c src/utils/utf_converter.c
IMPORT_HARDENING_DEPS := $(IMPORT_HARDENING_SRCS) src/menu/datel_codes.c src/menu/datel_codes.h \
	src/menu/id3_parser.c src/menu/id3_parser.h src/menu/numeric_parse.h src/menu/text_format.h \
	src/menu/path.h src/utils/utf_converter.h src/utils/cpak_size.h src/utils/file_position.h src/utils/fs.h src/utils/utils.h \
	tests/stubs/rdk.h tests/stubs/libdragon.h tests/Makefile

.PHONY: test-import-hardening test-import-hardening-sanitize
test: test-import-hardening
test-sanitize: test-import-hardening-sanitize
test-import-hardening: $(IMPORT_HARDENING_TEST)
	$(IMPORT_HARDENING_TEST)
test-import-hardening-sanitize: $(IMPORT_HARDENING_SANITIZE)
	$(IMPORT_HARDENING_SANITIZE)

$(IMPORT_HARDENING_TEST): $(IMPORT_HARDENING_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 $(IMPORT_HARDENING_SRCS) $(LDFLAGS) -o $@

$(IMPORT_HARDENING_SANITIZE): $(IMPORT_HARDENING_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) $(IMPORT_HARDENING_SRCS) $(LDFLAGS) -o $@
