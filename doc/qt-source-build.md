# Qt corresponding source and build materials

The accompanying QtBase and QtSvg archives contain the complete clean source
trees at the commits recorded by the Windows runtime SBOMs. Their third-party
sources, licenses and build-system files are retained inside the archives.
The module license selected for this distribution is LGPL-3.0-only; bundled
third-party components keep their declared licenses.

QtBase: `025bdad181de241e81bf853c8a2d7bf3d19261a9`.
QtSvg: `883a58532078d003cefef0a549bfe9f885ce41f5`.

The retained `config_qtbase.opt.txt` and `config_qtbase.summary.txt` describe
the installed QtBase build. Use a matching MSVC 2022 x64 developer environment,
Windows SDK, CMake and Ninja. QtBase's configure options record the original
shared debug-and-release configuration; paths such as the installation prefix
and developer checkout directories must be adapted to the recipient's machine.
Configure and build out of the extracted source tree:

```powershell
New-Item -ItemType Directory qtbase-build
Set-Location qtbase-build
& ../qtbase-025bdad181de241e81bf853c8a2d7bf3d19261a9/configure.bat -shared -debug-and-release -prefix C:/Qt/rebuilt
cmake --build . --parallel 4
cmake --install . --config Release
```

Use the complete retained option file for the additional features and toolchain
settings of the reviewed QtBase build, rather than treating the short example
as its complete configuration. Qt's source tree includes its configure/build
documentation. The source relationship to the existing DLLs is based on the
installed SBOM and the verified pre-signing hashes, not on a new byte-for-byte
QtBase reproduction performed by Qbitra.

For QtSvg, the independently built shared Release module used by Qbitra:

```powershell
cmake -S qtsvg-883a58532078d003cefef0a549bfe9f885ce41f5 -B qtsvg-build -G Ninja -DCMAKE_PREFIX_PATH=C:/Qt/rebuilt -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=C:/Qt/rebuilt -DBUILD_TESTING=OFF
cmake --build qtsvg-build --parallel 4
cmake --install qtsvg-build
```

No local changes to these source trees are claimed. The original QtBase
installer/archive has not been recovered; that separate provenance limitation
is retained in `third_party/qt/README.md`. The archives and build records provide
actual source materials, rather than only pointing to a moving branch.
