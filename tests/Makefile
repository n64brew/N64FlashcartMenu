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

CONTROLLER_TEST := $(HOST_BUILD_DIR)/controller_test_state_test
CONTROLLER_TEST_SANITIZE := $(HOST_BUILD_DIR)/controller_test_state_test_sanitize
CONTROLLER_TEST_DEPS := tests/controller_test_state_test.c src/menu/controller_test_state.h tests/Makefile

.PHONY: test-controller test-controller-sanitize
test: test-controller
test-sanitize: test-controller-sanitize

test-controller: $(CONTROLLER_TEST)
	$(CONTROLLER_TEST)

test-controller-sanitize: $(CONTROLLER_TEST_SANITIZE)
	$(CONTROLLER_TEST_SANITIZE)

$(CONTROLLER_TEST): $(CONTROLLER_TEST_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 tests/controller_test_state_test.c $(LDFLAGS) -o $@

$(CONTROLLER_TEST_SANITIZE): $(CONTROLLER_TEST_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) tests/controller_test_state_test.c $(LDFLAGS) -o $@

CPAK_DIAG_TEST := $(HOST_BUILD_DIR)/controller_pak_diagnostics_test
CPAK_DIAG_SANITIZE := $(HOST_BUILD_DIR)/controller_pak_diagnostics_test_sanitize
CPAK_DIAG_SRCS := tests/controller_pak_diagnostics_test.c src/menu/controller_pak_diagnostics.c
CPAK_DIAG_DEPS := $(CPAK_DIAG_SRCS) src/menu/controller_pak_diagnostics.h tests/Makefile

.PHONY: test-controller-pak test-controller-pak-sanitize
test: test-controller-pak
test-sanitize: test-controller-pak-sanitize

test-controller-pak: $(CPAK_DIAG_TEST)
	$(CPAK_DIAG_TEST)

test-controller-pak-sanitize: $(CPAK_DIAG_SANITIZE)
	$(CPAK_DIAG_SANITIZE)

$(CPAK_DIAG_TEST): $(CPAK_DIAG_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 $(CPAK_DIAG_SRCS) $(LDFLAGS) -o $@

$(CPAK_DIAG_SANITIZE): $(CPAK_DIAG_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) $(CPAK_DIAG_SRCS) $(LDFLAGS) -o $@
