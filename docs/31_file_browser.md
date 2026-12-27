## File Browser

<!-- Could use a beauty screenshot here -->

The File Browser allows you to navigate and manage files on your N64 flashcart. Below are the key features and instructions on how to use the File Browser effectively.

### Features

- **File and folder navigation**: Browse through directories and files on your flashcart.
- **ROM search**: Find N64 ROMs by filename in the current folder.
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

### Searching for ROMs

Highlight any entry in a normal folder, press **R**, then **A** to choose **Search ROMs in this folder** (the first Options item).

- Use the D-Pad or analog stick to move around the keyboard, **A** to add a character, **R** to erase the last character and **L/Z** to clear the entire query.
- The number of matches and the first four matching filenames update as you type. Separate search words with spaces to match them anywhere in the filename, in any order (for example, `USA Mario`). Common separators such as spaces, hyphens, underscores, apostrophes and periods are ignored within matching terms (for example, `STARFOX` matches `Star Fox 64`). Punctuation-only terms match literally.
- Press **Start** to show the matches. An empty query lists all N64 ROMs currently visible in the folder in their normal order. Nonempty queries prioritize exact title matches (ignoring extensions and trailing parenthesized/bracketed tags), then title prefixes, then other matches. Ties preserve the browser order. Matching filename portions are highlighted in yellow in previews and results.
- Use Up/Down to browse the results (C-Up/C-Down for fast scrolling), then **A** to open the selected ROM through the normal ROM information/loading flow.
- Press **B** in the results to edit the query, or **L/Z** to cancel the search. **B** on the keyboard returns to the normal browser. Reopening search in the same folder recalls the last query; navigating to a different folder clears it.
- Press **B** from ROM information to resume the same search results and selected game, provided the browser list has not changed.

The search uses case-insensitive ASCII filename matching (including the file extension), supports up to 32 characters, and searches only N64 ROMs in the current folder, not subfolders, ZIP contents, other file types, or ROM metadata. Canceling leaves the browser selection unchanged. Selecting a result updates the original browser selection. A directory reload (for example, after a USB file-management command or editing a ROM configuration) closes the search, including suspended results, to avoid stale indices. Reopening search rebuilds the results from the current folder listing. Search does not modify files or settings.
