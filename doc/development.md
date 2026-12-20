# Development and testing

## Source and version

Qbitra 0.1.3 (unreleased target) keeps two distinct upstream records:

- Historical source import: qBittorrent **5.3.0**, commit
  `9213075dd5f7b352208361c6a84c1c115efc898e`.
- Stable reference: qBittorrent **5.3.1** / WebAPI **2.16.2** from
  <https://github.com/qbittorrent/qBittorrent>, tag `release-5.3.1`, annotated
  tag object `a9c7d3a041c82b86d54e11a80f9ad481a1d8756d`, peeled commit
  `f3cfbccd42dc07e7aa174b525f6d6dfd2d0595a0`.

The reference guides selective remote-client adaptations; it neither replaces
the historical import nor means the full release was merged. Use
`Qbitra-0.1.3-source.zip` as the intended corresponding-source artifact name;
its publication and release acceptance are not established by this document.

`CMakeLists.txt` defines the Qbitra version and `QBITRA_VERSION_SUFFIX`. These
supply the application version, Windows resources and generated
`build-info.json`. The 0.1.3 suffix remains empty. The application version,
`--version`, Windows version resource, build information and Qbitra package
version in `Qbitra.spdx.json` must agree. Retained `QBT_VERSION*` definitions in
`src/base/version.h.in` describe the historical imported code, not the current
reference or connected server, and remain unchanged.

`cmake/upstream-reference.cmake` is the single CMake source for the historical
import and stable reference pins. Root CMake generates the shared header in the
build directory with the exact contract:

```cmake
configure_file(cmake/qbitra_upstream.h.in generated/qbitra_upstream.h @ONLY)
```

The header's `QBITRA_IMPORT_*`, `QBITRA_UPSTREAM_REPOSITORY` and
`QBITRA_REFERENCE_*` string macros use those CMake variables. Its
`QBITRA_CONFIGURED_AT` macro uses the existing UTC configure timestamp, shared
with `configuredAtUtc` in `build-info.json`. Rerun CMake after changing metadata.

`build-info.json` preserves all existing keys and types, including the
historical SHA string in `upstreamBaseline`. The new `historicalImport` object
records `version` and `commit`; `stableUpstreamReference` records `repository`,
`version`, `tag`, `tagObject`, `commit` and `webapiVersion`. The top-level
`version`, `sourceRevision`, `sourceDirty` and `configuredAtUtc` continue to
describe the Qbitra client build. `sourceDirty` remains a string, not a JSON
boolean. Without Git metadata, the revision is `unavailable` and the modified
state is `unknown`. A revision alone does not identify uncommitted changes;
use the source archive and checksums to identify a release delivery.

**Help > About > Build Information** displays these provenance records and
complete local build metadata. **Help > About > Compatibility** displays the
existing searchable WebAPI support page without changing its filters, counts,
tree or details. **Help > Server capabilities…** lists per-feature requirements
for the current connection, not live validation results. The
[upstream reference](upstream-reference.md) documents the supported legacy and
current adapter families and the separate research-only WebAPI 2.17 direction.

## Build

Requirements:

- A C++20 compiler and CMake 3.21 or newer.
- Python 3.11 or newer for required offline release-SBOM validation on every
  build, including builds with tests disabled, and for deployment/packaging.
- Qt 6.6 or newer, with Core, Network, Widgets and Svg, plus Qt Linguist's
  `lrelease` tool. Test builds also need Qt Test.
- For the Windows build script, MSVC C++ Build Tools, the Windows SDK and Ninja.
  Use a Qt SDK with the same architecture and compiler ABI.

### Windows

Run from the repository root. Set `QTDIR` to the Qt desktop SDK and make
`cmake` and `ninja` available on `PATH`:

```powershell
./tools/build.ps1 -BuildDirectory ../qbitra-build/out -BuildTests
ctest --test-dir ../qbitra-build/out --output-on-failure
```

The build script also accepts `-QtRoot`, `-SvgRoot`, `-LreleaseExecutable` and
`-NinjaExecutable` for explicit tool locations. Pass `-SvgRoot` when QtSvg is
installed separately. For the release Qt source and build configuration, see
[Qt source build](qt-source-build.md).

### Linux and macOS

Install the Qt modules listed above, CMake, Ninja and a C++20 compiler. Set
`QTDIR` to your Qt SDK prefix, then run from the repository root:

```sh
cmake -S . -B ../qbitra-build/out -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QTDIR" -DQBITRA_LRELEASE_EXECUTABLE="$QTDIR/bin/lrelease"
cmake --build ../qbitra-build/out --parallel 4
../qbitra-build/out/src/remote/Qbitra
```

If `lrelease` is installed elsewhere or has a different name, adjust
`QBITRA_LRELEASE_EXECUTABLE`. These CMake entry points are provided for source
builds; Linux and macOS runtime acceptance remains unverified, and release
packages for those platforms are not provided.

Tests are off by default. To include them in a direct CMake build, add
`-DBUILD_TESTING=ON` to the configure command and install Qt Test. Build, then
run `ctest --test-dir ../qbitra-build/out --output-on-failure`.

## License checks

From the source root, run the offline artwork and legal-source checks before
building or packaging:

```powershell
python -I tools/check_artwork_notices.py
python -I tests/remote/legal_source_checks.py
python -m reuse lint
```

