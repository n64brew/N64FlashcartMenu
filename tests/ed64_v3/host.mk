# Included by tests/Makefile; run host tests from the repository root.
V3_CLOCK_TEST := $(HOST_BUILD_DIR)/ed64_v3_clock_test
V3_CLOCK_SANITIZE := $(HOST_BUILD_DIR)/ed64_v3_clock_test_sanitize
V3_CLOCK_DEPS := tests/ed64_v3/ed64_v3_clock_test.c src/flashcart/ed64/ed64_v3_clock.c \
	src/flashcart/ed64/ed64_v3_clock.h src/flashcart/ed64/ed64_v3.h src/flashcart/flashcart.h \
	src/libs/acutest/acutest.h tests/Makefile tests/ed64_v3/host.mk

V3_SAVE_TEST := $(HOST_BUILD_DIR)/ed64_v3_save_test
V3_SAVE_SANITIZE := $(HOST_BUILD_DIR)/ed64_v3_save_test_sanitize
V3_SAVE_DEPS := tests/ed64_v3/ed64_v3_save_test.c src/flashcart/ed64/ed64_v3.c src/flashcart/ed64/ed64_v3.h \
	src/flashcart/ed64/ed64_v3_clock.h src/flashcart/ed64/ed64_xseries.h src/flashcart/ed64/ed64_pseudo_state.c \
	src/flashcart/ed64/ed64_pseudo_state.h src/flashcart/flashcart.h src/flashcart/flashcart_utils.h \
	src/menu/ini_parser.c src/menu/ini_parser.h src/utils/fs.h src/utils/utils.h tests/stubs/flashram.h \
	tests/stubs/joybus.h tests/stubs/libdragon.h tests/stubs/rdk.h tests/stubs/system.h tests/stubs/fatfs/ff.h \
	src/libs/acutest/acutest.h tests/Makefile tests/ed64_v3/host.mk

.PHONY: test-ed64-v3 test-ed64-v3-sanitize
test-ed64-v3: $(V3_CLOCK_TEST) $(V3_SAVE_TEST)
	TZ=UTC0 $(V3_CLOCK_TEST)
	$(V3_SAVE_TEST)

test-ed64-v3-sanitize: $(V3_CLOCK_SANITIZE) $(V3_SAVE_SANITIZE)
	TZ=UTC0 $(V3_CLOCK_SANITIZE)
	$(V3_SAVE_SANITIZE)

$(V3_CLOCK_TEST): $(V3_CLOCK_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 tests/ed64_v3/ed64_v3_clock_test.c $(LDFLAGS) -o $@

$(V3_CLOCK_SANITIZE): $(V3_CLOCK_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) tests/ed64_v3/ed64_v3_clock_test.c $(LDFLAGS) -o $@

$(V3_SAVE_TEST): $(V3_SAVE_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 tests/ed64_v3/ed64_v3_save_test.c $(LDFLAGS) -o $@

$(V3_SAVE_SANITIZE): $(V3_SAVE_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) tests/ed64_v3/ed64_v3_save_test.c $(LDFLAGS) -o $@
