## Menu information
![N64FlashcartMenu menu information](./images/menu-information.png "N64FlashcartMenu menu information")  
> [!NOTE]
> The three-tab information display is available in newer menu versions. Older versions show Menu, Flashcart, and N64 information as separate entries in the Settings menu.

This information display has three tabs. Use `D-Pad Left` and `D-Pad Right` to switch between Menu Credits, Flashcart Information, and N64 Information.

### Menu Credits
This tab shows the menu version, build date, developer credits, and licensing information. Press `L` or `Z` to see the open-source libraries used by the menu.

### Flashcart Information
This tab shows information about the flashcart, including its firmware version and supported features. The information shown depends on the flashcart in use.
![Screenshot of the Flashcart information screen](./images/sc64-flashcart-information.png "Screenshot of the Flashcart information screen")
When diagnostic readings are available, the menu shows an `L` / `Z` action hint. Press either button to view the readings provided by that flashcart, such as button state, input or battery voltage, temperature, and cart-specific values.

### N64 Information
![Example N64 system information](./images/system-information.png "Example N64 system information")
This tab shows information about the N64 console, including the Expansion Pak, Controller Pak ports and accessories, console region, and whether a physical 64DD is attached.

### Controller Test

From the N64 Information tab, press `L` or `Z` to open Controller Test. All four ports are displayed simultaneously, including connected devices and detected accessories.

- Press individual buttons or combinations to see the corresponding labels light up. Move each analog stick to see its live X/Y coordinates and position on the plot.
- Rotate the stick through its full travel, then release it to inspect its range and resting position. Minimum and maximum readings are observed during the session, not a calibration or a pass/fail judgment. Reopening the utility or reconnecting a controller resets the observed range.
- Press `L` and `R` together on a rumble-capable controller to request a half-second rumble pulse. Release the chord before repeating. This tests whether you can feel rumble; the menu cannot measure the motor's physical response.
- Hold `Start` for one second on any supported controller to return to N64 Information. Ordinary button presses do not trigger menu navigation.

The primary target is N64-style controllers. GameCube controllers connected through a compatible adapter show mapped N64 inputs; the extra GameCube buttons and analog triggers are not part of this test. Mouse and other unsupported devices are identified but not tested.

#### Read-only Controller Pak diagnostics

With a Controller Pak inserted, press `A` and `B` together on that controller to scan it. Release the chord and repeat after completion to refresh. Each port has independent results. Only one 256-byte page is read per displayed frame across all active scans, so checking several Paks takes longer without blocking normal button testing for the entire scan.

- The scanner attempts to read all 32 KiB of bank zero. Read errors are reported separately from filesystem metadata findings.
- Standard single-bank Paks are checked for readable ID and allocation tables, checksum consistency, valid occupied note chains, and lost or overlapping allocations. A clean result shows used/free blocks (123 total) and occupied note slots (16 total). A warning means redundant metadata differs or reserved fields are unusual, but the selected allocation data passed the structural checks. A warning uses the primary valid allocation table when both copies are valid; the reported usage may differ from the other copy.
- Multi-bank Paks are identified from their stored metadata; only bank zero is read. Total multi-bank capacity and filesystem integrity are not checked. Unsupported/corrupt metadata does not produce guessed free-space counts.
- Results are snapshots, not a guarantee of save contents or future hardware reliability. Reconnecting a controller, removing its accessory, or exiting the utility clears its results. Rescan after swapping Paks.

No save memory is written, formatted, repaired or mounted by the diagnostic. The scanner deliberately avoids SDK bank probing and filesystem repair/check routines that may perform temporary writes on damaged Paks. Bank selection may issue an accessory control-register command. No individual game save checksum or writeability test is performed.
