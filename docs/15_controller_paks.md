## Controller Paks
This feature still relies on a controller PAK being "plugged in" to a physical controller (port). The N64 hardware **CANNOT** emulate it from a flashcart.
## Shadow Controller Paks

> [!WARNING]
> Shadow Controller Pak support is experimental. Keep an independent physical
> Controller Pak backup before enabling it.

The menu can keep one shadow Controller Pak image per game ID on the SD card.
Enable **Shadow Controller Pak** in Settings. The Controller Pak in physical
Controller 1 is used for the workflow and is
backed up before launch, replaced by the game's shadow image, and restored
when the menu starts again.

Because the feature is optional, a ROM can still be launched if Controller 1
has no Controller Pak. The menu warns before launch; confirming launches that
ROM without Shadow Controller Pak for that launch only.

Shadow images are stored under `sd:/cpak_saves/shadow/`. A full image is used
instead of matching individual notes because Controller Pak note IDs do not
always correspond to the ROM's four-character game ID. Safe game IDs are used
directly as filenames; other four-byte IDs are encoded as hexadecimal.

If the menu detects an interrupted session, it retains the recovery state and
does not clear it until the physical Controller Pak has been backed up and
restored successfully. Recovery checks the Controller Pak's serial and will not
modify a replacement Pak. Reinsert the physical Controller Pak used for the
interrupted session and press A to retry recovery. Dismissing the error only
opens an explicit abandonment warning: confirming discards this Shadow
Controller Pak session, while backing out keeps recovery pending. Paks with the fixed generic serial
used by older libdragon formats must be repaired in the Controller Pak Manager
before Shadow Controller Pak can be enabled; Shadow preparation will not modify
the physical Pak serial automatically.

Startup may take longer when a Shadow Controller Pak transaction needs to be
recovered. The delay increases if the physical Controller Pak is slow to
respond, for example because of corroded, dirty, or poor controller contacts.

This is currently a Shadow Controller Pak backup/restore workflow for a physical
Controller Pak; it does not emulate a fifth joybus accessory. A true virtual
accessory would require hardware or firmware support and must be designed
separately without deriving note association from ROM game codes.

The N64FlashcartMenu has a Controller Pak Manager accessed from the `Start` button within the main file browser.
If the Pak has a fixed legacy serial from an old libdragon formatter, the
manager displays a warning. Use `R` and select **Repair legacy serial** to
replace only the ID sectors without changing notes or save data.

> [!CAUTION]
> Mileage may vary when hot swapping paks without exiting and re-entering the screen (and may contain incorrect content), and/or re-powering the console.

Features:
- Full pak backup and restore (saved to `SD:/cpak_saves/`).
- Partial pak ('note') backup and restore (saved to `SD:/cpak_saves/notes/`).
- Full Pak restore preserves a valid existing non-generic Pak identity.

> [!NOTE]
> Note backup filenames may contain `%XX` sequences (e.g. `%2A` for `*`) when the original note name includes characters that are invalid in FAT filenames.
> These sequences are always decoded on restore so the note is written back to the Controller Pak with its original name.

### Controller Pak Manager
Use the Controller Pak Manager (opened from the browser's `Start` menu) to manage the Controller Pak in the selected controller port.

- Use `C or D-Pad Left` and `C or D-Pad Right` to switch controller tabs.
- Use `C or D-Pad Up` and `C or D-Pad Down` to select a note.
- Press `A` to back up the selected note.
- Press `L` or `Z` to back up the whole Controller Pak.
- Press `R` to open options for deleting notes (entry specific), formatting, and restoring.

#### Restoring saves
To restore full backups or individual notes, browse to the saved file (usually contained within `SD:/cpak_saves/`) and follow the menu instructions.


For Game Boy cartridge ROM and save backups, see [Transfer Pak backups](./20_transfer_pak.md).
