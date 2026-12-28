## Emulators
N64FlashcartMenu supports multiple emulators that are compatible with the N64.

> [!TIP]
> All emulators supported DO NOT require additional ROM processing or adjustment steps as may be suggested in their readme and original ROMs can be used out of the box.

Emulators should be added to the `sd:/menu/emulators/` directory on the SD card. N64FlashcartMenu currently supports the following emulators and associated ROM file names:

| System | Emulator | ROM extensions | Emulator filename |
|--------|----------|----------------|-------------------|
| **NES** | [Neon64 v1.2/v0.3c/v2](https://github.com/hcs64/neon64v2/releases) by *visor / hcs64* | `.nes` | `neon64bu.rom` |
| **SNES** | [sodium64](https://github.com/Hydr8gon/sodium64/releases) by *Hydr8gon* | `.sfc` `.smc` | `sodium64.z64` |
| **Game Boy** | [gb64](https://lambertjamesd.github.io/gb64/romwrapper/romwrapper.html) by *lambertjamesd* ("Download Emulator" button) | `.gb` | `gb.v64` |
| **Game Boy Color** | [gb64](https://lambertjamesd.github.io/gb64/romwrapper/romwrapper.html) by *lambertjamesd* ("Download Emulator" button) | `.gbc` | `gbc.v64` |
| **SMS / Game Gear / SG-1000** | [smsPlus64](https://github.com/fhoedemakers/smsplus64/releases) by *fhoedemakers* | `.sms` `.gg` `.sg` | `smsPlus64.z64` |
| **Fairchild Channel F** | [Press-F-Ultra](https://github.com/celerizer/Press-F-Ultra/releases) by *celerizer* | `.chf` | `Press-F.z64` |
| **ZX Spectrum** | *TBD* | `.rzx` | `zx-spectrum.z64` |
| **Microsoft MSX** | *TBD* | `.mx1` `.mx2` | `msx.z64` |
| **Developer** | *Developer* | `.emu` | `dev_emu.z64` |

> [!WARNING]
> **NES**: [Neon64 v1.2/v0.3c](https://hcs64.com/neon64.html) in-game autosaves may fail (work around using save states).

## Per-emulator overrides

You can override the emulator ROM filename, save type, ROM load address, and input file offset without modifying the menu by creating `sd:/menu/emulators.ini` on the SD card.  The file is optional — when absent, all built-in defaults apply.

Each section corresponds to an emulator system.  Only keys you wish to override need to be present. Only add the required override and keys required.

```ini
[nes]
rom        = neon64bu.rom   ; custom emulator filename inside /menu/emulators/
save_type  = 5              ; flashcart_save_type_t integer (see table below)
rom_offset = 0x200000       ; Example load offset in cartridge ROM memory (decimal or 0x hex)

[snes]
rom = sodium64.z64
file_offset = auto         ; detect a 512-byte copier header (default)

[gb]
rom = gb.v64

[gbc]
rom = gbc.v64

[sega8bit]
rom = smsPlus64.z64

[channelf]
rom = Press-F.z64

[zxspectrum]
rom = zx-spectrum.z64

[msx]
rom = ULTRAMSX.V64
rom_offset = 0x2DF48

[dev]
rom = myemutype.z64         ; emulator filename inside /menu/emulators/ , still uses the global `.emu` type for ROMs
save_type = 0               ; flashcart_save_type_t integer (see table below)
rom_offset = 0x200000       ; Example load offset in cartridge ROM memory (decimal or 0x hex)
```

### `file_offset` values

`file_offset` is the number of bytes to skip at the beginning of the **emulated game file**, not the emulator executable. It is independent of `rom_offset`, which selects the destination in cartridge ROM memory.

- Omit the key or use `auto` to retain the built-in behaviour: SNES files skip 512 bytes when their size indicates a copier header; all other systems start at byte zero.
- `file_offset = 0` explicitly disables automatic header removal.
- `file_offset = 512` or `file_offset = 0x200` always skips 512 bytes. Other unsigned decimal or hexadecimal byte counts may be specified, provided they are multiples of 512.
- Invalid, truncated, non-sector-aligned values and offsets at or beyond the end of the file prevent loading, as do empty or unreadable game files and files larger than 4 GiB minus one byte. The original game file is never modified.
- The shared flashcart loader requires source offsets aligned to 512 bytes on every flashcart. Other flashcart-specific loading restrictions still apply. A forced offset applies to every game using that emulator section, so use automatic detection for mixed headered/headerless SNES libraries.

### `save_type` values

| Value | Type |
|-------|------|
| 0 | None |
| 1 | EEPROM 4Kbit |
| 2 | EEPROM 16Kbit |
| 3 | SRAM 256Kbit |
| 4 | SRAM Banked |
| 5 | SRAM 1Mbit |
| 6 | FlashRAM 1Mbit |
| 7 | FlashRAM PKST2 |
