## Cheats (Gameshark, etc.)

> [!WARNING]
> **THIS FEATURE IS EXPERIMENTAL**

The N64FlashcartMenu has underlying support for the cheat code types made popular by the peripherals:
- GameShark
- Action Replay

Another product by Blaze, called the Xploder64/Xplorer64 also existed in some regions, but these codes are unlikely to work (yet).

> [!CAUTION]
> It is not advised to connect a physical cheat cartridge in conjunction with most flashcarts.

> [!WARNING]
> The N64FlashcartMenu can only support cheat codes based on Datel carts when **also** using an Expansion Pak. Codes will not be loaded when the Expansion Pak is not found.

Caveats:
- Requires an Expansion Pak to actually apply/use cheats when launching a ROM (editing cheat files in the Datel Code Editor doesn't require one).
- Codes that require a button to pressed are not yet supported (TODO: possible with the SC64, requires hook).
- `DE` codes are ignored.
- Games that were developed using the Reality Development Kit (libdragon) SDK are not yet supported.
- The maximum number of cheat codes that will work is dependent on the available space in the N64 RAM (especially with game ROM's that use an Expansion Pak), exceeding them may cause unwanted side effects.
 - Whilst an experimental feature, the UI is currently hardcoded to limit the amount of codes to 64 (keeping it low allows us to collect caveats). This will be increased once enough feedback is collected.
- The cheat engine is subtly different from an actual GameShark and ED64 implementation so working enable and cheat codes may vary.

### Enable Cheats
Install a shared cheat pack or place a cheat file alongside the ROM (see below), then from the ROM info screen, press `R` and set `Use Cheats` to `Enabled`. The cheat file is loaded automatically from then on; visiting the Datel Code Editor is optional.

![MM ROM info](./images/rom-info-NZSE.png "MM ROM info")  

When cheats are `Enabled` and at least one enabled cheat code was found (and an Expansion Pak is present), pressing `A` to launch the ROM shows a quick choice between launching with or without the cheats applied, letting you decide per launch without having to change the setting each time.

#### Datel Code Editor
When within the ROM info screen, Press `R` and load the `Datel Code Editor`. Adjust the cheat codes as needed then press `A` to `Apply ROM with these cheats`.

![MM Datel Code Editor](./images/datel-code-editor-NZSE.png "MM Datel Code Editor")  

> [!WARNING]
> Changes applied to a ROM with `A` remain in memory only. Press `L` or `Z` and confirm to save them to storage.

Cheat files can also be opened directly from the file browser: selecting one opens it in the Datel Code Editor for viewing/editing. In this standalone mode, `A` or `L|Z` prompts to save the opened file instead of applying cheats to a ROM, and `B` returns to the browser.


#### Datel Cheat Files

> [!TIP]
> A good reference for cheat codes is: https://gamehacking.org and downloading ED64 text files, though note that usage may vary, as these may have been "corrupted" by the ability to use them in an in-accurate emulator.

Cheat files can be installed centrally or alongside an individual ROM. Both use the same `.datel` text format.

**Shared cheat packs:** place files in `menu/cheats/` on the same storage volume as the menu, using the following filename convention:

```text
GAME-REV-CRC1CRC2.datel
```

- `GAME`: the four-character ROM header game code, including the region/market letter (uppercase ASCII letters and digits).
- `REV`: the two-digit hexadecimal ROM revision byte.
- `CRC1CRC2`: the two eight-digit hexadecimal header checksums, in order, with no separator.

For example, a hypothetical ROM with game code `NABE`, revision `00`, CRC1 `12345678` and CRC2 `9ABCDEF0` uses `sd:/menu/cheats/NABE-00-123456789ABCDEF0.datel`. The ROM's filename, directory and supported byte order do not affect the match. Pack authors should derive these values from the ROM header rather than a whole-file CRC32.

**Lookup order:**

1. A sibling file with the same basename as the selected ROM and its extension replaced with `.datel` (for example, `game.z64` uses `game.datel`). Unrelated `.datel` files in the directory are not loaded.
2. An exact header-identified file in `menu/cheats/`, if the sibling is absent.
3. No cheats if neither exists.

An empty sibling file intentionally suppresses shared cheats. A malformed or unreadable file is not silently replaced by a lower-priority list. There is no regionless, revisionless or title-based fallback. ROMs without a usable header identity can still use sibling files. Header checksums are not a guarantee that a ROM hack or patch has unchanged game code; verify codes against the actual ROM.

The ROM info screen shows the source (Shared, Local or None), the enabled/available code count and the per-ROM On/Off setting, even before cheats are enabled, when an Expansion Pak is installed. A failed lookup is displayed as a load error. The editor also shows its current source and enabled/available count.

In the ROM-associated editor, `A` (Apply to ROM) applies the current list in memory only. Saving with `L|Z` and confirming, or confirming Copy to local override from the `R` options menu, writes the sibling file, not the shared pack. To edit a shared pack file itself, open it explicitly from the browser. Existing per-ROM cheat enable settings, launch confirmation and Expansion Pak requirements are unchanged. On builds supporting startup autoload, only ROM-local cheat files are applied during unattended startup. Shared packs require a manual launch confirmation; to use a shared list for autoload, explicitly copy it to a ROM-local override.

In the editor, press `R` for additional options:

- **Reload from storage**: confirm to discard unsaved edits and load the current file using the usual lookup order. A failed ROM-associated reload clears the active list rather than applying stale codes.
- **Copy to local override**: copy the current shared list, including any in-memory edits and disabled codes, into a sibling file. Refuses to replace an existing local file.
- **Export to shared pack**: write the current list to a new exact-header-identified file in `menu/cheats/` (creating the directories if needed). Refuses to replace an existing pack file. This does not remove an existing local override or change which source is active.

Saves are staged in a temporary file before replacing the destination. If a storage error interrupts replacement and the menu cannot restore the original file, the original is retained as a backup file for manual recovery. If the original cheat file is missing while its backup still exists, the ROM info screen displays `Recover .bak` and does not load a different list. Inspect and recover any leftover backup or temporary files before retrying a save; the menu will not overwrite them. Normally these files are named `<name>.datel.bak` and `<name>.datel.tmp` (or `<name>.cht.bak` and `<name>.cht.tmp` for standalone CHT files). For filenames too long to append the suffix, the editor instead uses `<name>.d.bak` and `<name>.d.tmp` for DATEL files, or `<name>.cbk` and `<name>.ctm` for CHT files. To recover a backup, verify its contents and rename it back to the original `.datel` or `.cht` filename without overwriting an existing file.

Standalone editing supports reload but not ROM-specific copying or exporting. The copy and export operations serialize codes and their descriptions, not original comment lines.

The files use the following content format (as aligned to text files made popular by the ED64):
(one cheat per line).
- An unsigned hexadecimal address (up to 32 bits) followed by whitespace and an unsigned hexadecimal value (up to 16 bits). Use eight-digit addresses and four-digit values for the conventional format; shorter or zero-padded fields and optional `0x` prefixes are also accepted.
- An optional description can be added after the value (separated by whitespace).
- A line that starts with `#` or `;` or `//` will be ignored as a comment (though will be lost if saved from the editor).
- A line that starts with `:` (followed by a space) and then a valid cheat will be loaded, but disabled.
- Lines using unsupported cheat syntax or more than 64 valid cheat codes are not treated as valid cheat files and will not be loaded or silently overwritten from the Datel Code Editor.

> [!TIP]
> All codes in the file are active by default. Use the Datel Code Editor to disable individual cheats (or prefix the line with `:` (followed by a space) in the file).

> [!WARNING]
> Incorrectly formatted files may cause unknown side effects.

e.g. For Majoras Mask (USA):
```text
F1096820 2400 Activator
FF000220 0000
811F05AA FFFF Complete Bomber's Notebook
811F05AC FFFF
811F05AE FFFF
811F05B0 FFFF
810F6C3C 2400 Disable 3-day Timer
811EF6B6 FFFF Enable All Owl Statues
810A6A0E 6A40 Get Items From Anywhere
```

e.g. For Super Mario 64:
```text
8033B21D 0064 Super mario 64 infinite lives
80207723 0001 120 stars part 1
8020770B 00C7 120 stars part 2
50001101 0000 120 stars part 3
8020770C 00FF 120 stars part 4
```

e.g. For Paper Mario
```text
F106D650 2400 Enable Code (Must Be On)
8110DD9C 03E7 Infinite Max Coins 
50000601 0000 Infinite Max HP + FP 
8010DD91 0063
8110E01E 0007 Have All Star Spirits 
8010DD99 0063 Max Level 
8010DDA0 0063 Max Star Points 
8010DD98 007F Max Badge Points 
8010DD9F 00A0 Max Star Pieces
8010E0BD 00A0
50000C08 0000 Have All Members in your party
8010DDAC 0001
8010DD91 0002 Have Hammer (Level 3)
8010DD90 0002 Have Jump Boots (Level 3)
8010DDA0 0000 No Star Points (0) (If Games hangs at level up, enable this cheat and don't disable it whatsoever!)
D0071337 0020 Press L Button  For Moon Jump
8010DAF4 0043
8110E020 0707 Infinite Star Power
```

### Desktop cheat pack utility

The utility (Python 3.9 or later, standard library only) in `tools/cheat_pack.py` helps pack authors derive filenames, validate pack files and migrate existing ROM-local cheats. It reads only the header of each matching ROM and supports all three common N64 byte orders.

```sh
python3 tools/cheat_pack.py name /path/to/game.z64
python3 tools/cheat_pack.py validate /path/to/menu/cheats
python3 tools/cheat_pack.py build /path/to/roms /path/to/output --dry-run
python3 tools/cheat_pack.py build /path/to/roms /path/to/output
```

The output directory must be outside the source ROM directory. The build command searches recursively for sibling `.datel` files, reports unmatched files, deduplicates equivalent parsed lists with the same header identity (ignoring line endings, comments, and hex casing while preserving code order, enable state, and descriptions), and rejects conflicting lists or ambiguous sibling ROM identities. It preserves source files byte-for-byte and never overwrites an existing destination. A dry run reports the plan without creating files. Each output file is staged and published only after writing succeeds; on POSIX systems, use an output filesystem supporting hard links (such as a local desktop drive). Filesystems without a safe no-overwrite publication operation fail rather than risk partial or overwritten packs. Install the output files on the SD card as follows:

1. Copy each pack into `menu/cheats/` using a temporary name (for example, append `.tmp` to its final `.datel` name).
2. Verify that the copied file is byte-for-byte identical to the generated file (use a binary comparison or compare a SHA-256 hash of the source and copy).
3. Rename the verified file to its canonical `.datel` name only when the final destination does not already exist. Safely eject the SD card after the writes complete.

Do not copy directly to the final filename: a transfer interrupted on a complete code line can leave a syntactically valid but incomplete cheat list. The menu checks the structure of installed files, not their completeness against the desktop output. Discard or recopy any interrupted temporary files rather than renaming them.

Validation checks canonical filenames, usable checksums, unsigned hexadecimal address/value pairs within the 32-bit/16-bit limits (including shorter or zero-padded fields, optional hexadecimal prefixes, and C whitespace separators), the 128 KiB file limit and 64-code limit. Long descriptions are reported as warnings (the editor stores at most 31 bytes). Validation is structural only; it does not guarantee that codes are safe or compatible with a specific ROM.

### Current community reported issues
These issues have been reported as differences when comparing a real GS device (or proved working on an ED64):
 - Exceeding 12 cheats in Majoras Mask will cause issues (Requires better Enable Code?!).
 - Exceeding 15 cheats in DK64 will cause issues (Requires better Enable Code?!).
 - F-Zero X when using the DD expansion kit (due to unloading of cheats).
 - Xeno Crisis cheats do not work (this game was based on later versions of libDragon and is incompatible due to ipl3 clearing RDRAM).
 - AeroGauge (EUR) no damage hangs the game on impact.

