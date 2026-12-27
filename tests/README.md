# Tests

Run these commands from the repository root, using the project's normal
development environment with its submodules initialized:

```sh
make -f tests/Makefile test
make -f tests/Makefile test-sanitize
```

The host tests use a C compiler and Make. The sanitizer target also enables
AddressSanitizer and UndefinedBehaviorSanitizer. These are available in the
project's build container; no console, USB utilities, or additional packages
are needed. Test binaries go in `build/tests/`.

The suites cover ROM information, ED64 Pro transport, startup and shutdown,
storage and loading, RTC, and 64DD loading. Individual targets are available for
`test-rom-info`, `test-rtc`, and `test-cart-load-dd`; append `-sanitize` to run
with sanitizers.
`test-ed64-pro` runs all current suites, including debug and release startup
tests and an injected write failure.

[ED64 Pro hardware tests](ed64_pro/README.md) use the normal libdragon toolchain,
an SD card, and the console. Their results appear on screen.

Keep shared tests and build settings here, reusable SDK stubs in `stubs/`, and
cartridge-specific sources and build rules in a cartridge subdirectory such
as `ed64_pro/`.

## CI checks

Pull requests always report the existing `build-menu` and `docs-build` jobs.
Documentation-only changes skip the ROM and host tests; host-test-only changes
skip the ROM and documentation builds. Unrecognized changes, pushes, releases,
and manual runs use the full checks. Regression tests for this selection,
artifact validation and documentation caching run with:

```sh
python3 -m unittest discover -s tests -p 'test_ci_helpers.py'
```

Successful ROM builds include `SHA256SUMS` in the standard build artifact, with
paths relative to the repository root. All flashcart copies must match
the shared ROM byte-for-byte.

The canonical repository's documentation container cache is refreshed when
its configuration changes on main (or by manually running the cache workflow).
For anonymous pulls from fork PRs, the GHCR package
`n64flashcartmenu-docbuilder-devcontainer` must be publicly readable; maintainers
can configure this once after the first publication. A missing cache falls back
to a normal build. Trusted deployment runs also cache raw historical docs by
tag commit and generator versions; the latest documentation and version links
are always regenerated.

DocFX is installed in the documentation image at the tested version defined
by `DOCFX_VERSION` in `Dockerfile.docbuilder`. Update that version deliberately
when upgrading DocFX; the change refreshes the image and historical cache.

Workflow changes trigger a separate actionlint check. Build summaries report
host test, container preparation, ROM compilation and documentation generation
times, along with intentionally skipped checks. Documentation summaries also
report historical cache hits, misses and rebuilt versions.

The documentation workflow validates generated local HTML links, resource URLs,
and fragment anchors without contacting external websites. Broken local links
are reported as warnings until the existing documentation has been audited;
missing version selector files or version entry points fail the build. Run
`python3 .github/scripts/docs/check-links.py _site --strict` to fail on all
reported local link problems.

Historical cache entries also depend on the installed .NET SDK and runtimes,
npm, machine architecture, Debian packages, and Playwright Chromium binaries.
The latest documentation is built first so its PDF browser is available to
fingerprint; if the fingerprint cannot be established, archived sites rebuild.

Historical documentation caches use native Zstandard-compressed tar archives
when the Python runtime supports both packing and unpacking them (Python 3.14
or later with Zstandard available); older Python versions continue to use ZIP.
An archive checksum is verified before extraction, and invalid or incomplete
caches are rebuilt. The link checker reuses local file lookups across pages
and query strings while still validating each distinct HTML fragment.
CI treats Python deprecation warnings in the helper regression suite as errors.
