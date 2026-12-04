# Changelog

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
