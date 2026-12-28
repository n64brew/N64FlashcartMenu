# Transfer Pak backups

The Transfer Pak backup utility reads the ROM, save RAM and supported
real-time clock registers of Game Boy or Game Boy Color cartridges connected
to an original Nintendo 64 controller. It requires a supported flashcart with
a mounted, writable SD card and does not require an Expansion Pak.

## Use

1. With the console off, insert the game cartridge into a Transfer Pak and
   connect it to a controller.
2. Start the menu and open the File Browser's settings/context menu, then
   choose **Transfer Pak backups**.
3. Select controller port 1–4 with Left or Right. Press A to inspect the
   cartridge. L/Z switches between backup settings and cartridge details,
   including header type, revision, region, publisher code, CGB/SGB support
   and checksums. Start inspects the cartridge again.
4. Use Up/Down to select all available data, ROM only, save RAM only, or
   RTC only. Unavailable modes are skipped. R toggles optional full ROM
   read-back verification. Press A to start the selected backup.
5. The progress display shows effective transfer speed and an estimated
   time remaining. Press B during a backup to cancel it.
6. Find completed backups in `sd:/tpak_dumps/`. Files from the same
   operation share a basename containing the sanitized cartridge title,
   global ROM checksum, console date/time (if plausible), and an incrementing
   suffix. If the clock cannot supply a plausible date, use `UNDATED` instead.
   Set the console clock correctly if accurate backup dates matter.

Do not move the controller, accessory, cartridge or SD card during a backup.
Large ROMs can take a long time; full ROM verification reads the cartridge
twice and may approximately double the time. Speed and ETA are approximate
effective backup rates, not raw Joybus throughput.

## Output files

| Extension | Contents |
| --- | --- |
| `.gb` / `.gbc` | Complete ROM |
| `.sav` | Raw cartridge save RAM |
| `.rtc.bin` | Five latched MBC3 RTC register bytes |
| `.checksums.txt` | Byte count, CRC32, SHA-256 for each data file; console backup start time and ROM verification status |

The RTC file stores seconds, minutes, hours, day counter low byte, then day
counter high byte (including halt and carry flags), in register order
0x08–0x0C. This is a raw clock snapshot captured during the RTC phase, not
an emulator-specific RTC file or an absolute date. It does not detect the
cartridge battery's voltage or compensate for time elapsed after capture.
The manifest is published last to indicate a completed backup set.

## Supported cartridge configurations

| Mapper | ROM maximum | RAM maximum |
| --- | ---: | ---: |
| ROM only / ROM+RAM | 32 KiB | 8 KiB |
| MBC1 | 2 MiB | 32 KiB (8 KiB on larger ROMs) |
| MBC2 | 256 KiB | 512 four-bit cells |
| MBC3 | 2 MiB | 32 KiB |
| MBC5 | 8 MiB | 128 KiB (64 KiB with rumble) |

MBC2 saves use one byte per four-bit cell (low nibble). MBC3 RTC backups
are supported for cartridge types 0x0F and 0x10, including RTC-only
cartridges. MBC1M multicarts, MBC30, MBC6, MBC7, Game Boy Camera,
other special mappers and Game Boy Advance cartridges are outside the scope
of this feature. Unsupported or inconsistent headers are rejected.

## Backup safeguards

- Only mapper control registers are written to select banks, latch RTC and
  enable/disable RAM; no cartridge save or RTC data is written.
- The header checksum is validated, and the cartridge identity is checked
  before and after dumping. ROM global checksums must match the header;
  modified cartridges with invalid global checksums may be rejected.
- Save chunks and latched RTC register values are read twice and compared
  (ignoring undefined MBC2 high bits).
- Optional ROM verification compares a second cartridge read byte-for-byte
  with the SD file. CRC32 and SHA-256 are computed from the streamed backup
  data and can also be checked independently on a computer.
- Joybus block transfer errors, cartridge removal/reset, SD errors and
  cancellations discard incomplete backups.
- Files are created exclusively under temporary `.part` extensions and
  renamed only after all selected outputs have passed checks and closed
  successfully. Existing backups are never replaced. Failed operations
  attempt to roll back their own files; multi-file publication is not
  power-loss atomic. If power is lost or the SD card is removed, incomplete
  sets or `.part` files may remain. Check for the matching manifest.
- The utility attempts to power down the Transfer Pak when an operation
  finishes, retrying failed shutdown commands up to three total attempts.
  If shutdown still fails, the original error and a shutdown warning are
  shown; power off the console before removing the accessory.

The cartridge banking implementation follows the
[Game Boy Pan Docs](https://gbdev.io/pandocs/). Back up cartridges you own
and are authorized to copy. Save restoration is not implemented.

## Hardware verification checklist

- [ ] Inspect each controller port with and without a Transfer Pak/cartridge.
- [ ] Compare ROM files with known-good checksums for each supported mapper,
      including MBC1's special bank boundaries and MBC5 ROMs above 4 MiB.
- [ ] Compare save and RTC backups with an independent dumper, including
      MBC2, banked SRAM, RTC-only and RTC+RAM carts; verify original data
      is unchanged.
- [ ] Verify combined and individual backups, optional ROM read-back,
      manifest checksums, timestamp collisions, and unset clock behavior.
- [ ] Verify cancellation, removal, SD-full handling, repeated backups,
      checksum failures, and cleanup of temporary files.
- [ ] Verify that changing from an RTC/save-capable cartridge to a ROM-only
      cartridge resets an unavailable backup mode; verify shutdown failure
      warnings after cancellation or inspection errors.
- [ ] Test on both 4 MiB and 8 MiB systems and representative flashcarts.
