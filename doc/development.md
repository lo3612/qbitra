# Development and testing

## Source and version

Qbitra 0.1.1 is based on qBittorrent 5.3.0, tag `release-5.3.0` at
`9213075dd5f7b352208361c6a84c1c115efc898e`. Use the Qbitra `v0.1.1` tag or
`Qbitra-0.1.1-source.zip` for the release source.

`CMakeLists.txt` defines the version and `QBITRA_VERSION_SUFFIX`. These supply
the application version, Windows resources and generated `build-info.json`.
The 0.1.1 suffix is empty. Rerun CMake after changing version metadata.

`build-info.json` records the configure time, Git revision and working-tree
state. Without Git metadata, the revision is `unavailable` and the modified
state is `unknown`. A revision alone does not identify uncommitted changes;
use the source archive and checksums to identify a release delivery.

## Build

Requirements:

- A C++20 compiler and CMake 3.21 or newer.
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

## Test environment

The suite uses loopback HTTP fixtures and temporary settings to exercise API
compatibility, add workflows, RSS, search, reconnects, desktop integration,
translations, downloads and transfer models. These fixtures do not establish
compatibility with a live server.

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

Runtime validation has focused on Windows. macOS and Linux runtime acceptance,
operations against a user's real qBittorrent server, and sustained real-world
transfers remain unverified. Check supported old and new servers, HTTPS,
reverse proxy prefixes, network interruptions, language changes and different
DPI settings in the intended environment. The Windows release is unsigned.

See the [changelog](changelog.md#known-limitations) for release limitations and
[upstream parity](upstream-parity.md) for feature boundaries.
