## File Browser

<!-- Could use a beauty screenshot here -->

The File Browser allows you to navigate and manage files on your N64 flashcart. Below are the key features and instructions on how to use the File Browser effectively.

### Features

- **File and folder navigation**: Browse through directories and files on your flashcart.
- **File operations**: Perform operations such as delete and show properties.
- **ROM integrity verification**: Compare a cartridge ROM against known reference checksums without modifying it.
- **File information**: View detailed information about each file, including size and date modified.
- **Load files**: Load files from the file system.
- **Extract files**: Extract files from ZIP archives.
- **Switching tabs**: Switch between the file browser, favorites and history tabs.
- **Hide (system) files and folders**: Hides specific files/folders from view. See [menu settings documentation](./32_menu_settings.md#show-hidden-files).

### Usage Instructions

<!-- Maybe all the Control pages could be merged into this section? -->

1. **Navigating Files**:
   - Use the directional `Up` and `Down` buttons (`C-Up` and `C-Down` for fast scrolling) to move through the list of files and directories.
   - Press the `A` Button to open a directory or load a supported file.

2. **Performing File Operations**:
   - Highlight the file or directory you want to operate on.
   - Press the `R` Button to open the operations menu.
   - Select the desired operation (delete, show properties, set as default, extract) and follow the on-screen prompts.

3. **Viewing Settings menu**:
   - Press the `Z` Button to display the menu.

4. **Switching tabs**:
   - Press the `C-Right` and `C-Left` Buttons to switch between the file browser, favorites and history tabs.

5. **Extract files**:
   - Press the `A` Button on a ZIP file to open the archive.
   - Navigate to the file you want to extract.
   - Press the `A` Button to open the file info and press `A` again to extract the file.

### Verify an N64 ROM

Highlight a standalone N64 ROM in the browser, press `R`, select **Show entry properties**, then press `A` to verify it. Press `B` to cancel or return to the properties screen.

Verification streams the entire file, normalizes the byte order from its header (big-endian, byte-swapped or little-endian), and compares its size, CRC32 and SHA-1 against the embedded No-Intro-derived reference table. It does not change the ROM, save data or boot configuration. ZIP members must first be extracted; disk images and other consoles are not supported.

- **Reference match**: The size and both full-file hashes match an entry in the database.
- **No reference match**: No exact match was found. This is not proof of damage; the file may be modified, homebrew, an unlisted revision, or have different padding.
- **Unsupported ROM format / Unable to read ROM**: The file could not be verified.

The result describes the data read during the last scan, not a live guarantee of the current file. Do not modify the ROM (including via USB) during verification. If it is replaced or changed afterward, press `B` and verify it again with `A`. The embedded database works offline. Physical hardware verification times depend on ROM size, CPU and SD card performance.

### Updating the ROM checksum reference database

The checked-in table in `src/menu/rom_checksums.inc` contains only size, CRC32 and SHA-1 metadata, not game data. The initial reference is derived from [Libretro's No-Intro N64 DAT](https://github.com/libretro/libretro-database/blob/master/metadat/no-intro/Nintendo%20-%20Nintendo%2064.dat), dated 2026.11.14 (Git blob `aeb6992b786168148dc34c40b90ce749517a9b86`), with attribution to [No-Intro](https://datomatic.no-intro.org/). See [No-Intro data usage terms](https://datomatic.no-intro.org/terms.html).

To update, obtain the official Nintendo 64 (BigEndian) XML DAT or Libretro's combined N64 DAT, then run from the repository root:

```sh
python3 tools/update_rom_checksums.py /path/to/n64.dat
python3 tools/update_rom_checksums.py /path/to/n64.dat --check
make -f tests/Makefile test-rom-integrity
```

The script only imports `.z64` records with valid size and both hashes, excludes explicitly flagged bad or missing dumps, deduplicates and sorts the data, and records source version and SHA-256 of the input. Review and commit the generated table; no network access is needed for normal builds. A reference match is not a guarantee of a particular dump's verification status. The existing header-based save/accessory compatibility database is unchanged.
