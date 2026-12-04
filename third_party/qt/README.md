# Qt runtime sources and licenses

Qbitra's Windows package uses Qt **6.12.0**: **16 DLLs**, comprising 13 from
QtBase and three from QtSvg. The notice inventory contains 69 dependency
records and 101 upstream text files. It follows the deployed DLLs' package
owners and SBOM `DEPENDS_ON` relationships, including some build/header
dependencies.

| Module | Fixed source commit |
| --- | --- |
| QtBase | `025bdad181de241e81bf853c8a2d7bf3d19261a9` |
| QtSvg | `883a58532078d003cefef0a549bfe9f885ce41f5` |

This distribution selects **LGPL-3.0-only** for the shared Qt runtime modules.
The Qt standard-control translation catalog separately uses **GPL-3.0-only**.
Bundled third-party components retain their individual licenses and upstream
alternatives, collected in [NOTICES.txt](NOTICES.txt).

The records are:

- [qt-runtime-manifest.json](qt-runtime-manifest.json): deployed DLL hashes,
  installed SBOM hashes, dependency records and upstream notice hashes.
- [qt-runtime-provenance.json](qt-runtime-provenance.json): verification results
  bound to the manifest's SHA-256, with PE/signature details and build-record
  hashes.
- [source-delivery.json](source-delivery.json): fixed source-archive SHA-256
  values, build materials and the matching runtime-manifest hash.

## Binary provenance

All 16 DLLs match the installed Qt files byte for byte. QtSvg was built from a
clean checkout at the fixed commit above; its installed SBOM records that
commit and directly matches all three DLL SHA-1 values.

The 13 QtBase DLLs differ from their SBOM SHA-1 values after signing. Each is
an AMD64 PE32+ image with a 12088-byte certificate table at EOF. Removing that
table in memory and zeroing the PE CheckSum and Certificate Table directory
entry produces the SBOM SHA-1 for every file. Windows independently reported
all 13 Authenticode signatures as Valid, signed by The QT Company Oy. The
provenance report retains the original hashes, field offsets, reconstructed
hashes and signature results; no DLL is modified. This PE reconstruction is
specific to these files and is not the Authenticode digest algorithm.

The retained [configure options](config_qtbase.opt.txt) and
[build summary](config_qtbase.summary.txt) match the installed records. They
describe QtBase's MSVC 19.44.35227.0 shared debug-and-release build, with debug
information, no LTCG and SBOM generation enabled. The original QtBase
installer/archive and download provenance have not been recovered, and a
byte-for-byte QtBase source-build reproduction has not been demonstrated.

## Build and verify

See [Qt source build instructions](../../doc/qt-source-build.md) for the
corresponding-source archives and QtBase configuration. To build the pinned
QtSvg module for the Qt 6.12.0 SDK, run from an x64 MSVC developer shell:

```powershell
./tools/bootstrap-qtsvg.ps1 -QtRoot C:/Qt/6.12.0/msvc2022_64 -DependenciesDirectory ../qbitra-build/dependencies
```

The following commands run from the repository root. Adjust SDK, source and
runtime paths to your installation. Collection requires Python 3.9+, Git and
clean source checkouts matching the installed SBOM commits; verification also
requires Windows and PowerShell.

```powershell
python tools/collect_qt_notices.py --qt-root C:/Qt/6.12.0/msvc2022_64 --svg-root ../qbitra-build/dependencies/qtsvg --qtbase-source C:/path/to/qtbase --qtsvg-source C:/path/to/qtsvg --runtime ../qbitra-build/package
python tools/verify_qt_runtime_provenance.py --qt-root C:/Qt/6.12.0/msvc2022_64 --svg-root ../qbitra-build/dependencies/qtsvg --runtime ../qbitra-build/package
```

A sparse QtBase checkout must include `LICENSES`, selected
`qt_attribution.json` files, their license/copyright files and FreeType's
`docs/FTL.TXT` and `docs/GPLv2.TXT`. Missing texts, unresolved dependencies,
unknown DLLs and unexplained hash changes fail verification. Use
`--write-report` only after reviewing a changed runtime snapshot.

After regenerating notices, rebuild Qbitra to update the embedded text and run
`tools/deploy-remote.ps1` to refresh the deployed copies. Distribute the fixed
Qt source archives and build materials with Qbitra's binary and source ZIP as
described in [distribution requirements](../../doc/distribution.md); the JSON
records alone do not deliver those archives. Microsoft CRT DLLs are obtained
separately and are not part of the 16-DLL Qt package.
