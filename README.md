<p align="center">
  <img src="src/remote/qbitra.svg" alt="Qbitra logo" width="96" height="96">
</p>

<h1 align="center">Qbitra</h1>

<p align="center">A native Qt desktop client for remote qBittorrent servers</p>

<p align="center">
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/version-0.1.1-blue" alt="Release version 0.1.1"></a>
  <a href="COPYING"><img src="https://img.shields.io/badge/Qbitra%20code-GPL--3.0--or--later-blue" alt="Qbitra code: GPL-3.0-or-later"></a>
</p>

<p align="center">
  <a href="https://github.com/lo3612/qbitra">Source</a> ·
  <a href="https://github.com/lo3612/qbitra/releases">Releases</a> ·
  <a href="doc/distribution.md">Distribution and licenses</a>
</p>

Qbitra manages an existing qBittorrent server through its WebAPI. It brings saved
connections, torrent controls and server settings into a Qt Widgets desktop
interface, with English and Simplified Chinese support.

The current approved release is **0.1.1**, promoted from
**0.1.1-dev.20261202.6** on **2026-12-02**. Local release approval and packaging
do not publish a GitHub Release or create a tag. See the
[development notes](doc/development.md) and [change log](doc/changelog.md) for
fixes, regression checks and known limitations.

This build follows a project-wide source audit, removes inactive local-engine
branches and unused interfaces, shares validation and lookup logic, and fixes
remote paths, sorting, status refresh and other edge cases.

Downloads, seeding, RSS automation and torrent creation run on the connected
server. Save paths and watched folders also refer to that server. Qbitra does
not run a local torrent engine.

On WebAPI 2.14.0+, preview one torrent before adding and press **F2** on a file
or folder to configure its name. Qbitra adds it stopped, verifies the new task
and each renamed path, then applies the selected start state without changing
the info-hash. **Help → Server capabilities…** documents 108 useful capabilities
and boundaries across the supported 4.x/5.x server families, including version
requirements, themed icons, usage and configuration limits.

![Qbitra 0.1.0: current dark interface with torrent list, connection controls and torrent details](doc/images/gui.png)

*Qbitra 0.1.0 interface on Windows, using synthetic demo transfers and a local
demo server. The screenshot contains no real download history or credentials.*

## Contents

