# Current license index

REUSE source metadata is in REUSE.toml and code headers; standardized license
texts are in LICENSES. This directory retains component notices and evidence.
Preserve SPDX-License-Identifier and SPDX-FileCopyrightText when modifying files.

This index describes current distribution inputs. Historical AUTHORS entries
are preserved as evidence, including removed components and old filenames.
They must not be used as an automatic list of current runtime dependencies.

| Material | License and authoritative record |
| --- | --- |
| Qbitra-authored code and tools | GPL-3.0-or-later; retained OpenSSL exception in COPYING |
| Adapted qBittorrent code/forms/templates | Original GPL-2.0-or-later notices retained; Qbitra modifications GPL-3.0-or-later |
| Complete current application distribution | GPLv3, including the GPL-3.0-only Qt translation; independent components retain their own terms |
| Qt modules/plugins | LGPL-3.0-only selected; qt/NOTICES.txt and qt/qt-runtime-manifest.json retain component alternatives and third-party terms |
| Qt standard-control translation | GPL-3.0-only; qt-translations/source-manifest.json and original TS |
| Artwork | Per-file families, authors and licenses in artwork/artwork-manifest.json; full collected notices in artwork/ARTWORK_NOTICES.txt |
| Windows VC++ runtime | External Microsoft prerequisite; no CRT or DirectX compiler DLLs bundled |

For current `src/gui/lineedit.cpp` and `.h`, the preserved file headers grant
GPL-2.0-or-later with the OpenSSL exception and identify Trolltech ASA and
Vladimir Golovnev. AUTHORS' historical `license: custom` label does not replace
those current file notices. The historical Ionicons list includes duplicated
names and the concatenated `webuiapplication-exit.svg`; the normalized current
family mapping is the artwork manifest, not that concatenation.

For Qbitra-owned files without an appropriate inline header (Designer forms,
QRC, HTML and configuration files), COPYING and this index provide the
project-level grant. Reused upstream forms, HTML credits and templates retain
the upstream GPLv2-or-later grant. Third-party SVG/translation/source evidence
keeps its specific grant and must not be relabeled using this default.

The GPL SPDX identifiers in short headers are accompanied by the retained
OpenSSL exception in COPYING. The exception concerns OpenSSL linking only;
it does not waive Qt, artwork or other third-party obligations. No fabricated
SPDX exception identifier is used to express it.

Actual source artifacts and LGPL shared-library rights are described in
`doc/distribution.md`; Qt archive checksums are in qt/source-delivery.json.
