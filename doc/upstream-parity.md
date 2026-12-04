# Server workflows and limits

Qbitra targets qBittorrent 4.0.0–5.3.0, using qBittorrent 5.3.0 and WebAPI
2.16.2 as its reference. Operations depend on the reported WebAPI version,
server settings, permissions and installed plugins. **Help → Server
capabilities…** explains the current connection's requirements without probing
endpoints or running the listed actions.

Save paths and file operations refer to the server. The 5.3.0 WebAPI does not
provide arbitrary remote filesystem access or host shutdown controls. See
[Using Qbitra](usage.md) for connection and interface instructions, and the
[changelog](changelog.md) for 0.1.1 changes and validation limits.

## Downloading completed files

On WebAPI 2.16.0 or later, select completed files or folders in **Content** and
choose **Download to this computer…**. Files are queued sequentially and saved
with unique local names; existing files are preserved. Pause retains the queue.
**Cancel queue** clears
it while keeping any partial download. Disconnecting or switching servers also
clears the queue.

Partial downloads use adjacent `.qbitra-part` and `.qbitra-part.json` files.
Choose the same destination to resume. Qbitra validates the saved server,
torrent and file identity, then compares the saved prefix with the server
response. The server resends that prefix, so resume does not save bandwidth
through HTTP Range.

A separate staging file protects the destination during atomic saving; allow
space for both copies. Successful completion removes the partial files. Delete
both partial files to discard an unfinished download permanently.

## Search and add confirmation

Search jobs run on the server. Qbitra can start, reopen, stop and remove them.
Adding a result opens the standard add dialog with its search plugin retained
for metadata retrieval and submission. Nothing is added until **Download** is
selected.

**Show added torrents** becomes available when the returned task IDs appear in
server synchronization. Older add responses or pending HTTP fetches may not
provide task IDs; the result dialog explains when confirmation is unavailable.

## Renaming from the add preview

On WebAPI 2.14.0 or newer, preview one torrent and use **Rename selected…** or
**F2**. Folder changes include descendants. **Reset names** restores original
names while preserving file selection and priority.

Renamed content uses **Original** layout and an explicit final start state;
after editing, the default is **Add stopped**. Qbitra adds the torrent stopped,
confirms its identity and content, renames and verifies each path, then applies
that state. The info-hash is preserved and local content is not transferred.

An existing torrent, unconfirmed task ID, content mismatch, request failure or
interrupted session stops further rename and start requests. Completed writes
are not rolled back or replayed. Another client can modify the same task during
this workflow; inspect the server before retrying.

## RSS writes and article links

Before saving a rule, Qbitra reads its current definition, preserves matching
history, and detects configuration changes, deletion or name collisions. The
draft is retained for review. The WebAPI has no atomic compare-and-swap, so a
concurrent edit between the final read and write remains possible.

Article-read updates use exact feed paths and article IDs, run serially and
verify server readback. Failed writes stop the queue; refreshing does not replay
them. Torrent links open the add workflow. Article-body links are limited to
HTTP(S), and embedded remote resources remain disabled.
