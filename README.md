<p align="center">
  <img src="src/remote/qbitra.svg" alt="Qbitra logo" width="96" height="96">
</p>

<h1 align="center">Qbitra</h1>

<p align="center">A native Qt desktop client for remote qBittorrent servers</p>

<p align="center">
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/source%20version-0.1.3-blue" alt="Source version 0.1.3"></a>
  <a href="COPYING"><img src="https://img.shields.io/badge/Qbitra%20code-GPL--3.0--or--later-blue" alt="Qbitra code: GPL-3.0-or-later"></a>
</p>

<p align="center">
  <a href="https://github.com/lo3612/qbitra">Source</a> ·
  <a href="https://github.com/lo3612/qbitra/releases">Releases</a>
</p>

Qbitra manages an existing qBittorrent server through its WebAPI. It brings saved
connections, torrent controls and server settings into a Qt Widgets desktop
interface, with English and Simplified Chinese support.

Downloads, seeding, RSS automation and torrent creation run on the connected
server. Save paths and watched folders also refer to that server. Qbitra does
not run a local torrent engine.

![Qbitra 0.1.3 dark interface with connection bar, torrent list and details for the selected transfer](doc/images/gui.png)

*Qbitra 0.1.3 on Windows with synthetic demo transfers from a local demo server.
No real download history or credentials are shown.*

## Contents

