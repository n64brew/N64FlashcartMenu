## ROM Patches (Hacks, Fan Translations, etc.)

> [!TIP]
> The preferred workflow is to patch ROMs offline before copying them to the flashcart. You can use various offline and online utilities such as the [hack64 online patcher](https://hack64.net/tools/patcher.php).

> [!WARNING]
> ROM patch support is experimental. Large patches or unusual format variants may fail or take a considerable amount of time to apply.

Select an IPS, BPS, UPS, N64 APS, or xdelta/VCDIFF patch in the browser, then choose the N64 ROM to patch. Review the patch and ROM names, then choose `Apply and boot`. The patch is applied to the ROM in flashcart memory; the original ROM file is not modified and no patched-ROM cache is written to the SD card. BPS and UPS checksums are verified before and after applying the patch.

Patched games use a save filename containing both the patch name and a stable ROM+patch path hash, keeping different patch/base-ROM combinations and unpatched games separate. When the saves folder option is enabled, these files are stored in the patch file's `saves` directory.

To override detected settings for a patch, press `R: Options` on the patch confirmation screen, or place an INI file beside it with the same stem (for example, `Goldfinger64_1_0.ini`). The patch INI supports the same `[custom_boot]` keys as ROM INI files: `save_type`, `cic_type`, and `tv_type`, plus the root-level `clear_rdram_enabled` setting. Values not present in the patch INI continue to use the base-ROM/header configuration.

> [!NOTE]
> Patch support accepts uncompressed VCDIFF/xdelta streams using the standard code table. Generate compatible xdelta3 patches with `xdelta3 -e -Snone -s source.rom target.rom patch.xdelta`. Xdelta streams with custom code tables or secondary compression are rejected because supporting those decoders would exceed the Jumper Pak memory budget. GBA APS files are not supported.
> VCDIFF/xdelta currently requires a big-endian source ROM; byte-swapped `.v64` sources are rejected to avoid mixed byte order. The decoded target must contain either a supported big-endian or byte-swapped N64 header.

> [!WARNING]
> Applying large or checksum-validated patches can take a considerable amount of time. In testing, a 22 MiB BPS patch took roughly three minutes on SummerCart64. Duration varies with ROM and patch size, the number of patch actions, and flashcart model. Progress for a single-window xdelta patch can remain at 5% until that window finishes decoding, so the bar may appear paused. Do not power off the console during this step.
