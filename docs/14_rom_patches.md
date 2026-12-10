## ROM Patches (Hacks, Fan Translations, etc.)

> [!TIP]
> The preferred workflow is to patch ROMs offline before copying them to the flashcart. You can use various offline and online utilities such as the [hack64 online patcher](https://hack64.net/tools/patcher.php).

> [!WARNING]
> ROM patch support is experimental. Large patches or unusual format variants may fail or take a considerable amount of time to apply.

Select an IPS, BPS, UPS, N64 APS, or xdelta/VCDIFF patch in the browser, then choose the base N64 ROM. Review the patch and ROM names, then choose `A: Apply and boot`. The patch is applied to the ROM in flashcart memory; the original ROM file is not modified and no patched-ROM file is created unless requested. Each format checks the patch structures and checksums or source identity that it supports before boot, but those checks cannot prove that every structurally valid patch was made for the selected ROM revision and region.

> [!WARNING]
> Some patch formats do not identify the exact source ROM strongly enough to prove that it is the intended game version or region. An IPS patch with a structurally valid but wrong base ROM, for example, can still produce a damaged image that boots with no video. If a patched game remains on a blank screen, verify the patch author's required ROM revision, region, filename, and byte order, then retry with the correct base ROM.

After selecting the base ROM, `R: Options` includes `Apply, copy ROM to SD, and boot`. The menu preflights the patch and checks SD capacity, then preallocates the full output file before overwriting the cart ROM. It writes the completed ROM beside the patch using `<patch-name>-<stable-hash><source-ROM-extension>`, and then boots it. The file can subsequently be launched as a normal ROM without repeating the patch process. Copy failures remove the incomplete file.

Patched games use a `.sav` filename containing both the patch name and the same stable ROM+patch path hash, keeping different patch/base-ROM combinations and unpatched games separate. When the saves-folder option is enabled, these files are stored in the patch file's `saves` directory. A save file is created only when the patched ROM uses a save type; unknown patched game IDs inherit the base ROM's save type and feature metadata.

Successful patched launches are shown in History with both the patch and base-ROM paths. After selecting a base ROM, `R: Options` can add that complete pair to Favorites. Selecting either entry restores the patch and base ROM together.

To override detected settings for a patch, use `R: Options` on the patch screen, or place an INI file beside the patch with the same stem (for example, `Goldfinger64_1_0.ini`). The patch INI supports the same `[custom_boot]` keys as ROM INI files: `save_type`, `cic_type`, and `tv_type`, plus root-level `clear_rdram_enabled`. The patch configuration can be changed before a base ROM is selected; `Apply, copy ROM to SD, and boot` and `Add to favorites` appear after a base ROM has been selected. Unspecified values continue to use the base-ROM/patched-header configuration.

> [!NOTE]
> Patch support accepts uncompressed VCDIFF/xdelta streams using the standard code table. Generate compatible xdelta3 patches with `xdelta3 -e -Snone -s source.rom target.rom patch.xdelta`. Xdelta streams with custom code tables or secondary compression are rejected because supporting those decoders would exceed the Jumper Pak memory budget. GBA APS files are not supported.
> VCDIFF/xdelta currently requires a big-endian source ROM; byte-swapped `.v64` sources are rejected to avoid mixed byte order. The decoded target must contain either a supported big-endian or byte-swapped N64 header.

> [!WARNING]
> Applying large or checksum-validated patches can take a considerable amount of time. On SummerCart64, a large tested xdelta patch took roughly one minute and a 22 MiB BPS patch took roughly three minutes. Duration varies with ROM and patch size, patch action count, and flashcart model. Progress for a single-window xdelta patch can remain at 5% until that window finishes decoding, so the bar may appear paused. Export adds a full-file SD preallocation stage and a final write stage. Do not power off the console while checking, applying, or saving.
