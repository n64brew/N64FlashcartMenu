## File Browser

<!-- Could use a beauty screenshot here -->

The File Browser allows you to navigate and manage files on your N64 flashcart. Below are the key features and instructions on how to use the File Browser effectively.

### Features

- **File and folder navigation**: Browse through directories and files on your flashcart.
- **File operations**: Perform operations such as delete and show properties.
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

### Favorite folders

Highlight a directory in the file browser and press `R`, then choose **Add to favorites**. The folder appears in the existing Favorites tab alongside ROMs, disks and patches, marked with `[DIR]` and its full SD-card-relative path. Press `A` to open a favorite folder directly, or `R` to remove the shortcut without deleting the directory.

Favorites support up to 32 items in total (games and folders combined). Use Up/Down to scroll or C-Up/C-Down to move a page at a time. Adding an existing favorite does not create another copy, and a full list will not overwrite existing favorites. A missing folder stays listed until you remove it; opening it reports an error without changing the current browser directory. ZIP archive entries cannot be favorited as folders.

Existing favorites are loaded from `menu/history.ini`; additional slots are stored in its `favorite_extra` section. Older menu versions do not understand folder entries or the expanded list, so back up this file before downgrading.

Before downgrading, restart the current menu with writable storage and confirm that recovery has completed. If `menu/history.ini.txn` still exists, do not boot an older version until the pending recovery is resolved. If you already downgraded while recovery was pending, the new menu preserves both an unrecognized primary and its backup instead of automatically overwriting either. History and Favorites remain read-only until the conflict is resolved.

To resolve a conflict, power off, copy `history.ini`, `history.ini.bak`, and `history.ini.txn` (if present) to a separate location on your computer, and choose which history file to retain. To keep the primary, move the backup and transaction marker off the SD card. To recover the backup, move the primary off the SD card while leaving the backup and transaction marker in place, then restart the current menu. Keep the copied files in case you need to recover entries from either version.

History entries are skipped if any game, disk, or patch path is longer than 255 bytes, including the base ROM path when one is required. This does not prevent launching the game or saving other History and Favorites entries.

Failed additions display a dialog on the current screen; press `A` or `B` to close it without losing your selection. If the menu cannot read or recover its history file, History and Favorites are read-only. Check the storage and any pending recovery files, then restart the menu to retry. If both a favorite-folder jump and restoration of the prior location fail, the Favorites tab reports both failures.