Install the optional REUSE checker in a separate Python environment. On Windows,
use `reuse[charset-normalizer]` if libmagic is unavailable. The artwork checker
validates both collected notice copies; use `--write-notices` only after reviewing
any changes to the manifest and its evidence. REUSE validates licensing metadata,
not the legal provenance of a component.

`Qbitra.spdx.json` is a version-controlled, component-level SPDX 2.3 release
SBOM and the About window's source for component and license facts. Maintain it
with dependency or licensing changes, rather than regenerating it arbitrarily
at configuration time. `licenseDeclared` retains upstream alternatives;
`licenseConcluded` records the selected terms. `LicenseRef-*` extracted text
must match the authoritative documents verbatim. The display mapping supplies
localized labels and document links, not additional SPDX facts. Missing display
mappings fall back to the original SPDX fields; they must not hide components.

CMake requires Python 3.11 or newer at configuration time. The shared
`cmake/check-release-sbom.cmake` gate validates required resources and the release
SBOM on every build via `qbitra_translations`, even when CTest is not enabled.
Deployment and packaging also run the validator before producing artifacts.
Run the Python packaging entry point in isolated (`-I`) mode; deployment and
CMake invoke the validator in this mode.

When tests are enabled, CTest includes `legal_source_checks`. It covers SBOM
structure and agreement with REUSE, license texts, notices and runtime
manifests, including failure-injection cases. `desktop_checks` exercises
the About window's five pages, navigation, copying, translations and local error
states. Compile `src/remote/translations/qbitra_zh_CN.ts` with `lrelease` after
changing Qbitra UI text. Do not translate or rewrite the original English legal
and attribution documents; localized license explanations are informal.

`--verify-license-bundle DIRECTORY` compares deployed legal documents and
`Qbitra.spdx.json` with the embedded copies. The portable-package root and source
archive must contain the same SBOM bytes. This is an integrity contract, not a
legal clearance, online link check or release acceptance result. Missing or
inconsistent required material must fail build, test, deployment and packaging
checks. Runtime document failures must remain visible without disabling the
rest of the window.

Do not rewrite published tags or replace existing release assets to apply notice
fixes. Build corrected releases from reviewed source revisions and provide matching
source archives and checksums. Uncommitted test builds must retain their dirty
working-tree indicator.

## Test environment

The suite uses loopback HTTP fixtures and temporary settings to exercise API
compatibility, add workflows, RSS, search, reconnects, desktop integration,
translations, downloads and transfer models. These fixtures do not establish
compatibility with a live server.

Live qBittorrent acceptance assets are isolated under `../workspace/compatibility/`.
That directory stores representative Windows packages, local SHA-256 records,
the metadata-only Ubuntu torrent fixture and redacted JSON reports. The
standalone `live_compatibility_probe` uses Qbitra's real `Remote::Connection` and
is intentionally not a CTest test: run it only against an already isolated
server and a dedicated empty content directory. It never downloads the Ubuntu
payload. A package that cannot start is recorded as blocked/unverified, not as a
compatibility pass. Legacy support covers 3.2.x–3.3.x and 4.0.0–4.0.4 with
version-gated basic management; 3.1.x Digest/JSON is not implemented.

The build generates translation fixtures; CTest sets Qt runtime and plugin
paths. Keep the fixtures with their test executables. Layout captures are
written to `tests/remote/layout` inside the build directory.

GUI tests default to Qt's `offscreen` platform unless `QT_QPA_PLATFORM` is
already set. On Windows, the wrapper selects the native `windows` platform for
`cell_render_checks`, `add_layout_probe`, `preadd_rename_checks`,
`server_capabilities_checks` and the performance probes. These tests need an
interactive desktop.

## Performance probes

The two performance probes are built with the test suite but disabled in CTest
by default. Enable them in the existing build directory, then run their label:

```powershell
cmake -S . -B ../qbitra-build/out -DQBITRA_PERFORMANCE_TESTS=ON
cmake --build ../qbitra-build/out --parallel
ctest --test-dir ../qbitra-build/out -L performance --output-on-failure
```

For `live_transfer_performance_probe`, set `QBITRA_LIVE_SPEED_SORT=1` to enable
dynamic speed sorting. `QBITRA_LIVE_DURATION_MS` sets the duration of each mode
in milliseconds; the default is 6000. The probe uses 5,000 rows.

Run comparisons sequentially on the same idle machine. The probes report
timings without a hardware-dependent pass threshold. The sustained probe
excludes payload generation, network time and JSON parsing; its results do not
establish a frame-rate guarantee or real-server latency.

## Validation limits

Runtime validation has focused on Windows. Earlier isolated loopback
live-server probes are partial evidence: some representative versions passed
that bounded workflow, while others failed or were blocked. The prior 4.0.0,
4.0.4 and 4.1.4 runs failed file-priority readback and remain failed results.
They are not a pass-all compatibility matrix, a 5.3.1 acceptance result or proof
that all features work. Keep that evidence separate from the Qt HTTP fixtures
and record new live validation against the pinned 5.3.1 / WebAPI 2.16.2 reference
before changing release claims.

macOS and Linux runtime acceptance, operations against a user's real
qBittorrent server, and sustained real-world transfers remain unverified.
Check supported old and new servers, HTTPS, reverse proxy prefixes, network
interruptions, language changes and different DPI settings in the intended
environment. The Windows release is unsigned.

See the [changelog](changelog.md#known-limitations) for release limitations and
[upstream parity](upstream-parity.md) for feature boundaries.
