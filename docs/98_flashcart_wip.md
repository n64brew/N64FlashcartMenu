## Preparations for OTHER WiP flashcarts
- It is recommended to format the SD Card to FAT32 with the default cluster size.
- Download the latest [menu](https://github.com/n64brew/N64FlashcartMenu/releases/) file specific for your flashcart and place it in the expected location.
- Remove the Micro SD Card from your computer and insert it into the flashcart.

### EverDrive-64 - WiP - UNTESTED AND UNSUPPORTED - USE AT OWN RISK
Currently not supported, but work is in progress (See [PRs](https://github.com/n64brew/N64FlashcartMenu/pulls)).
> [!CAUTION]
> The menu may be able to load ROMs but cannot guarantee save functionality. Existing saves may be corrupted.

#### EverDrive-64 (V series)
The aim is to reach feature parity with [ED64-UnofficialOS](https://github.com/n64-tools/ED64-UnofficialOS-binaries) / [ED64-OfficialOS](https://krikzz.com/pub/support/everdrive-64/v2x-v3x/os-bin/).

* Download the `OS64.v64` ROM from the latest [action run - assets] and place it in the `/ED64` folder.

##### EverDrive-64 V3 with saves
The V3 has its own build, which is started by the official OS 3.06 and supports game saves. It has been tested on one cartridge.

* Keep the official `OS64.v64` (version 3.06) in the `/ED64` folder. It sets up the cartridge before the menu starts.
* Download the `autoexec.v64` ROM from the latest [action run - assets] and place it in the `/ED64` folder too. The official OS starts it automatically.
* To go back to the official menu, delete `/ED64/autoexec.v64` from the SD card.

> [!IMPORTANT]
> Use `autoexec.v64`, not `OS64.v64` or `N64FlashcartMenu.n64`. They contain the same menu, but the official OS reads settings from the ROM header, and saves only work with the settings in `autoexec.v64`.

> [!NOTE]
> The cartridge keeps the last game's save in its battery-backed memory, and the menu copies it to the SD card the next time it starts. Return to the menu before you remove the SD card. The previous version of the save is kept with `.bak` added to its name.

The menu shows and sets the cartridge's real-time clock. Games cannot use it, because it corrupts EEPROM saves while it is available to them.

#### EverDrive-64 (X series)
The aim is to reach feature parity with [OS](https://krikzz.com/pub/support/everdrive-64/x-series/OS/) for now.

* Download the `OS64.v64` ROM from the latest [PR action run - assets] and place it in the `/ED64` folder.

#### ED64P (clones)
The aim is to reach feature parity with [Altra64](https://github.com/networkfusion/altra64)

* Download the `OS64P.v64` ROM from the latest [PR action run - assets] and place it in the `/ED64P` folder.
