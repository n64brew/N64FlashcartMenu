## ROM Patches (Hacks, Fan Translations, etc.)

> [!TIP]
> The preferred workflow is to patch ROMs offline before copying them to the flashcart. You can use various offline and online utilities such as the [hack64 online patcher](https://hack64.net/tools/patcher.php).

> [!WARNING]
> ROM patch support is experimental. Large patches or unusual format variants may fail or take a considerable amount of time to apply.

> [!NOTE]
> Many ROM hacks require an Expansion Pak even when the base ROM's detected metadata does not indicate one. Always check the patch author's hardware requirements. The menu warning is based on ROM metadata and may not reflect requirements introduced by the patch.

Select an IPS, BPS, UPS, N64 APS, or xdelta/VCDIFF patch in the browser, then choose the base N64 ROM. Review the patch and ROM names, then choose `A: Apply and boot`. The patch is applied to the ROM in flashcart memory; the original ROM file is not modified and no patched-ROM file is created unless requested. Each format checks the patch structures and checksums or source identity that it supports before boot, but those checks cannot prove that every structurally valid patch was made for the selected ROM revision and region.

> [!WARNING]
> Some patch formats do not identify the exact source ROM strongly enough to prove that it is the intended game version or region. An IPS patch with a structurally valid but wrong base ROM, for example, can still produce a damaged image that boots with no video. If a patched game remains on a blank screen, verify the patch author's required ROM revision, region, filename, and byte order, then retry with the correct base ROM.

### Keep a fully patched ROM

After selecting the base ROM, press `R: Options` and choose `Apply, copy ROM to SD, and boot`. This applies the patch once and writes the completed ROM beside the patch file using the name `<patch-name>-<stable-hash><source-ROM-extension>`. The stable hash keeps exports from different base-ROM and patch paths separate.

The completed file is a normal ROM and can subsequently be launched directly, without applying the patch again. Before patching starts, the menu checks SD capacity and preallocates the full output file so a later short write cannot silently produce a partial ROM. Incomplete exports are removed if the process fails.

An exported ROM may also get a matching INI when a later normal launch cannot reproduce the effective boot settings from its header. For example, an unknown patched game ID may need its inherited save type written explicitly.

Patched games use a `.sav` filename containing both the patch name and the same stable ROM+patch path hash, keeping different patch/base-ROM combinations and unpatched games separate. When the saves-folder option is enabled, these files are stored in the patch file's `saves` directory. A save file is created only when the patched ROM uses a save type; unknown patched game IDs inherit the base ROM's save type and feature metadata.

Successful patched launches are shown in History with both the patch and base-ROM paths. After selecting a base ROM, `R: Options` can add that complete pair to Favorites. Selecting either entry restores the patch and base ROM together.

### ROM overrides for a patch

Some patches change ROM hardware settings or boot requirements. Use `R: Options` on the patch screen to configure:

- CIC type
- Save type
- TV type
- Clear RDRAM before boot

These settings are stored in an INI beside the patch with the same stem, for example `Goldfinger64_1_0.ini`. The equivalent manual format uses `[custom_boot]` keys named `save_type`, `cic_type`, and `tv_type`, plus the root-level key `clear_rdram_enabled`.

Patch settings can be edited before or after selecting the base ROM. Unspecified values inherit the base ROM and resulting patched-header configuration. Selecting `Automatic` removes a patch-specific CIC/save/TV override and restores the inherited value. `Apply, copy ROM to SD, and boot` and `Add to favorites` appear only after a base ROM has been selected.

When copying a patched ROM to SD, the menu writes only the export-side INI settings needed for that standalone ROM to boot with the same effective configuration. A sidecar is omitted when the exported header already provides everything needed.

> [!NOTE]
> Patch support accepts uncompressed VCDIFF/xdelta streams using the standard code table. Generate compatible xdelta3 patches with `xdelta3 -e -Snone -s source.rom target.rom patch.xdelta`. Xdelta streams with custom code tables or secondary compression are rejected because supporting those decoders would exceed the Jumper Pak memory budget. GBA APS files are not supported.
> VCDIFF/xdelta currently requires a big-endian source ROM; byte-swapped `.v64` sources are rejected to avoid mixed byte order. The decoded target must contain either a supported big-endian or byte-swapped N64 header.

> [!WARNING]
> Applying large or checksum-validated patches can take a considerable amount of time. On SummerCart64, a large tested xdelta patch took roughly one minute and a 22 MiB BPS patch took roughly three minutes. Duration varies with ROM and patch size, patch action count, and flashcart model. Progress for a single-window xdelta patch can remain at 5% until that window finishes decoding, so the bar may appear paused. Export adds a full-file SD preallocation stage and a final write stage. Do not power off the console while checking, applying, or saving.
