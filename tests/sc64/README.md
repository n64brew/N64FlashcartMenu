# SummerCart64 tests

## Host tests

From the repository root:

```sh
make -f tests/Makefile test-sc64
make -f tests/Makefile test-sc64-sanitize
```

These cover SC64 command framing, configuration, firmware checks, writeback,
ROM capacity and load paths, ROM patch read/write, save types, diagnostics,
boot mode, and 64DD mapping.

## Hardware tests

Create fixtures and build the ROM in the normal libdragon environment:

```sh
python3 tests/sc64/prepare_fixtures.py output/sc64-test
make -f tests/sc64/Makefile.hardware
make -f tests/sc64/Makefile.hardware TEST_FLAGS=-DSC64_TEST_LOAD \
    BUILD_DIR=build/sc64-load OUTPUT_DIR=output/sc64-load
```

Copy `output/sc64-test/sc64_hardware.z64` to the cart for initialization and
diagnostics checks. For the load test, copy the generated `sc64-test` fixture
directory to the SD root and launch `output/sc64-load/sc64_hardware.z64`.

The load mode verifies z64 and v64 loading, position-tagged comparisons,
auxiliary-file offsets, writable ROM patch memory with readback, and save staging.
It deliberately does not hand off or launch a game.
