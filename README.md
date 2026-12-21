# Save states for the SummerCart64 (N64FlashcartMenu fork)

Developed by John Steinmeyer: a fork of Polprzewodnikowy's
[N64FlashcartMenu](https://github.com/Polprzewodnikowy/N64FlashcartMenu) 0.3.4 (AGPL-3.0) that adds save states,
a free camera on saved moments, a virtual Controller Pak, slow motion, screenshots and configurable hotkeys
for the SummerCart64.
Everything the stock menu does, it still does. Problems with the additions belong in this repository's issues,
not upstream's, with the first line of the Menu information screen (Start, then Menu
information) in the report.

[![Save states on original N64 hardware with the SummerCart64: the 1.2 video](docs/media/video.jpg)](https://www.youtube.com/watch?v=ZGR4FXc2xOI)

[Watch the 1.2 video (3 minutes)](https://www.youtube.com/watch?v=ZGR4FXc2xOI): screenshots, the per-game options, custom
hotkeys, the panel, swapping the Controller Pak mid-game and frame step, on the console. The
[1.0 video](https://www.youtube.com/watch?v=yBQcb5c4tq0) shows a load, slow motion, suspend and resume.

New in 2.0: save states for the 64 MB games, Conker's Bad Fur Day, Resident Evil 2 and
Pokemon Stadium 2. They fill the cartridge's memory, so their states go straight to the
SD card: a save takes about five seconds, a load about three. The menu also keeps up to
256 favorites in the order you set and 50 games in History, and the reset button can
restart the game you're playing instead of going to the menu. 1.9 brought FreeCam, a fix
for the faint stutter a load left in the sound of GoldenEye 007 and some other games, and
screenshots in the menu without the wait; 1.8 let the list of slots grow on the card as
you use it and fixed Set ROM to autoload; 1.7 set hotkeys for every game at once; 1.6
fixed the vertical jitter with the virtual pak on; 1.5 the freeze after a load that 1.2
to 1.4 could hit; 1.4 brought ROM autoload back; 1.3 the pak transfers and the live port
list. The [changelog](CHANGELOG.md) has the details.

What it adds:

- Save states. Hold L + R + D-pad Up in a game to save, L + R + D-pad Down to load,
  R + Z + Start for a slot panel with thumbnails, as many slots as the card has room
  for. States persist on the SD card.
  Nothing stays resident in the console's memory, so games that use the whole
  Expansion Pak work too. The 64 MB games save straight to the card.
- A virtual Controller Pak. A game that uses one gets a pak that lives on the SD
  card, whether or not a real one is plugged in. On by default for the games known
  to use one, in the port you pick, and it can be pulled out and put back from the
  panel mid-game, for games that want a Rumble Pak in that port at other times.
  Saves move between it and a real Controller Pak from the menu, single notes or
  whole paks, with the real pak backed up first.
- Suspend and resume. Suspend a game to a slot, switch the console off, and the
  next launch of that game picks up where you left it.
- Exit to menu. Back to the SC64 menu from inside a game, on the panel's Game page,
  with anything still on its way to the SD card written first.
- FreeCam. A free camera on any saved moment, or on the live game: the frozen frame
  redrawn by the console from wherever you point it, with zoom, roll, the HUD and fog
  switchable and a screenshot key; the game carries on when you leave.
- Slow motion and frame step, per game.
- Screenshots. A button of your choice writes the screen to the SD card as a PNG.
- Configurable hotkeys, for every game or per game.
- Homebrew too. Games built with libdragon get save states as well.
- Favorites and history. Up to 256 favorites, moved into the order you want and added
  straight from the file list; the last 50 games in History.
- A reset button that restarts the game. With Reset Button set to Restart game in the
  menu's settings, the console's reset button starts the game you're playing again,
  save states and all, instead of going back to the menu. It works in games with Save
  States, the virtual pak or a screenshot button on; other games go to the menu.
- ROM autoload. Set a game to boot straight from power-on, with everything above
  armed; Exit to menu on the panel gets you to the menu, and holding Start while
  switching on turns the autoload off.

FreeCam controls (C-right on a state in the slot panel opens it on that state, FreeCam here on the
panel's Game page on the live game):

| Key | What it does |
| --- | --- |
| Start | A screenshot of the view, saved like any other |
| Stick | Look around |
| C-up, C-down | Move forward, back |
| C-left, C-right | Move sideways |
| D-pad up, down | Move up, down |
| D-pad left | HUD layer off and on (health bars, text); some games keep part of theirs |
| D-pad right | Distance fog off and on |
| L held | Movement and look four times faster |
| Z held | Movement and look four times slower, for lining up a shot |
| R tapped | Far plane four times further out, and back: scenery the game cut off in the distance appears |
| R held, stick forward or back | Zoom in or out |
| R held, stick left or right | Roll: tilt the picture |
| R held + A | Resets the lens only: zoom, roll, far plane; the camera stays put |
| A | Resets everything back: camera, zoom, roll, far plane |
| B | Resumes the game from the state, as a normal load would |

It needs an Expansion Pak. It is developed and tested on an original NTSC N64 with NTSC
games; I have not tried a PAL console, the Analogue 3D or the M64. 281 of the 299 games
I've tried work:
[the compatibility list](docs/savestates.md#compatibility).

![A state loaded from the slot panel](docs/media/preview.gif)

- [Save states: setup, usage, compatibility, how it works](docs/savestates.md)
- Download `sc64menu.n64` from the Releases page, copy it to the root of the SD card,
  then switch Save States on per game in the ROM's options.

Not affiliated with or endorsed by Nintendo. This is a fork of the open-source
N64FlashcartMenu (AGPL-3.0); it ships no game data of any kind.

Everything below is the unchanged upstream README.

---

![Build](https://github.com/polprzewodnikowy/N64FlashcartMenu/actions/workflows/build.yml/badge.svg)
![GitHub Org's stars](https://img.shields.io/github/stars/Polprzewodnikowy/N64FlashcartMenu)
[![Average time to resolve an issue](http://isitmaintained.com/badge/resolution/Polprzewodnikowy/N64FlashcartMenu.svg)](http://isitmaintained.com/project/Polprzewodnikowy/N64FlashcartMenu "Average time to resolve an issue")
[![Percentage of issues still open](http://isitmaintained.com/badge/open/Polprzewodnikowy/N64FlashcartMenu.svg)](http://isitmaintained.com/project/Polprzewodnikowy/N64FlashcartMenu "Percentage of issues still open")
[![#yourfirstpr](https://img.shields.io/badge/first--timers--only-friendly-blue.svg)](https://github.com/Polprzewodnikowy/N64FlashcartMenu/blob/main/CONTRIBUTING.md)

# N64FlashcartMenu
An open source menu for N64 flashcarts that aims to support as many as possible.  
This menu is not affiliated with any particular flashcart and does not necessarily expose all possible firmware features.

> [!TIP]
> Help sponsor development [NetworkFusion on Ko-Fi](https://ko-fi.com/networkfusion). Or submit your Pull Request.

> [!TIP]
> New users are invited to read the latest [Documentation / User Guide](./docs/00_index.md).

## Flashcart Support
This menu aims to support as many N64 flashcarts as possible.  
The current state of support is:

### Supported
* SummerCart64
* 64Drive

### Help wanted (Work in Progress)
* EverDrive-64 (X and V series)
* DaisyDrive
* EverDrive-64 Pro series
* ED64P (clones)

### Not yet planned
* Doctor V64
* PicoCart


## Current (notable) menu features
* Fully Open Source.
* Loads all known N64 games, even if they are byteswapped.
* Fully emulates the 64DD and loads 64DD disks (SummerCart64 only).
* Emulator support (NES, SNES, GB, GBC, SMS, GG, CHF) ROMs.
* N64 ROM box art image support.
* Background image (PNG & JPEG) support.
* Comprehensive ROM save database (including homebrew headers).
* Comprehensive ROM information display.
* Real Time Clock support.
* Music player for MP3 & FLAC, with id metadata support.
* Menu background music & sound effects.
* N64 ROM fast reboot option (on reset).
* ROM history and favorites.  
* ROM Datel code editor.
* Zip archive browsing and file extraction.
* Controller Pak backup and restore (including individual notes).
* Game art image switching.
* N64 ROM patch (APS, IPS, BPS, xdelta) support.


## Aims
* Support as many N64 Flashcarts as possible.
* Be open source, using permissively licensed third-party libraries.
* Be testable in an emulated environment (Ares).
* Encourage active development from community members and N64 FlashCart owners.
* Support as many common mods and features as possible (flashcart dependent).


## Flashcart specific information

### SummerCart64
Download the latest `sc64menu.n64` file from the [releases](https://github.com/n64brew/N64FlashcartMenu/releases/) page, then put it in the root directory of your SD card.  
  
> [!TIP]
> A quick video tutorial can be found here:
>
> [![Video tutorial](https://img.youtube.com/vi/IGX0XXf0wgo/default.jpg)](https://www.youtube.com/shorts/IGX0XXf0wgo)


### 64drive
* Ensure the cart has the latest [firmware](https://64drive.retroactive.be/support.php) installed.
* Download the latest `menu.bin` file from the [releases](https://github.com/n64brew/N64FlashcartMenu/releases/) page, then put it in the root directory of your SD card.


# Contributors
The features in this project were made possible by the [contributors](https://github.com/n64brew/N64FlashcartMenu/graphs/contributors).

# License
This project is released under the [GNU AFFERO GENERAL PUBLIC LICENSE](LICENSE.md) as compatible with all other dependent project licenses.  
Other compatible or commercial license options may be available upon request with permissions of the original `N64FlashcartMenu` project authors / maintainers.  
* [Mateusz Faderewski / Polprzewodnikowy](https://github.com/Polprzewodnikowy)
* [Robin Jones / NetworkFusion](https://github.com/networkfusion)

# Open source software and licenses used
## Libraries
* [libdragon](https://github.com/n64brew/libdragon/tree/preview) - [UNLICENSE License](https://github.com/n64brew/libdragon/blob/preview/LICENSE.md)
* [libspng](https://github.com/randy408/libspng) - [BSD 2-Clause License](https://github.com/randy408/libspng/blob/master/LICENSE)
* [TJpgDec](https://elm-chan.org/fsw/tjpgd/) - [ChaN permissive license](https://elm-chan.org/fsw/tjpgd/en/appnote.html)
* [minimp3](https://github.com/lieff/minimp3) - [CC0 1.0 Universal](https://github.com/lieff/minimp3/blob/master/LICENSE)
* [miniz](https://github.com/richgel999/miniz) - [MIT License](https://github.com/richgel999/miniz/blob/master/LICENSE)
* [dr_flac](https://github.com/mackron/dr_libs) - [MIT License](https://github.com/mackron/dr_libs/blob/master/LICENSE)

## Sounds
See [License](https://pixabay.com/en/service/license-summary/) for the following sounds:
* [Cursor sound](https://pixabay.com/en/sound-effects/click-buttons-ui-menu-sounds-effects-button-7-203601/) by Skyscraper_seven (Free to use)
* [Actions (Enter, Back) sound](https://pixabay.com/en/sound-effects/menu-button-user-interface-pack-190041/) by Liecio (Free to use)
* [Error sound](https://pixabay.com/en/sound-effects/error-call-to-attention-129258/) by Universfield (Free to use)

See [License](https://creativecommons.org/licenses/by/4.0/) for the following sounds:
* [Flying Dreams](https://www.playonloop.com/2017-music-loops/flying-dreams/) POL-flying-dreams-short
* [Warm Waves](https://www.playonloop.com/2011-music-loops/warm-waves/) POL-warm-waves-short
* [Blue Horizon](https://www.playonloop.com/2010-music-loops/blue-horizon/) by PlayOnLoop.com - POL-blue-horizon-short
* [White Stones](https://www.playonloop.com/2010-music-loops/white-stones/) by PlayOnLoop.com - POL-white-stones-short

## Emulators
* [neon64v2](https://github.com/hcs64/neon64v2) by *hcs64* - [ISC License](https://github.com/hcs64/neon64v2/blob/master/LICENSE.txt)
* [sodium64](https://github.com/Hydr8gon/sodium64) by *Hydr8gon* - [GPL-3.0 License](https://github.com/Hydr8gon/sodium64/blob/master/LICENSE)
* [gb64](https://github.com/lambertjamesd/gb64) by *lambertjamesd* - [MIT License](https://github.com/lambertjamesd/gb64/blob/master/LICENSE)
* [smsPlus64](https://github.com/fhoedemakers/smsplus64) by *fhoedmakers* - [GPL-3.0 License](https://github.com/fhoedemakers/smsplus64/blob/main/LICENSE)
* [Press-F-Ultra](https://github.com/celerizer/Press-F-Ultra) by *celerizer* - [MIT License](https://github.com/celerizer/Press-F-Ultra/blob/master/LICENSE)

## Fonts
* [Firple](https://github.com/negset/Firple) by *negset* - (SIL Open Font License 1.1)
