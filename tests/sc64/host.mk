# Included by tests/Makefile; run host tests from the repository root.
SC64_LL_TEST := $(HOST_BUILD_DIR)/sc64_ll_test
SC64_LL_SANITIZE := $(HOST_BUILD_DIR)/sc64_ll_test_sanitize
SC64_ADAPTER_TEST := $(HOST_BUILD_DIR)/sc64_adapter_test
SC64_ADAPTER_SANITIZE := $(HOST_BUILD_DIR)/sc64_adapter_test_sanitize

SC64_LL_DEPS := tests/sc64/sc64_ll_test.c src/flashcart/sc64/sc64_ll.c \
	src/flashcart/sc64/sc64_ll.h src/libs/acutest/acutest.h tests/stubs/libdragon.h \
	tests/Makefile tests/sc64/host.mk
SC64_ADAPTER_DEPS := tests/sc64/sc64_adapter_test.c src/flashcart/sc64/sc64.c \
	src/flashcart/sc64/sc64.h src/flashcart/sc64/sc64_ll.h src/flashcart/flashcart.h \
	src/flashcart/flashcart_utils.h src/utils/fs.h src/utils/utils.h \
	tests/stubs/libdragon.h tests/stubs/fatfs/ff.h src/libs/acutest/acutest.h \
	tests/Makefile tests/sc64/host.mk

.PHONY: test-sc64 test-sc64-sanitize
test-sc64: $(SC64_LL_TEST) $(SC64_ADAPTER_TEST)
	$(SC64_LL_TEST)
	$(SC64_ADAPTER_TEST)

test-sc64-sanitize: $(SC64_LL_SANITIZE) $(SC64_ADAPTER_SANITIZE)
	$(SC64_LL_SANITIZE)
	$(SC64_ADAPTER_SANITIZE)

$(SC64_LL_TEST): $(SC64_LL_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -Wno-pointer-to-int-cast -O2 tests/sc64/sc64_ll_test.c $(LDFLAGS) -o $@

$(SC64_LL_SANITIZE): $(SC64_LL_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -Wno-pointer-to-int-cast -O1 $(SANITIZE_FLAGS) tests/sc64/sc64_ll_test.c $(LDFLAGS) -o $@

$(SC64_ADAPTER_TEST): $(SC64_ADAPTER_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -Wno-sign-compare -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -Wno-type-limits -O2 tests/sc64/sc64_adapter_test.c $(LDFLAGS) -o $@

$(SC64_ADAPTER_SANITIZE): $(SC64_ADAPTER_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -Wno-sign-compare -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -Wno-type-limits -O1 $(SANITIZE_FLAGS) tests/sc64/sc64_adapter_test.c $(LDFLAGS) -o $@

test: test-sc64
test-sanitize: test-sc64-sanitize
