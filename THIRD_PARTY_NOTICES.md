# Third-party licenses and notices

Qbitra includes third-party code, libraries, translations and artwork. Each
component retains its own copyright, license and applicable notices. This index
provides supporting source and notice links; the linked original notices and
license texts provide the full terms. It is a Qbitra-authored index, not an
original third-party notice or a replacement for the release SBOM.

[Qbitra.spdx.json](Qbitra.spdx.json) is the component-level SPDX 2.3 release SBOM
and the About window's source for component, version, source and license facts.
It preserves upstream alternatives in `licenseDeclared` and the actual release
selection in `licenseConcluded`. The selected SPDX expressions are displayed
unchanged; localized UI explanations are informal, not legal texts. Original
English license texts and attribution records remain authoritative. The SBOM
must be embedded and included unchanged in the source archive and at the
Windows portable-package root.

Qbitra-authored code is GPL-3.0-or-later. The current application distribution
uses GNU GPL version 3 because it includes GPL-3.0-only Qt translations. This
does not relicense third-party components. See [COPYING](COPYING).

## qBittorrent code and forms

- **Version and source:** qBittorrent 5.3.0, commit
  [9213075dd5f7](https://github.com/qbittorrent/qBittorrent/tree/9213075dd5f7b352208361c6a84c1c115efc898e).
- **Copyright:** Christophe Dumez and other upstream contributors. Individual
  copyright notices remain in the source files and [AUTHORS](AUTHORS).
- **License:** GPL-2.0-or-later, with the retained OpenSSL linking exception.
- **Modifications:** Qbitra adapts upstream GUI code and forms for a remote Web API
  client. Qbitra additions and modifications carry their own notices; upstream
  notices are preserved.
- **Full terms:** [licensing notice and exception](COPYING),
  [GNU GPL version 2](COPYING.GPLv2), [GNU GPL version 3](COPYING.GPLv3).

## Qt libraries

- **Version:** Qt 6.12.0; Core, Network, Gui, Widgets and Svg, plus the deployed
  plugins and bundled components recorded in the Qt notices.
- **Source:** QtBase commit
  [025bdad181de](https://code.qt.io/cgit/qt/qtbase.git/tree/?id=025bdad181de241e81bf853c8a2d7bf3d19261a9)
  and QtSvg commit
  [883a58532078](https://code.qt.io/cgit/qt/qtsvg.git/tree/?id=883a58532078d003cefef0a549bfe9f885ce41f5).
- **Copyright:** The Qt Company Ltd. and other contributors; individual bundled
  component credits are retained in the Qt notices.
- **License selection:** LGPL-3.0-only for these Qt modules. Their bundled
  third-party components retain the license expressions recorded in the notices;
  they are not all relicensed under LGPL.
- **Integration and modifications:** Qbitra links Qt dynamically. QtSvg is built
  from the pinned, unmodified source tree. QtBase configuration, source-delivery
  records and runtime provenance are retained under `third_party/qt/`; this index
  does not claim an independently reproduced QtBase binary.
- **Full terms and credits:** [Qt notices](third_party/qt/NOTICES.txt).
  Corresponding sources and build materials are described in
  [source code and distribution](doc/distribution.md).

## Qt standard-control translations

- **Version and source:** Qt Translations 6.12.0, `qtbase_zh_CN.ts` at commit
  [2811457ceff8](https://github.com/qt/qttranslations/tree/2811457ceff8f0c24a1c4d14f947a283a17239d0).
- **Attribution:** the upstream README states that all translations are
  contributed by the Qt community. No additional copyright holder is inferred.
- **License selection:** GPL-3.0-only, as recorded against upstream license rules.
- **Modifications:** the TS source is retained byte for byte. Qt Linguist
  `lrelease` compiles it into the embedded catalog. Qbitra's own application
  translation catalog is separate.
- **Full terms and source record:**
  [Qt translation notices](third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt).

## Artwork

The current inventory contains 363 physical files and 364 resource entries.
The following terms and credits are retained; per-file mappings, source hashes
and modification records are maintained in `third_party/artwork/`.

| Component | Copyright and modifications | License |
| --- | --- | --- |
| qBittorrent/Qbitra logo | HVS and Atif Afzal; Qbitra recoloring by lo3612 | GPL-2.0-or-later source grant |
| flag-icons | Panayiotis Lipiridis; all 270 packaged SVGs match v7.2.3 without changes | MIT |
| La-Capitaine-derived icons | Keefer Rourke and contributors; now-im adaptations; historical cross-family credits retained | GPL-3.0-or-later; recorded historical MIT grants retained |
| Ionicons-derived icons | Ionic; now-im adaptations; 2026 lo3612 replacement sizing, colors and recorded adaptations | MIT; Qbitra replacement adaptations GPL-3.0-or-later; historical grants retained |
| Font Awesome force-recheck icon | Font Awesome; now-im scaling, translation and recoloring; retained unchanged by Qbitra | CC-BY-4.0 |
| Original flow icons | Nowshed H. Imran (now-im); retained segment references and recorded recoloring | BSD-2-Clause |
| Qbitra primitive RSS, status and action artwork | 2026 lo3612; independently constructed SVG primitives | GPL-3.0-or-later |

**Source references:**

- [flag-icons v7.2.3](https://github.com/lipis/flag-icons/tree/v7.2.3).
- [La-Capitaine v0.6.1](https://github.com/keeferrourke/la-capitaine-icon-theme/tree/1717f4d846cff745895ccdefbd65ba3726c20064).
- [Ionicons v5.5.2](https://github.com/ionic-team/ionicons/tree/24caaad7d988b0aec02f6a265fd92bee499b0422).
- [flow-icon commit 20c12526cdbb](https://github.com/Mazino-Urek/flow-icon/tree/20c12526cdbb2da30c2b877a17e7ae8282d9a485).
- [Font Awesome 5.15.4](https://github.com/FortAwesome/Font-Awesome/tree/7d3d774145ac38663f6d1effc6def0334b68ab7e).
- Logo history is recorded at the qBittorrent baseline above; Qbitra recoloring
  is recorded on 2026-11-16. Primitive constructions date to 2026-11-25 and
  2026-11-27.

These are fixed current references, not a claim that every retained derivative's
historical download version or earlier theme ancestry has been established.
Four cross-family source matches retain both historical GPL/MIT grants and
credits. The old monochrome tray artwork with an unspecified LGPL version is
excluded from current resources and the release source archive. The former
Oxygen/qBittorrent composite file icon is replaced; historical Oxygen evidence
retains its original notices.

**Full terms, required attribution and per-family file lists:**
[artwork notices](third_party/artwork/ARTWORK_NOTICES.txt). These include the MIT,
BSD-2-Clause and CC-BY-4.0 texts and the retained upstream artwork notices.
Copyright notices do not establish permission to use qBittorrent trademarks;
the derived branding remains a separate trademark matter.

## External Windows prerequisite

Microsoft's x64 Visual C++ runtime is installed separately and is not included
in Qbitra's package. It is not covered by Qbitra's GPL grant. Installation and
licensing information is in
[Windows prerequisites](third_party/windows/WINDOWS_RUNTIME_NOTICES.txt).

## License texts and distribution

Repository-level license texts are retained in `LICENSES/` and the root
`COPYING.GPLv2` and `COPYING.GPLv3` files. Component-specific terms, credits and
required notices remain in their respective files under `third_party/` and in
the collected notices linked above. This index does not replace those texts.

The GUI embeds the collected notices for offline reading, and deployment copies
the license texts and notice records beside the executable. Source-archive
contents and delivery instructions are described in
[source code and distribution](doc/distribution.md).