[Features](#features) · [Install](#install) · [Connect](#connect) ·
[Build from source](#build-from-source) · [Compatibility](#compatibility) ·
[Distribution](#distribution) · [Contributing](#contributing) · [License](#license)

## Features

- Save multiple server profiles and switch connections from the connection bar.
- Manage torrents, categories, tags, trackers and peers, with transfer details
  and speed history in the same window.
- On WebAPI 2.6.2+, filter and select several server tags when adding torrent
  files or links, while retaining manually entered tag names.
- Browse server search results, manage search plugins and RSS rules, and
  reopen existing torrent creation tasks where the connected WebAPI supports
  those operations.
- Download completed torrent content to this computer, query free space at
  a server path, and export .torrent metadata for selected transfers.
- Use HTTP or HTTPS connections, including reverse proxies with a path prefix.
- Choose English or Simplified Chinese, configure the interface, and use the
  default Fusion style with a dark color scheme.
- Read bundled licenses and third-party notices offline in **Help → About**.

## Install

The project's [Releases page](https://github.com/lo3612/qbitra/releases)
is the download location for published builds. The Windows x64 package for this
version is named `Qbitra-0.1.1-windows-x64.zip`.

1. Install Microsoft's [x64 Visual C++ Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe).
2. Extract `Qbitra-0.1.1-windows-x64.zip` into a folder.
3. Open `Qbitra.exe`. Keep its DLLs, plugins and resources beside it.

The Windows package is portable and does not include an installer. The current
EXE is unsigned; its Windows file properties include the Qbitra product name
and version. Release downloads include a `SHA256SUMS` checksum file.

## Connect

Enable **Web UI** in your qBittorrent server's settings and confirm that you can
sign in through a browser. Then open Qbitra and choose **Add…** in the connection
manager.

Enter a profile name, host, port and credentials. Enter only the hostname or IP
address in **Host**; configure HTTPS and the WebUI path in their separate fields.
For example, a server at `https://seedbox.example.org/qbt` uses:

| Field | Value |
| --- | --- |
| Host | `seedbox.example.org` |
| Port | `443` |
| HTTPS | Enabled |
| WebUI path | `/qbt` |

Choose **Save and connect**. Once connected, add a torrent file or magnet link.
Authentication options depend on the server; use its username and password, or
an API key when supported.

![Qbitra 0.1.0 connection manager with four example profiles](doc/images/connections.png)

*Qbitra 0.1.0 connection manager with synthetic profiles and example addresses.*

Right-click a saved connection to edit it, make it the default, or delete it.
Use the server menu in the main window's connection bar to switch profiles or
return to the connection manager.

Interface options are available in **Tools → Options → Behavior**. Appearance,
column widths and other interface preferences are local to Qbitra; torrent
settings and file operations apply to the connected server.

To install an additional language, place a compiled `qbitra_<locale>.qm`
catalog in the `translations` directory next to the executable. An optional
`qtbase_<locale>.qm` in the same directory translates Qt's standard dialogs.
Select the language in Behavior and restart Qbitra to apply it.

### Customize the interface theme

In **Options → Behavior**, open **Customize UI Theme** to edit colors and icons
for light and dark modes. Palette entries with no override inherit the current
Qt style. Use the preview to check colors before saving.

For an external theme, select a `.qbtheme` bundle, a theme folder or its
`config.json`. The optional `colors` object applies to both modes.
`colors.light` and `colors.dark` override matching keys in their respective
modes. Palette keys can target inactive or disabled controls by appending
`Inactive` or `Disabled` to the role, for example `Palette.TextDisabled`.
Keys without a suffix target the active palette. Tooltip roles apply to all
groups by default.

```json
{
  "colors": {
    "TransferList.Error": "#c24b47"
  },
  "colors.dark": {
    "Palette.Base": "#20262e",
    "Palette.Text": "#e1e8ef",
    "Palette.TextInactive": "#c4ceda",
    "Palette.TextDisabled": "#8998a9"
  }
}
```

`stylesheet.qss` is shared. If present, `stylesheet.light.qss` or
`stylesheet.dark.qss` is appended for the active mode. In either stylesheet,
use `:/uitheme/` to refer to assets relative to the theme root. Icon files in
`icons/light/` and `icons/dark/` override icons with the same ID in `icons/`.
After changing the theme files, use **Reload theme** in Behavior to apply them.

## Build from source

The source ZIP contains the application code, forms, editable translations,
icons, build scripts and required license documents. It builds without Git
history. Extract it or clone the repository, then work from the source root.

Requirements:

- C++20 compiler, CMake **3.21+** and Ninja.
- Qt **6.6+**, including Core, Network, Widgets, Svg and Linguist (`lrelease`).
- Windows: Visual Studio 2022 C++ Build Tools, a Windows SDK and the MSVC x64 Qt SDK.
- Python **3.10+** for Windows deployment and release packaging.

### Windows

Put CMake, Ninja and Python on `PATH`. Adjust `-QtRoot` to your SDK location:

```powershell
./tools/build.ps1 -QtRoot C:/Qt/6.12.0/msvc2022_64 -BuildDirectory ../qbitra-build/out
./tools/deploy-remote.ps1 -QtRoot C:/Qt/6.12.0/msvc2022_64 -BuildDirectory ../qbitra-build/out -DestinationDirectory ../qbitra-build/package
```

The build script initializes MSVC when needed. The deployment destination must
be empty. Launch `../qbitra-build/package/Qbitra.exe` after deployment.

Use `-LreleaseExecutable` if `lrelease.exe` is installed separately,
`-NinjaExecutable` for a separate Ninja installation, and `-Jobs` to control
build parallelism. The verified Windows build uses Qt **6.12.0** and MSVC **19.44**.

Add `-BuildTests` to build the regression suite (also requires Qt Test), then run
`ctest --test-dir ../qbitra-build/out --output-on-failure`. The CTest wrappers
prepare Qt plugin paths and language fixtures. See [testing](doc/development.md#test-environment)
for native layout checks and the optional performance probes.

<details>
<summary>Qt 6.12.0 SDK without QtSvg</summary>

Run this in an x64 MSVC developer shell:

```powershell
./tools/bootstrap-qtsvg.ps1 -QtRoot C:/Qt/6.12.0/msvc2022_64 -DependenciesDirectory ../qbitra-build/dependencies
```

Append `-SvgRoot ../qbitra-build/dependencies/qtsvg` to both the build and
deployment commands above. This fallback requires Git and pins QtSvg to
`883a58532078d003cefef0a549bfe9f885ce41f5`. For another Qt version, install its
matching QtSvg module. If distributing the result, update the dependency records
to match the SDK and QtSvg build; see [Distribution](#distribution).

</details>

### Linux and macOS

Install the Qt modules above, CMake, Ninja and a C++20 compiler. Set `QTDIR` to
your Qt SDK prefix, then run:

```sh
cmake -S . -B ../qbitra-build/out -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QTDIR" -DQBITRA_LRELEASE_EXECUTABLE="$QTDIR/bin/lrelease"
cmake --build ../qbitra-build/out --parallel 4
../qbitra-build/out/src/remote/Qbitra
```

These CMake entry points are available, but runtime validation has been performed
on Windows. Linux and macOS release packages are not provided.

## Compatibility

The compatibility target is qBittorrent **4.0.0–5.3.0**. Qbitra negotiates the
server's WebAPI version; available operations depend on that version. This is
a compatibility target, not a claim that every server version and configuration
has been tested.

On Windows, qBittorrent 5.0.0 has a known server-side deletion issue: removing a
torrent with its contents can leave downloaded files behind.

Qbitra is an independent fork derived from **qBittorrent 5.3.0**, baseline commit
[`9213075dd5f7b352208361c6a84c1c115efc898e`](https://github.com/qbittorrent/qBittorrent/tree/9213075dd5f7b352208361c6a84c1c115efc898e).
It is maintained by [lo3612](https://github.com/lo3612) and is not endorsed by the
qBittorrent project.

## Distribution

Provide the Windows archive together with its matching Qbitra source archive,
fixed QtBase/QtSvg source archives, build records and checksums. Required
revisions and hashes are recorded in
[source-delivery.json](third_party/qt/source-delivery.json).

See the [distribution requirements](doc/distribution.md) for the complete release
contents and GitHub publication workflow, and the
[Qt source build instructions](doc/qt-source-build.md) for dependency sources.
The source ZIP's contents can form the GitHub repository root; retain the
upstream baseline, author credits and license notices.

The deployment and packaging scripts check artwork records, bundled license
documents and Qt DLL provenance against the recorded SDK. Microsoft CRT DLLs
are not bundled. To check the deployed license documents against the embedded
copies:

```powershell
& ../qbitra-build/package/Qbitra.exe --verify-license-bundle ../qbitra-build/package
```

## Contributing

Use [Issues](https://github.com/lo3612/qbitra/issues) for Qbitra bugs and
questions, and [pull requests](https://github.com/lo3612/qbitra/pulls) for
focused improvements. Include client/server versions, reproduction steps and
relevant build results. Remove credentials and private data from reports.
Maintainer review depends on availability.

Follow the surrounding Qt/C++ style. Preserve original copyright and license
notices, retain SPDX metadata, and check it with `python -m reuse lint`. Report
a problem upstream only after reproducing it with official qBittorrent.

For security issues, use GitHub's **Security → Report a vulnerability** when
private reporting is enabled. Do not post sensitive vulnerability details in
public issues.

## License

Copyright © 2026 lo3612 for Qbitra additions and modifications. Qbitra-authored
code is **GPL-3.0-or-later**, with the OpenSSL linking permission described in
[COPYING](COPYING). The full GPLv3 text is in [COPYING.GPLv3](COPYING.GPLv3).

Upstream **GPL-2.0-or-later** notices are retained. The current application
distribution uses GPLv3 and includes a **GPL-3.0-only** Qt translation catalog.
Third-party components retain their own licenses; see [LICENSES](LICENSES),
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and the
[component license index](third_party/README.md).

Qbitra retains qBittorrent code, forms and resources, with credits in
[AUTHORS](AUTHORS). Its logo uses qBittorrent artwork by HVS and Atif Afzal,
recolored by lo3612, under **GPL-2.0-or-later**. Interface screenshots also contain
that project's interface and third-party artwork; see the
[artwork credits and terms](third_party/artwork/ARTWORK_NOTICES.txt).
