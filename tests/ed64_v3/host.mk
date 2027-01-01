# Included by tests/Makefile; run host tests from the repository root.
V3_CLOCK_TEST := $(HOST_BUILD_DIR)/ed64_v3_clock_test
V3_CLOCK_SANITIZE := $(HOST_BUILD_DIR)/ed64_v3_clock_test_sanitize
V3_CLOCK_DEPS := tests/ed64_v3/ed64_v3_clock_test.c src/flashcart/ed64/ed64_v3_clock.c \
	src/flashcart/ed64/ed64_v3_clock.h src/flashcart/ed64/ed64_v3.h src/flashcart/flashcart.h \
	src/libs/acutest/acutest.h tests/Makefile tests/ed64_v3/host.mk

.PHONY: test-ed64-v3 test-ed64-v3-sanitize
test-ed64-v3: $(V3_CLOCK_TEST)
	$(V3_CLOCK_TEST)

test-ed64-v3-sanitize: $(V3_CLOCK_SANITIZE)
	$(V3_CLOCK_SANITIZE)

$(V3_CLOCK_TEST): $(V3_CLOCK_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 tests/ed64_v3/ed64_v3_clock_test.c $(LDFLAGS) -o $@

$(V3_CLOCK_SANITIZE): $(V3_CLOCK_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) tests/ed64_v3/ed64_v3_clock_test.c $(LDFLAGS) -o $@
