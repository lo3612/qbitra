# Artwork sources and licenses

The inventory contains **363 physical files and 364 resource entries** from
`src/icons/icons.qrc`, `src/remote/qbitra_branding.qrc` and the ICON entry in
`src/remote/qbitra.rc`. It includes linked icons unused by the current UI;
resource aliases do not count as additional files. Qt's internal resources and
user-installed themes are outside this inventory. The qBittorrent baseline is
`9213075dd5f7b352208361c6a84c1c115efc898e`.

[artwork-manifest.json](artwork-manifest.json) records paths, aliases, families
and SHA-256 values for current artwork and its evidence files.
[ARTWORK_NOTICES.txt](ARTWORK_NOTICES.txt) collects the corresponding credits
and original license texts; Qbitra embeds it in About and deploys a copy beside
the executable.

## Families and licenses

| Family | Files | Authors and adaptations | Recorded terms |
| --- | ---: | --- | --- |
| flag-icons | 270 | Panayiotis Lipiridis (lipis) | MIT |
| La-Capitaine artwork and derivatives | 33 | Keefer Rourke and contributors; now-im adaptations | GPL-3.0-or-later; historical cross-family MIT credits retained |
| Ionicons artwork and derivatives | 34 | Ionic / Ionicons; now-im adaptations; lo3612 sizing, colors and recorded adaptations | MIT; Qbitra adaptations GPL-3.0-or-later; historical cross-family grants retained |
| flow-icon BSD artwork | 6 | Nowshed H. Imran (now-im) | BSD-2-Clause |
| Font Awesome derivative | 1 | Font Awesome Free; `sync-alt` adapted by now-im | CC BY 4.0 |
| Qbitra primitive artwork | 15 | lo3612 | GPL-3.0-or-later |
| qBittorrent application logo | 2 | HVS; Atif Afzal vectorization and modifications | GPL-2.0-or-later |
| Qbitra derived branding | 2 | HVS and Atif Afzal; lo3612 recoloring | GPL-2.0-or-later source grant retained |

La-Capitaine's retained `COPYING` distinguishes GPLv3-or-later artwork from
MIT scripts and non-artwork files. Artist-side flow-icon references keep their
inherited La-Capitaine or Ionicons terms where applicable; the root BSD notice
does not replace those licenses. `folder-remote.svg`, `torrent-start.svg` and
`torrent-start-forced.svg` match Ionicons references, while `ip-blocked.svg`
matches La-Capitaine. Their historical family credits and GPL/MIT grants remain
recorded together. Original notices and upstream AUTHORS are retained.

## Fixed sources and evidence

- **flag-icons v7.2.3**: all 270 SVGs match `flags/4x3` byte for byte. Archive
  SHA-256: `501c7ff41a4c9919614feb9546531e081b614a57e944e03b85e7ea02f03ce084`.
- **La-Capitaine v0.6.1**: commit
  `1717f4d846cff745895ccdefbd65ba3726c20064`; original `LICENSE`, `COPYING`,
  README and Credits retained.
- **Ionicons v5.5.2**: commit `24caaad7d988b0aec02f6a265fd92bee499b0422`;
  original MIT notice and reference SVGs retained.
- **flow-icon**: artist repository commit
  `20c12526cdbb2da30c2b877a17e7ae8282d9a485`; original BSD notice retained.
- **Font Awesome 5.15.4**: commit `7d3d774145ac38663f6d1effc6def0334b68ab7e`;
  `svgs/solid/sync-alt.svg`, its attribution comment and original license retained.

[geometry-audit.json](geometry-audit.json) links 89 non-flag inputs to 62 segment
comparisons, ten fixed-source SVG adaptations, one exact recoloring, 15
primitive constructions and one generated ICO. References such as
`reference-*.svg.txt` retain source bytes; records identify archive members,
fixed commits and archive/source hashes. The remaining four non-flag files are
the logos documented in [upstream-evidence.txt](upstream-evidence.txt).

The optional geometry check uses svgelements 1.9.6 to compare complete Shape
segment sequences, Bezier control points and arc samples after recorded
axis-aligned transforms. Tolerance is at most 0.001 target units, or 0.0001 for
Font Awesome. Styling, strokes, clipping, filters and rendered-pixel equality
are excluded. Source identification does not establish a license grant; the
retained notices supply the terms. Exact historical download versions and
earlier per-glyph ancestry are not inferred from matching references.

[source-comparisons.json](source-comparisons.json) and
[family-source-map.json](family-source-map.json) preserve historical comparison
records. They may refer to removed drawings; `artwork-manifest.json` identifies
the current inputs. Copyright and source records do not grant permission to
use qBittorrent trademarks; derived branding requires a separate trademark
decision.

## Check and update

Run from the repository root:

```powershell
python -B tools/check_artwork_notices.py
python -B tools/check_artwork_notices.py --flag-archive C:/path/to/flag-icons-7.2.3.tar.gz
python -m pip install svgelements==1.9.6
python -B tools/check_artwork_geometry.py
```

The notice check uses Python's standard library to check paths, aliases,
current/evidence hashes, source coverage and generated notices. The optional
archive check compares all 270 flags and their MIT notice without extracting
the archive. The geometry check reproduces the 89 recorded comparisons.

Review resource changes and update their source records and hashes before
using `--write-notices` to regenerate the offline text. Extend the inventory
when adding QRC or native image inputs. Regenerate the document ICO with
`node tools/generate-app-icon.cjs --file-icon` (Node.js and sharp required).
