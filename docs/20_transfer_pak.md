# Transfer Pak backups

The Transfer Pak backup utility reads the ROM and save RAM of Game Boy or
Game Boy Color cartridges connected to an original Nintendo 64 controller.
It requires a supported flashcart with a mounted, writable SD card and does
not require an Expansion Pak.

## Use

1. With the console off, insert the game cartridge into a Transfer Pak and
   connect it to a controller.
2. Start the menu and open the File Browser's settings/context menu, then
   choose **Transfer Pak backups**.
3. Select controller port 1–4 with Left or Right. Press A to inspect the
   cartridge. The title, mapper, ROM size, RAM size and battery/RTC flags
   are displayed if the header is valid and supported.
4. Press A to back up the ROM, R to back up save RAM (if available), or L/Z
   to inspect again. Press B during a backup to cancel it.
5. Find the finished backup in `sd:/tpak_dumps/`. ROM files use `.gb` or
   `.gbc`; raw cartridge RAM uses `.sav`. Filenames include a sanitized
   cartridge title, ROM global checksum value and an incrementing suffix.

Do not move the controller, accessory, cartridge or SD card during a backup.
Large ROMs can take a long time; the progress indicator reflects the
bytes copied, not an estimated completion time.

## Supported cartridge configurations

| Mapper | ROM maximum | RAM maximum |
| --- | ---: | ---: |
| ROM only / ROM+RAM | 32 KiB | 8 KiB |
| MBC1 | 2 MiB | 32 KiB (8 KiB on larger ROMs) |
| MBC2 | 256 KiB | 512 four-bit cells |
| MBC3 | 2 MiB | 32 KiB |
| MBC5 | 8 MiB | 128 KiB (64 KiB with rumble) |

MBC2 saves use one byte per four-bit cell (low nibble). MBC3 RTC registers
are **not** backed up, so games with real-time clock data may require a
separate clock backup. MBC1M multicarts, MBC30, MBC6, MBC7, Game Boy Camera,
other special mappers and Game Boy Advance cartridges are outside the scope
of this feature. Unsupported or inconsistent headers are rejected.

## Backup safeguards

- Only mapper control registers are written to select banks and enable/
  disable RAM; no cartridge save or RTC data is written.
- The header checksum is validated, and the cartridge identity is checked
  before and after dumping. ROM global checksums must match the header;
  modified cartridges with invalid global checksums may be rejected.
- Save chunks are read twice and compared (ignoring undefined MBC2 high bits).
- Joybus block transfer errors, cartridge removal/reset, SD errors and
  cancellations discard incomplete backups.
- Files are created exclusively under a temporary `.part` extension and
  renamed to a completed extension only after the checks and file close
  succeed. Existing backups are never replaced. If power is lost or the
  SD card is removed, an incomplete `.part` may remain; delete it manually.
- The Transfer Pak is powered down when the utility finishes an operation.

The cartridge banking implementation follows the
[Game Boy Pan Docs](https://gbdev.io/pandocs/). Back up cartridges you own
and are authorized to copy. Save restoration is not implemented.

## Hardware verification checklist

- [ ] Inspect each controller port with and without a Transfer Pak/cartridge.
- [ ] Compare ROM files with known-good checksums for each supported mapper,
      including MBC1's special bank boundaries and MBC5 ROMs above 4 MiB.
- [ ] Compare save backups byte-for-byte with an independent dumper, including
      MBC2 and banked SRAM; verify that the original save is unchanged.
- [ ] Verify cancellation, removal, SD-full handling, repeated backups,
      checksum failures, and cleanup of temporary files.
- [ ] Test on both 4 MiB and 8 MiB systems and representative flashcarts.