[Features](#features) · [Install](#install) · [Connect](#connect) ·
[Data and settings](#data-and-settings) · [Build from source](#build-from-source) ·
[Compatibility](#compatibility) · [Distribution](#distribution) ·
[Contributing](#contributing) · [License](#license)

## Features

- Save multiple server profiles and switch connections from the connection bar.
- Manage torrents, categories, tags, trackers and peers, with transfer details
  and speed history in the same window.
- On WebAPI 2.6.2+, filter and select several server tags when adding torrent
  files or links, while retaining manually entered tag names.
- Preview a torrent before adding; on WebAPI 2.14.0+ rename files or folders
  with **F2**.
- Review 108 documented server capabilities and limits in
  **Help → Server capabilities…**.
- Browse server search results, manage search plugins and RSS rules, and
  reopen existing torrent creation tasks where the connected WebAPI supports
  those operations.
- Download completed torrent content to this computer, query free space at
  a server path, and export .torrent metadata for selected transfers.
- Use HTTP or HTTPS connections, including reverse proxies with a path prefix.
- Choose English or Simplified Chinese, configure the interface, and use the
  default Fusion style with a dark color scheme.
- Open **Help → About** for Overview, Licenses, Authors and Credits,
  Compatibility and Build Information pages in a non-modal, single-instance
  window. Read bundled legal documents offline and copy version or complete
  build information; component licensing is driven by the release SBOM.

## Install

Download `Qbitra-0.1.3-windows-x64.zip` from the
[Releases page](https://github.com/lo3612/qbitra/releases).

To run Qbitra on Windows:

1. Install Microsoft's [x64 Visual C++ Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe).
2. Extract `Qbitra-0.1.3-windows-x64.zip` into a folder.
3. Open `Qbitra.exe`. Keep its DLLs, plugins, resources and `Qbitra.spdx.json` beside it.

The Windows package is portable and unsigned; no installer is provided. A release
must include a `SHA256SUMS` checksum file covering its downloadable artifacts.

Qbitra targets Windows 10 and 11 on x64. Linux and macOS have CMake build entry
points, but no packages are provided and runtime validation has been Windows-only.

To verify a download, compare its SHA-256 hash with the matching line in
`SHA256SUMS`:

```powershell
Get-FileHash .\Qbitra-0.1.3-windows-x64.zip -Algorithm SHA256
```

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

Qbitra validates the server's TLS certificate against the operating system's
trust store. If a connection reports a certificate error, install a certificate
the system trusts or use a correctly configured HTTPS reverse proxy; Qbitra does
not ignore certificate errors. Prefer HTTPS outside a trusted local network,
because HTTP sends credentials without transport encryption.

![Qbitra 0.1.3 connection manager with four example profiles](doc/images/connections.png)

*Qbitra 0.1.3 connection manager with synthetic profiles and example addresses.*

Use **More actions** or right-click a saved connection to edit it, make it the
default, or delete it. Click the connection name in the main window's connection
bar to open its panel, then choose **Manage connections…** to open the manager.
Use **Switch…** to choose another saved profile. If the connection bar is hidden,
choose **File → Connection** to open the same panel.

Interface options are available in **Tools → Options → Appearance**. Appearance,
column widths and other interface preferences are local to Qbitra; torrent
settings and file operations apply to the connected server. Number and date
format can follow the system locale or the interface language, including in
numeric and date input fields. The interface language option uses the language
currently loaded, so a language change that still waits for a restart does not
alter formatting.

To install an additional language, place a compiled `qbitra_<locale>.qm`
catalog in the `translations` directory next to the executable. An optional
`qtbase_<locale>.qm` in the same directory translates Qt's standard dialogs.
Select the language in Appearance, choose **Apply** or **OK** to save it, then
restart Qbitra to apply it. With **Interface language** selected for number and
date format, formatting follows the language actually loaded after the restart;
**System locale** formatting is independent of the interface language. Changing
the format mode itself takes effect when saved, without a restart. Saving
unrelated options never switches formatting to a language pack that failed to
load.

### Customize the interface theme

In **Options → Appearance**, open **Customize UI Theme** to edit colors and icons
for light and dark modes. Palette entries with no override inherit the current
Qt style. Use the preview to check colors before saving. The editor works on a
draft: **OK** returns the checked edits to Options without writing or applying
them, and **Cancel** discards only the current editor session.

Options keeps the draft until **Apply** or **OK** saves it. **Apply** keeps the
window open and makes the saved values the new baseline; **OK** saves and
closes. **Cancel**, **Esc** or closing Options discards theme edits that were not
applied. Default-theme files are replaced as a checked collection, so an
interrupted save leaves either the previous theme or the complete new one.
**Reload theme** applies the current external theme immediately and is not
undone by closing Options.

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
After changing the theme files, use **Reload theme** in Appearance to apply them.

## Data and settings

Qbitra stores interface preferences and server profiles in a local QSettings INI
file, normally `%APPDATA%\qbitra\RemoteGUI.ini` on Windows. Passwords and API keys
are not written to that file. On Windows, newly entered credentials are saved
as generic credentials in Windows Credential Manager under
`Qbitra/RemoteServer/<profile-id>` only when **Remember credentials securely** is
enabled and the connection successfully synchronizes. Without that option,
credentials are kept only for the current application session. Deleting a
profile removes its saved credential.

The Windows package is portable: deleting the extracted folder removes the
application. Profile settings and credentials remain until removed in Qbitra or
in Windows Credential Manager. Qbitra does not include telemetry or an automatic
update check; it connects to the qBittorrent server you configure, and external
links open in your browser only when you choose them.

## Build from source

`Qbitra-0.1.3-source.zip` contains the application code, forms,
editable translations, icons, build scripts, required license documents and
`Qbitra.spdx.json`. It builds without Git history. Extract the matching source
archive or clone the repository, then work from the source root.

Requirements:

- C++20 compiler, CMake **3.21+** and Ninja.
- Qt **6.6+**, including Core, Network, Widgets, Svg and Linguist (`lrelease`).
- Windows: Visual Studio 2022 C++ Build Tools, a Windows SDK and the MSVC x64 Qt SDK.
- Python **3.11+** for required offline build-time SBOM validation, tests,
  Windows deployment and release packaging.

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
build parallelism. The release build uses Qt **6.12.0** and MSVC **19.44**.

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

## Compatibility

The stable upstream reference is qBittorrent **5.3.1**, tag `release-5.3.1`,
with WebAPI **2.16.2**. Qbitra uses two separate adapters:

- **Legacy:** qBittorrent **3.2.x–3.3.x** and **4.0.0–4.0.4** use integer APIs.
  Only version-gated basic management is available. The qBittorrent **3.1.x**
  Digest/JSON API is not implemented.
- **Current:** qBittorrent **4.1+** uses the **WebAPI 2.x** adapter. Qbitra
  negotiates the reported application and API versions and gates operations
  per feature; permissions, server settings and installed plugins can impose
  further limits.

**Help > About > Compatibility** summarizes the supported WebAPI scope;
**Help > About > Build Information** distinguishes the historical source import,
stable adaptation reference and local Qbitra build. **Help > Server
capabilities…** describes per-feature requirements for the current connection;
it does not probe endpoints or certify that actions will succeed.

A stable reference is not a full upstream merge or a claim of complete protocol
support or validation. Earlier isolated loopback live-server probes produced
partial results, including failures and blocked runs, not a pass-all result for
the supported range. Qt HTTP fixtures are separate from live validation; 5.3.1 acceptance
must be recorded separately. WebAPI **2.17.0** remains research-only. Optional
`engineFullName` display, with an `engineName` fallback, does not establish 2.17
protocol support. See [the upstream reference](doc/upstream-reference.md) and
[server workflows and limits](doc/upstream-parity.md).

On Windows, qBittorrent 5.0.0 has a known server-side deletion issue: removing a
torrent with its contents can leave downloaded files behind.

Qbitra is an independent fork. Its historical qBittorrent **5.3.0** source import
is [`9213075dd5f7b352208361c6a84c1c115efc898e`](https://github.com/qbittorrent/qBittorrent/tree/9213075dd5f7b352208361c6a84c1c115efc898e);
the stable **5.3.1** reference is peeled release commit
[`f3cfbccd42dc07e7aa174b525f6d6dfd2d0595a0`](https://github.com/qbittorrent/qBittorrent/tree/f3cfbccd42dc07e7aa174b525f6d6dfd2d0595a0).
Neither the import history nor original attribution is replaced by the reference
update. Qbitra is maintained by [lo3612](https://github.com/lo3612) and is not
endorsed by the qBittorrent project.

## Distribution

Redistributors must include the Windows archive with the matching Qbitra and
Qt source archives, build records and checksums. See the
[distribution requirements](doc/distribution.md) and
[Qt source build instructions](doc/qt-source-build.md).

## Contributing

Use [Issues](https://github.com/lo3612/qbitra/issues) for Qbitra bugs and
questions, and [pull requests](https://github.com/lo3612/qbitra/pulls) for
focused improvements. Include client/server versions, reproduction steps and
relevant build results. Remove credentials and private data from reports.

Follow the surrounding Qt/C++ style. Preserve original copyright and license
notices and retain SPDX metadata. Run `reuse lint` with the optional `reuse`
package installed in a separate environment. Report a problem upstream only
after reproducing it with official qBittorrent.

For security issues, do not post sensitive details in a public issue. Use
GitHub's **Security → Report a vulnerability** if private reporting is enabled on
the repository; otherwise contact the maintainer through the contact information
on their GitHub profile.

## License

Copyright © 2026 lo3612 for Qbitra additions and modifications. Qbitra-authored
code is **GPL-3.0-or-later**, with the OpenSSL linking permission described in
[COPYING](COPYING). The full GPLv3 text is in [COPYING.GPLv3](COPYING.GPLv3).

Upstream **GPL-2.0-or-later** notices are retained. The current application
distribution uses GPLv3 and includes a **GPL-3.0-only** Qt translation catalog.
Qt shared libraries and plugins are used under **LGPL-3.0-only**; the full text
is in [LICENSES/LGPL-3.0-only.txt](LICENSES/LGPL-3.0-only.txt) and the Qt
notices. Third-party components retain their own licenses; see
[LICENSES](LICENSES) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

[Qbitra.spdx.json](Qbitra.spdx.json) is the component-level SPDX 2.3 release SBOM
and the About window's source for component and license facts. The embedded
copy, portable-package root copy and source-archive copy must match byte for
byte. UI summaries are informal; the original English legal texts, copyright
and attribution records remain authoritative and unchanged.

Qbitra retains qBittorrent code, forms and resources, with credits in
[AUTHORS](AUTHORS). Its logo uses qBittorrent artwork by HVS and Atif Afzal under
**GPL-2.0-or-later**; Qbitra's recoloring is **GPL-3.0-or-later**. Interface
screenshots also contain that project's interface and third-party artwork; see
the [artwork credits and terms](third_party/artwork/ARTWORK_NOTICES.txt).
