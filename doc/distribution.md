# Distribution rights and corresponding source

Qbitra-authored code is GPLv3-or-later with the retained qBittorrent OpenSSL
linking exception. The current application distribution uses GPL version 3,
including the GPL-3.0-only Qt standard-control translation catalog. You may
redistribute and modify the application under the applicable terms. There is
no warranty. Bundled code, artwork and data retain their own licenses.
See [COPYING](../COPYING) and [the full GPLv3](../COPYING.GPLv3).

## Corresponding source

A release consists of the Windows archive, the matching Qbitra source archive,
the two fixed Qt source archives, their build materials and checksums. Offer
these together at the same download location, with equal access and no extra
charge for source. GPLv3 section 6(d) permits a separate source server if clear
directions are supplied next to the binary and the distributor ensures the
corresponding source remains available. A maintainer profile or moving branch
does not replace these versioned source artifacts.

Qbitra 0.1.3 is the unreleased target of this source tree, not an accepted or
published candidate. Its intended binary name is `Qbitra-0.1.3-windows-x64.zip`.
The required source artifacts for that release are:

- `Qbitra-0.1.3-source.zip`, including code, editable SVG resources, forms,
  translations, license texts, `Qbitra.spdx.json` and the build/package scripts.
- `qtbase-025bdad181de241e81bf853c8a2d7bf3d19261a9.tar.gz`.
- `qtsvg-883a58532078d003cefef0a549bfe9f885ce41f5.tar.gz`.
- `config_qtbase.opt.txt`, `config_qtbase.summary.txt`, `qt-source-build.md`,
  `source-delivery.json` and `SHA256SUMS`.

`Qbitra.spdx.json` is the component-level SPDX 2.3 release SBOM, not the Qt
upstream package graph. It is the About window's source for component and
license facts. Include it at the Windows portable-package root, alongside the
executable and package manifest, and at the Qbitra source-archive root. These
copies must match the version-controlled, embedded SBOM byte for byte. Build,
test, deployment and packaging checks must reject missing or inconsistent
required material; `Qbitra --verify-license-bundle DIRECTORY` checks the deployed
SBOM and legal-document copies against the embedded bundle.

The SBOM records upstream declarations in `licenseDeclared` and Qbitra's actual
selection in `licenseConcluded`. Per-file and per-DLL details remain in the
existing manifests and notices. Informal UI summaries and this supporting
index do not replace the original English license and attribution documents.

The Qt archives retain their bundled third-party sources and notices.
`third_party/qt/source-delivery.json` records their commits, hashes, build
materials and association with the reviewed runtime manifest. The original
Qt translation TS is also copied into the Windows archive and retained in
the application source archive. QtBase byte-for-byte build reproduction and
original-installer provenance are distinct from providing these source files;
neither is claimed by the source-archive preparation tool.

## Project and releases

The project repository is <https://github.com/lo3612/qbitra>. Qbitra's
historical source import is qBittorrent `release-5.3.0`, commit
`9213075dd5f7b352208361c6a84c1c115efc898e`. This provenance remains unchanged.
The stable reference for remote-client adaptations is qBittorrent 5.3.1 /
WebAPI 2.16.2 from <https://github.com/qbittorrent/qBittorrent>, tag
`release-5.3.1`, annotated tag object
`a9c7d3a041c82b86d54e11a80f9ad481a1d8756d`, peeled release commit
`f3cfbccd42dc07e7aa174b525f6d6dfd2d0595a0`. A reference pin does not mean the
full upstream release was imported or all its WebAPI behavior was validated.

The matching Qbitra source archive identifies the delivered release source;
`main` is the development branch. Generated `build-info.json` retains the
historical SHA string in `upstreamBaseline` and adds separate `historicalImport`
and `stableUpstreamReference` records. Its Qbitra source revision, working-tree
state and configure time describe the client build, not the connected server.
See [the upstream reference](upstream-reference.md) for scope and validation
limits; it is a supporting provenance document, not a replacement license.

Preserve original copyright, license and contributor attribution, including
`AUTHORS`, the retained upstream legal texts and third-party notices. Do not
replace those originals or their historical source hashes with 5.3.1 reference
material. Qbitra additions and modifications must remain distinguishable from
the retained upstream work.

Publish the Windows archive with all corresponding-source artifacts listed
above. `SHA256SUMS` must cover the actual downloadable files. Keep source and
build materials available alongside the binary. Do not rewrite published tags
or replace existing release assets for a reference or notice correction.

The Windows executable is unsigned. Its product and version properties do not
establish a verified publisher identity.

## Qt shared-library rights

This Windows distribution selects LGPL-3.0-only for Qt Core, Network, Gui,
Widgets and Svg and their Qt plugins. Their upstream license alternatives and
third-party notices are preserved in the [Qt notice document](../third_party/qt/NOTICES.txt).
The Qt translation catalog separately selects GPL-3.0-only; it is not covered
by this choice of runtime module license.

The GUI uses shared Qt libraries. Recipients may replace the supplied Qt DLLs
and plugins with interface-compatible modified builds. Qbitra imposes no
restriction on modifying these libraries or reverse engineering the combined
work to debug those modifications. The Qt source archives and build materials
are provided with the release. Qbitra's source and build instructions also
allow rebuilding the client. No signature or activation check in Qbitra blocks
modified Qt libraries.

## Windows prerequisites

The Windows archive does not contain Microsoft VC++ CRT DLLs, dxcompiler.dll,
dxil.dll or d3dcompiler_47.dll. Install Microsoft's supported x64 Visual C++
Redistributable separately before starting Qbitra:
[official installer](https://aka.ms/vs/17/release/vc_redist.x64.exe).
The recipient obtains it from Microsoft under Microsoft's applicable terms.
See the [Windows runtime notice](../third_party/windows/WINDOWS_RUNTIME_NOTICES.txt).

The reviewed Windows build uses MSVC 2022 and requires a compatible v14 runtime
at least as recent as the build toolset. Installing the latest supported x64
Redistributable is recommended. Windows system libraries are supplied by the
operating system and are not added to Qbitra's archive.

Artwork credits and terms are in the [artwork notices](../third_party/artwork/ARTWORK_NOTICES.txt).
The per-file source references and recorded replacements are described in the
[artwork audit](../third_party/artwork/README.md). The application still uses
branding derived from qBittorrent. Copyright source records do not establish
trademark permission; that remains a separate distribution decision.
