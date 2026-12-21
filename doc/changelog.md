# Changelog

## 0.1.3 — Unreleased

This is the current source target, not a published release or an accepted
candidate. Release packaging, corresponding-source delivery and end-to-end
acceptance must be recorded separately before publication.

### About window and release SBOM

- Replace the old About presentation with native Qt category navigation and
  Overview, Licenses, Authors and Credits, Compatibility and Build Information
  pages. Keep the window non-modal and single-instance, starting on Overview
  each time, with version and complete-build-information copy actions.
- Give the About window a 920×680 default size (bounded by 90% of the available
  screen and scaled by font metrics) and allocate two-fifths of the Licenses
  splitter to the component tree, so component names and license reading stay
  usable.
- Use the version-controlled, component-level SPDX 2.3 `Qbitra.spdx.json` as the
  source for component and license facts. Distinguish actual selected licenses
  from upstream alternatives, retain SPDX expressions and LicenseRef text, and
  provide offline full texts and component/license-ID filtering.
- Embed the release SBOM and require identical copies in the source archive and
  Windows portable-package root. Extend the existing consistency and legal-bundle
  integrity checks to reject missing or changed required material.
- Group project authors, original AUTHORS, qBittorrent acknowledgments and
  translators, and third-party component links without changing original legal
  or attribution documents. Keep the existing WebAPI support component on the
  Compatibility page and detailed provenance on Build Information.
- Keep document failures visible locally and restrict internal document links
  to allowed targets; external link failures offer a copyable URL.
- Update Qbitra-authored documentation and Simplified Chinese UI text for 0.1.3.
  Localized legal explanations remain informal; English originals take
  precedence. Historical changelog entries and screenshots are retained.

### Validation boundary

The intended artifact names are `Qbitra-0.1.3-windows-x64.zip` and
`Qbitra-0.1.3-source.zip`; their availability is not claimed here. Local automated
checks do not substitute for real Windows visual, screen-reader or live-server
acceptance. Existing server-compatibility limits remain in effect; no runtime
dependency update or broader WebAPI support is implied by the About/SBOM work.

## 0.1.2 — 2026-12-05

### Fixes and maintenance

- Set qBittorrent 5.3.1 / WebAPI 2.16.2 as the stable adaptation reference,
  while preserving the historical 5.3.0 source import and Qbitra 0.1.2 version.
- Rewrite About and add a searchable offline WebAPI support page with actual
  routes, version gates and client uses. Preserve version-gated basic management
  for legacy 3.2.x–3.3.x and 4.0.x servers; 3.1.x Digest/JSON remains unsupported.
- Correct Stats time units to microseconds, adapt metadata source encoding at
  5.3.1, validate new web-seed URLs without blocking cleanup of old entries,
  render RSS descriptions as plain text and display optional engineFullName.
- Keep validation boundaries explicit: the 5.3.1 live smoke was partial and the
  existing cell-render pixel baseline still fails. See upstream-reference.md.
- Correct the distributed artwork notice copies, upstream copyright years and
  SPDX/REUSE metadata. `reuse lint` now covers the full source tree.
- Extend the About dialog's license bundle check to the standard license texts,
  upstream licensing notice and credit documents; fix document navigation.
- Refresh the README and main-window screenshot, and add the LGPL-3.0-only text.
- Add a Behavior option for number and date formatting: follow the system
  locale, or use the interface language with Latin digits.
- Remove the duplicated number/date format row and include the remaining control
  in the keyboard order, skipping disabled color-scheme entries.
- Make number/date formatting follow the language actually loaded, so a pending
  restart selection or an unavailable language pack no longer changes it when
  unrelated options are saved.
- Apply the number and date format choice to numeric and date input controls, so
  spin boxes and date/time fields no longer fall back to the system locale.
- Treat default-theme editing as a draft returned by the editor; Apply or OK
  commits it. Cancel discards unapplied edits, and theme files are replaced as a
  staged, recoverable collection that preserves unknown settings and unrelated
  files.

## 0.1.1 — 2026-12-02

### Features

- A searchable tag chooser shared by torrent-file and link add dialogs, with
  multiple selection, custom names and preserved drafts. Sending tags with an
  add request requires WebAPI 2.6.2 or newer.
- File and folder renaming in the add preview on WebAPI 2.14.0 or newer. Qbitra
  adds the torrent stopped, verifies the new task and its content, renames paths
  sequentially, then applies the selected start state without changing the
  info-hash.
- A searchable server-capability reference with 108 entries, English and
  Simplified Chinese text, version requirements and usage limits. Availability
  follows the connection's reported versions; permissions, server configuration
  and installed plugins can impose further restrictions.
- RSS conflict detection and draft recovery, bounded article-read writes with
  exact readback, date ordering across selected feeds, and safe article links.
  Torrent links and info hashes use the normal add workflow.

### Fixes and maintenance

- Preserve search-result URLs and plugin identity through metadata preview.
  Suppress historical error notifications when connecting, and keep task menus
  usable while a reconnect handshake is incomplete.
- Read and write legacy RSS content-layout settings correctly, and verify
  imported rules by their configuration rather than their names alone.
- Correct nested content progress, decimal availability and relative activity
  labels. Reject malformed sync collections before changing state.
- Preserve literal backslashes in POSIX server paths, reject invalid saved
  ports without overwriting the original configuration, guard piece-geometry
  arithmetic and escape filenames in rich-text tooltips.
- Refresh DHT status and themed action icons, and apply secondary sort changes.
- Remove unused local-engine branches and interfaces, share profile validation
  and lookup logic, and include regression tests, HTTP fixtures and native
  layout probes in the source archive.

### Known limitations

- The Windows binary is unsigned. Runtime validation has focused on Windows;
  macOS, Linux, real-server compatibility and sustained real-world transfer
  acceptance remain unverified. See [development and testing](development.md)
  for test requirements and validation boundaries.
- Renaming from the add preview is a staged workflow. Failed requests or an
  interrupted session stop further requests; completed writes are not rolled back or
  replayed. Inspect the server result before retrying.
- RSS rule saves check for concurrent changes before writing, but the WebAPI
  has no atomic compare-and-swap. Another client can change a rule between the
  final read and write.
- Resuming a local file download receives the existing prefix again instead
  of using HTTP Range. Atomic saving needs temporary disk space. Disconnecting
  or switching servers clears the local download queue.

See [upstream parity](upstream-parity.md) for supported workflows and additional
server capability boundaries.
