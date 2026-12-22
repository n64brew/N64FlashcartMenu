## Initial Setup of an SD Card

### First steps
Insert the (Micro) SD card to your PC and ensure it is properly formatted to be compatible with your flashcart.

#### Preparations for SC64

> [!CAUTION]
> Install the battery correctly, most issues encountered are due to the positive battery terminals being bent due to forced insertion.
> A quick video tutorial on correct insertion can be found here:  
> [![Video tutorial](https://img.youtube.com/vi/LV5Aj_P3U_E/default.jpg)](https://www.youtube.com/shorts/LV5Aj_P3U_E)

> [!TIP]
> Most (Micro) SD cards are factory formatted to FAT32 or EXFAT with MBR partition and don't require re-formatting.

- Download the latest `sc64menu.n64` file from the [releases](https://github.com/n64brew/N64FlashcartMenu/releases/) page, then place it in the root directory of your Micro SD card.
- Place your ROM files on the Micro SD card, **in any folder except the root directory `menu` folder**.
- Remove the Micro SD Card from your computer and insert it into the SC64. 

#### Preparations for EverDrive-64 Pro

> [!WARNING]
> EverDrive-64 Pro support is experimental. Review the known limitations and
> [follow-up issue](https://github.com/n64brew/N64FlashcartMenu/issues/506)
> before relying on it for normal use.

- Use firmware `26.1014` or newer.
- Download `menu.n64` from a [release](https://github.com/n64brew/N64FlashcartMenu/releases/) that includes EverDrive-64 Pro support, then copy it to `/ed64/menu.n64` on your Micro SD card. Until such a release is available, use the `N64FlashcartMenu` artifact from a successful [Actions build](https://github.com/n64brew/N64FlashcartMenu/actions/workflows/build.yml) of a branch containing Pro support. Older releases do not contain this backend.
- Place your ROM files on the Micro SD card, **in any folder except the root directory `ed64` folder**.
- Remove the Micro SD Card from your computer and insert it into the ED64 Pro.

> [!IMPORTANT]
> Use active USB tools only with the console powered off or in the stock Pro menu.

Automatic CIC/region configuration and save handoff are implemented. RTC and
native [64DD disk loading](17_64dd.md) are experimental and still require
further hardware qualification. Fast reboot and USB debugging are not
implemented.

The tested configuration is an original NTSC-U console with an 8 MiB Expansion Pak; intermittent menu preview/startup faults with a 4 MiB Jumper Pak remain unresolved.

ROM and save paths use [CP437](https://en.wikipedia.org/wiki/Code_page_437), with existing [8.3 aliases](https://en.wikipedia.org/wiki/8.3_filename) for unsupported characters. Paths without usable aliases are rejected before launch.

### Advanced Steps
Advanced steps are optional, which adds additional capabilities.

> [!TIP]
> Files and folders with the "hidden" property, will also be hidden in the menu by default.

#### Add Boxart support
See the [Boxart](./19_gamepak_boxart.md) page.

#### Add Emulator support
See the [Emulators](./18_emulators.md) page.

#### Add 64DD Disk support
See the [64DD](./17_64dd.md) page.

### So what could the layout of the SD card look like?
```plaintext
SD:\
│
├── sc64menu.n64
│
│
├── menu\
│   │
│   ├── metadata\
│   │    ├── N\G\E\E\boxart_front.png
│   │    ├── N\G\E\E\boxart_back.png
│   │    ├── N\G\E\E\metadata.ini
│   │    ├── N\G\E\description.txt
│   │    └── homebrew\myromname\boxart_front.png
│   │
│   ├── 64ddipl\
│   │    ├── NDDE0.n64
│   │    ├── NDDJ2.n64
│   │    └── NDXJ0.n64
│   │    
│   └── emulators\
│        ├── neon64bu.rom
│        ├── sodium64.z64
│        ├── gb.v64
│        ├── gbc.v64
│        ├── smsPlus64.z64
│        └── Press-F.z64
│
├── (a rom).z64
├── (a rom).n64
├── (some folder with ROMs)\
        │   └── (some folder with ROMs)\
        |       └── (some supported ROM files)
        │
        ├── (some supported ROM files)
        |
        └── (some folder with 64DD disk images)\
            └── (some 64DD disk images)
```


## Save Files
All save files (whether `FlashRam`, `SRAM` or `EEPROM`) will be read from a `/saves` folder located **in the same directory as the ROM** 
and they must share the same file name, but use the `.sav` extension. `.sav` files will be created and modified whenever a ROM file saves to 
the "cartridge save memory".

```plaintext
├── (some folder with ROMs)\
    ├── a_rom.z64
    ├── b_rom_whatever.n64
    └── saves\
        ├── a_rom.sav
        └── b_rom_whatever.sav
```

### Transferring saves from an ED64 or emulator
If you are transferring a file from a different flashcart, such as the ED64, or an emulator you must change the file extension to `sav`. 
For example, a save file called `Glover (USA).eep` should have its extension changed to `Glover (USA).sav` to work with N64FlashcartMenu.

> [!CAUTION]
> Saves created with certain emulator versions, or created for a different ROM version (as in revisions of the same game), or region (as in between NTSC and PAL versions of a same game) may be incompatible.

Dependent on the original save, you may need to correct the byte order and/or pad/trim the files to their expected size:

> [!TIP]
> Use a tool such as [Ninjiteu's N64SaveConverter](https://github.com/Ninjiteu/N64SaveConverter).
> Certain files may need parsing multiple times.

### Recommended Action
- Make sure you regularly back up important files from the SD Card to your computer to avoid accidental loss.
