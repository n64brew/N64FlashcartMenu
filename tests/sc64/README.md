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
make -f tests/sc64/Makefile.hardware TEST_FLAGS=-DSC64_TEST_DD \
    BUILD_DIR=build/sc64-dd OUTPUT_DIR=output/sc64-dd
```

Copy `output/sc64-test/sc64_hardware.z64` to the cart for initialization and
diagnostics checks. For the load test, copy the generated `sc64-test` fixture
directory to the SD root and launch `output/sc64-load/sc64_hardware.z64`.

The load mode verifies z64 and v64 loading, position-tagged comparisons,
auxiliary-file offsets, writable ROM patch memory with readback, and save staging.
It deliberately does not hand off or launch a game.

For the 64DD mode, copy a 4 MiB `NDDJ2.n64` and a writable native
`test.ndd` file into `/sc64-test`. The ROM stages the IPL and configures the
disk mapping, then halts without starting the 64DD IPL or launching a game.

Upload these standalone test ROMs with:

```sh
sc64deployer --remote <host:port> upload --direct output/sc64-info/sc64_hardware.z64
```

Direct boot is required because the standalone ROM starts without the normal
SummerCart64 menu bootloader unlock. The test ROM now unlocks the command
interface itself, but a physical power cycle is still recommended after upload.
The ROM attempts both SummerCart64 USB logging and IS-Viewer at ROM offset
`0x03FF0000`; `sc64deployer debug --isv 0x03FF0000 --no-writeback` provides the
fallback capture command.

If the streaming debug command disconnects after attaching, the N64 can remain
running and the circular buffer can be read directly:

```sh
sc64deployer dump 0x03FF0000 512 sc64-isv.bin
```

The dump contains the latest text from the IS-Viewer buffer and provides an
independent host-side check of terminal PASS/FAIL output.

## Menu input automation

`tests/menu_region_input.c` is test-only and is linked only by
`tests/sc64/Makefile.region`. It wraps `actions_update` and injects the normal
menu actions needed to find a configured `region.z64`, hold the TV/CIC views,
and launch it. Pressing any real controller action permanently cancels
automation for that run.

Prepare this shared fixture layout:

```text
/menu-tests/region/
    region.z64
```

Copy the normal region probe ROM to that path. In the normal menu, set
`/menu-tests/region` as the default directory, use list view, disable ROM
autoload, and finish first-run setup. Then build:

```sh
make -f tests/sc64/Makefile.region -j2
```

`REGION_TEST_CONFIG` can provide a header overriding `MENU_REGION_TEST_ROM` and
`MENU_REGION_TEST_HOLD_MS`. Normal production builds never include this wrapper.

Hardware qualification: firmware `2.20.2` passed initialization, version query,
button state, input voltage, temperature, z64/v64 loading, auxiliary offsets,
ROM patch read/write/readback, and save staging on an original NTSC-U console.

The generated ROM is not cart-specific. With an SC64 connected, deploy
`output/sc64-region/input/N64FlashcartMenu.n64` through the normal SC64
`sc64deployer` USB bridge. The ED64 Pro path is built and uploaded separately
through its stock-menu `edlink` workflow; only one cart should be connected for
a run.
