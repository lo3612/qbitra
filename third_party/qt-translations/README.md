# Qt standard-control translation source and license

This directory records the Qt Translations 6.12.0 Simplified Chinese catalog
used for Qt standard controls in Qbitra. It is separate from the Qbitra-specific
catalog and the [Qt DLL notice snapshot](../qt/README.md).

The official `qt/qttranslations` tag `v6.12.0` has tag object
`a35a766dd1a30d98b7647819d747700f91a1b429`, dereferenced commit
`2811457ceff8f0c24a1c4d14f947a283a17239d0`.
The [retained TS source](../../src/remote/translations/qtbase_zh_CN.ts)
is byte-identical to `translations/qtbase_zh_CN.ts` at that commit:

- Git blob: `30339ca84f48b8a9d95114f89aeb8c4880f10e4a`
- SHA-256: `e63a70eedd900438ec1c63877c525bcda5c8292803bf0e228995de09fb9ddeb7`
- Size: 269504 bytes

The [source manifest](source-manifest.json) records the upstream repository,
tag, commit, blobs and SHA-256 values for the TS and retained licensing records.
The [upstream README](upstream-README.txt) credits the Qt community. The source
has no separate SPDX or copyright header; Qbitra preserves its exact bytes.

Qbitra selects **GPL-3.0-only** for this catalog from the alternatives listed
by the final default module/plugin rule in the retained
[upstream license rules](licenseRule.json):
`LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only`.
The BSD-3-Clause rule in that file applies to build-system files; it is not the
selected license for the TS. The [full GNU GPL version 3](GPL-3.0-only.txt) is
retained unchanged. [QT_TRANSLATIONS_NOTICES.txt](QT_TRANSLATIONS_NOTICES.txt) combines the source information,
license selection and full license text for the offline About page.

The `qbitra_translations` CMake target uses Qt Linguist `lrelease` to generate
`qtbase_zh_CN.qm` from the retained TS. The GUI embeds it at
`:/qbitra/translations/qtbase_zh_CN.qm`; no translation DLL is introduced.
The source manifest does not certify a generated binary or a successful build.
From the repository root, a configured build can regenerate the catalogs with:

```powershell
cmake --build ../qbitra-build/out --config Release --target qbitra_translations
```

The local `tools/deploy-remote.ps1` workflow copies this directory and the TS
beside the executable, preserving the source-tree paths and relative links.
It keeps `windeployqt --no-translations` because the reviewed catalogs are
embedded in Qbitra, rather than collecting unrelated installed translations.

This record covers the catalog source and selected license. It does not resolve
the original Qt runtime installer/archive provenance, provide corresponding
Qt runtime sources, or replace the separate runtime release tasks. Qbitra's own
GPLv3-or-later notices and other components' licenses remain as recorded.
