## File Browser

<!-- Could use a beauty screenshot here -->

The File Browser allows you to navigate and manage files on your N64 flashcart. Below are the key features and instructions on how to use the File Browser effectively.

### Features

- **File and folder navigation**: Browse through directories and files on your flashcart.
- **File operations**: Perform operations such as delete and show properties.
- **File information**: View detailed information about each file, including size and date modified.
- **Load files**: Load files from the file system.
- **Extract files**: Extract files from ZIP archives.
- **Switching tabs**: Switch between the file browser, history, favorites and bookmarks tabs.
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
   - Press the `C-Right` and `C-Left` Buttons to switch between the file browser, history, favorites and bookmarks tabs.

5. **Extract files**:
   - Press the `A` Button on a ZIP file to open the archive.
   - Navigate to the file you want to extract.
   - Press the `A` Button to open the file info and press `A` again to extract the file.


### Folder bookmarks

The Bookmarks tab provides up to eight persistent shortcuts to directories on the SD card. These are separate from game favorites and do not move or rename any files.

- Open a folder, then choose `R` → **Bookmark current directory**, or switch to the Bookmarks tab and press `L` or `Z`. The latter also works in empty folders.
- Use the left/right directional buttons to switch between Files, History, Favorites and Bookmarks. From Files, left opens Bookmarks directly.
- Highlight a bookmark with Up/Down and press `A` to jump directly to that directory. Press `R` to remove the shortcut; the folder and its contents are not deleted.
- A moved or deleted folder remains listed until you remove its bookmark, and attempting to open it reports that it is missing without changing the current browser directory.
- ZIP archive contents cannot be bookmarked. Duplicate folders are ignored and a full list does not overwrite older bookmarks.

Bookmarks are saved in `menu/bookmarks.ini` as root-relative paths (up to 254 bytes). Optional custom labels can be edited on a PC by adding or changing the corresponding `name_N` key (up to 63 bytes), for example:

```ini
[bookmarks]
path_0 = /Games/N64
name_0 = N64 Retail Games
path_1 = /Homebrew
name_1 = Homebrew
```

Without a custom label, the last directory component is displayed. For changes made on a PC, restart the menu to reload the list. Bookmarks are stored separately from `history.ini`.
