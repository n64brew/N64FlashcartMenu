# Tests

Run these commands from the repository root, using the project's normal
development environment with its submodules initialized:

```sh
make -f tests/Makefile test
make -f tests/Makefile test-sanitize
```

The host tests use a C compiler and Make. The sanitizer target also enables
AddressSanitizer and UndefinedBehaviorSanitizer. These are available in the
project's build container; no console, USB utilities, or additional packages
are needed. Test binaries go in `build/tests/`.

The suites cover ROM information, ED64 Pro transport, startup and shutdown,
storage and loading, RTC, and 64DD loading. Individual targets are available for
`test-rom-info`, `test-rtc`, and `test-cart-load-dd`; append `-sanitize` to run
with sanitizers.
`test-ed64-pro` runs all current suites, including debug and release startup
tests and an injected write failure.

[ED64 Pro hardware tests](ed64_pro/README.md) use the normal libdragon toolchain,
an SD card, and the console. Their results appear on screen.

Keep shared tests and build settings here, reusable SDK stubs in `stubs/`, and
cartridge-specific sources and build rules in a cartridge subdirectory such
as `ed64_pro/`.

USB and menu formatting: `make -f tests/Makefile test-usb-comm` runs the real USB handler with a mocked USB transport and FatFs adapter using the pinned FatFs headers. It covers decimal parsing, UTF-8 tokens, malformed legacy uploads that must preserve an existing file, valid file transfers, bounded responses and directory listings, file-size formatting, and Controller Pak timestamp formatting. Use `make -f tests/Makefile test-usb-comm-sanitize` for ASan/UBSan.

Import hardening: `make -f tests/Makefile test-import-hardening` exercises
the real cheat and ID3 parsers, shared track-number parsing, safe date
formatting, empty paths, non-truncating path copies, seek/tell failures and
Controller Pak size validation. Append `-sanitize` for ASan/UBSan.
