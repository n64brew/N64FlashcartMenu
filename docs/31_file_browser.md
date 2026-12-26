## File Browser

<!-- Could use a beauty screenshot here -->

The File Browser allows you to navigate and manage files on your N64 flashcart. Below are the key features and instructions on how to use the File Browser effectively.

### Features

- **File and folder navigation**: Browse through directories and files on your flashcart.
- **File operations**: Perform operations such as delete and show properties.
- **File information**: View detailed information about each file, including size and date modified.
- **Load files**: Load files from the file system.
- **Extract files**: Extract files from ZIP archives.
- **Player filtering**: Find N64 ROMs that support a selected number of local players.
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
   - Press the `Start` Button to display the settings menu.

4. **Switching tabs**:
   - Press the `C-Right` and `C-Left` Buttons to switch between the file browser, favorites and history tabs.

5. **Extract files**:
   - Press the `A` Button on a ZIP file to open the archive.
   - Navigate to the file you want to extract.
   - Press the `A` Button to open the file info and press `A` again to extract the file.


### Multiplayer player filter

Press `L` or `Z` in a regular directory to open the player filter. Choose **2 or more players**, **3 or more players**, **4 players**, or **Match connected controllers** (at least two N64-style controllers must be connected). The selected threshold is based on the number of controllers when the option is selected.

The filter uses the existing ROM metadata's `num-players` value (1–4). For example, a sidecar named `My Game.metadata.ini` for `My Game.z64` can contain:

```ini
[meta]
num-players=4
```

Shared metadata and ZIP/embedded ROM metadata are also supported. A ROM with missing or invalid player-count metadata appears in **Unknown player count**, not in a multiplayer result. A maximum player count does not specify which modes support that many players.

Filtering checks ROMs within the current folder, not recursively. Subfolders stay visible for navigation. Other file types (including ZIP archives) are hidden while a filter is active. Press `B` while the scan runs to cancel and show all files, or choose **All files (clear filter)** at any time from the player filter menu. Filters are temporary and do not modify ROMs, saves, or folders. The existing Jumper Pak directory limit still applies.
