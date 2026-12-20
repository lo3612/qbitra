<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Upstream reference and migration scope

## Stable reference

Qbitra's stable qBittorrent reference for this migration is:

- Repository: https://github.com/qbittorrent/qBittorrent
- Version: `5.3.1`
- Release tag: `release-5.3.1`
- Annotated tag object: `a9c7d3a041c82b86d54e11a80f9ad481a1d8756d`
- Peeled release commit: `f3cfbccd42dc07e7aa174b525f6d6dfd2d0595a0`
- WebAPI: `2.16.2`

The annotated tag object identifies the tag itself; the peeled commit identifies
the release source tree. Neither replaces the historical qBittorrent **5.3.0**
import commit, `9213075dd5f7b352208361c6a84c1c115efc898e`. The reference pin
does not rewrite parent commits, move published tags, change the retained
historical `QBT_VERSION*`, or merge the complete upstream 5.3.0–5.3.1 range.
Qbitra's separate current source target is **0.1.3 (unreleased)** for the About
window and release-SBOM work; it is not an upstream version or a release
acceptance claim. Original notices and contributor attribution remain intact;
see [distribution provenance](distribution.md#project-and-releases).

### Shared build metadata

`cmake/upstream-reference.cmake` defines the import and reference pins used by
both generated `qbitra_upstream.h` and `build-info.json`. The header is generated
under `generated/` in the build directory. Its configure time uses the existing
UTC `QBITRA_CONFIGURED_AT` timestamp, also recorded as `configuredAtUtc` in JSON.
See [development](development.md#source-and-version) for the header contract.

The JSON keeps all old keys and types: in particular, `upstreamBaseline`
remains the historical SHA string, not the 5.3.1 reference commit. Its new
`historicalImport` record contains `version` and `commit`, while
`stableUpstreamReference` contains `repository`, `version`, `tag`, `tagObject`,
`commit` and `webapiVersion`. Qbitra's own version, source revision and dirty
state describe the client build; these pins do not identify the connected server.

## Supported scope and discovery

The two adapters have different scopes; neither provides every feature on
every release:

- **Legacy adapter:** qBittorrent **3.2.x–3.3.x** and **4.0.0–4.0.4** use the
  integer API family with version-gated basic management. The qBittorrent
  **3.1.x** Digest/JSON API is not implemented.
- **Current adapter:** qBittorrent **4.1+**, using **WebAPI 2.x** with per-feature
  gates based on the reported application and API versions. A recognized 2.x
  version alone is not a declaration of full protocol support. Server settings,
  permissions and installed plugins also affect availability.

**Help > About > Compatibility** summarizes the adapter scope.
**Help > About > Build Information** distinguishes historical import metadata
from the stable reference and local Qbitra build. **Help > Server capabilities…**
describes requirements and limits for individual features on
the current connection, without probing endpoints or running actions. Neither
the stable baseline nor these views certifies full support or live validation.

## Adaptation policy

Qbitra is a native remote Qt client. Upstream changes are therefore classified before adaptation:

- **Client:** implement or test in Qbitra's remote transport and Qt UI.
- **Server:** obtain through a qBittorrent 5.3.1 server and validate through WebAPI behavior.
- **Both:** test the client request/response contract against the server.

The current migration slice includes:

- Stats performance values displayed in microseconds (`average_time_queue` and `request_latency`).
- Form/URI encoding regression coverage for metadata and URL-bearing operations.
- Strict Web seed URL validation so malformed or credential-bearing new URLs are not submitted. Valid existing URLs containing credentials can still be identified for removal or replacement with a credential-free URL.
- Plain-text RSS article descriptions; article links remain manually restricted to safe HTTP(S), magnet, and torrent sources.
- Optional `engineFullName` display with an `engineName` fallback; search downloads continue using the original plugin identifier.

The following qBittorrent changes are server or native-application changes and are not copied into Qbitra: download-engine and resume-storage internals, lock-file and shutdown internals, libtorrent defaults, native WebUI JavaScript, native GUI drag/drop implementation, platform packaging, and upstream translation catalogs.

## Research-only forward compatibility

qBittorrent master / the 5.4.0 alpha direction is tracked separately for
research and design only, using this pinned snapshot:

- Reference commit: `7f4ba7c35dcd1a1d9c375400a9632f2fdceeaa0d`
- WebAPI: `2.17.0`

This is not the stable reference or a supported 2.17 protocol claim. Reading an
optional `engineFullName` for display, with an `engineName` fallback, does not
add 2.17 protocol or authentication support; request identity still uses the
original plugin identifier. Torrent error reasons, metadata cancellation,
`X-API-Key` and optional preference fields remain separate research work and
must not be inferred from the display-only fallback or enabled on older servers.

## Validation boundary

Loopback Qt HTTP fixtures verify Qbitra's request construction and state
handling; they do not establish compatibility with a live qBittorrent server.
Earlier isolated loopback live-server probes provide partial evidence only:
some representative versions passed a bounded workflow, while others failed
or were blocked. In particular, prior qBittorrent **4.0.0**, **4.0.4** and
**4.1.4** runs failed file-priority readback; those runs must not be relabeled
as passes. Those results are not a pass-all matrix, full feature coverage or
acceptance of the 5.3.1 reference.

The Windows localhost smoke run against qBittorrent **5.3.1** / WebAPI **2.16.2**
was partial: 11 checks passed, 2 did not pass and 2 groups were not verified.
The passing checks include login and synchronization, metadata retrieval and
export with reserved characters, RSS, and local test file downloads. The
web seed edit case was blocked by a URL with an unescaped space, and the label
update case used a tag that had not been created first. This does not establish
full compatibility. Firefox drag-and-drop and the other untested workflows
remain outside the validation claim.
