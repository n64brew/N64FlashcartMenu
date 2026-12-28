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
storage and loading, RTC, 64DD loading, and emulator file-offset overrides. Individual targets are available for
`test-rom-info`, `test-rtc`, `test-cart-load-dd`, and `test-emulator-file-offset`; append `-sanitize` to run
with sanitizers.
`test` runs all current suites, including emulator file-offset tests, and
`test-sanitize` runs their sanitizer variants. `test-ed64-pro` runs the existing
suites (ROM information, RTC, 64DD and ED64 Pro, including debug and release
startup and injected write failure tests), but not emulator file-offset tests.

[ED64 Pro hardware tests](ed64_pro/README.md) use the normal libdragon toolchain,
an SD card, and the console. Their results appear on screen.

Keep shared tests and build settings here, reusable SDK stubs in `stubs/`, and
cartridge-specific sources and build rules in a cartridge subdirectory such
as `ed64_pro/`.
