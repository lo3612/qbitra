// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "apicompatibilitycatalog.h"

#include <algorithm>

#include <QCoreApplication>
#include <QSet>

using namespace Qt::Literals::StringLiterals;

namespace
{
    using namespace Remote;

    // Keep the existing translation context when presenting these entries in About.
    class ServerCapabilityStrings
    {
        Q_DECLARE_TR_FUNCTIONS(Remote::ServerCapabilitiesDialog)

    public:
        static QList<APICapabilityEntry> catalog();
    };

    class CompatibilityStrings
    {
        Q_DECLARE_TR_FUNCTIONS(Remote::APICompatibilityCatalog)

    public:
        static QList<APIEndpointEntry> endpoints();
        static QList<APICapabilityEntry> parameters();

        static QString apiMinimum(const QString &version);
        static QString appAndAPIMinimum(const QString &application, const QString &api);
        static QString appMinimumForV2(const QString &version);
        static QString legacyMinimum(const QString &version);
        static QString v2OrLegacyMinimum(const QString &version);
        static QString v2WithoutGate();
    };
}

QList<Remote::APICapabilityEntry> ServerCapabilityStrings::catalog()
{
    const QString transfers = tr("Transfers and files");
    const QString organization = tr("Organization and sharing");
    const QString discovery = tr("Search and RSS");
    const QString administration = tr("Server administration");
    const QString limits = tr("Client boundaries");
    const QString basic = tr("Legacy API or WebAPI 2.x");
    QList<APICapabilityEntry> result;
    result.reserve(109);
    const auto row = [&result](const QString &category, const QString &name, const QString &icon,
        const QString &requirement, const QString &description, const std::optional<Operation> operation,
        const std::optional<Feature> feature = std::nullopt,
        const std::optional<LegacyFeature> legacyFeature = std::nullopt)
    {
        result.append({category, name, icon, requirement, description, operation, feature, legacyFeature});
    };
    row(transfers, tr("Metadata preview"), u"view-preview"_s, u"WebAPI 2.11.9+"_s,
        tr("Preview magnet, URL or local .torrent metadata in the add dialog before submission. Metadata retrieval runs on the server and may take time or fail when sources are unavailable."), Operation::FetchMetadata);
    row(transfers, tr("File downloads, queue and resume"), u"download"_s, u"WebAPI 2.16.0+"_s,
        tr("In Content, download selected completed files or folders to this computer. The local queue supports pause and resume. Resume receives the saved prefix again, so it does not save bandwidth; allow extra local disk space for atomic saving. Disconnecting or switching servers clears the queue."), Operation::TorrentDownloadFile);
    row(discovery, tr("Search result add options"), u"edit-find"_s, u"WebAPI 2.16.0+"_s,
        tr("Open the add dialog with the result and its search plugin. The client uses this version gate for the workflow but sends the confirmed add through torrents/add, not search/downloadTorrent. Older add responses may not identify the resulting task."), Operation::SearchDownloadTorrent);
    row(transfers, tr("Separate save and temporary paths"), u"set-location"_s, u"WebAPI 2.16.2+"_s,
        tr("Set final and incomplete download paths separately for existing torrents. Paths belong to the server; automatic management and server filesystem permissions may affect the result."), Operation::SetTorrentDownloadPath);
    row(administration, tr("Server cookies"), u"browser-cookies"_s, u"WebAPI 2.16.2+"_s,
        tr("Manage cookies used by the server for HTTP downloads. These are separate from Qbitra's login session. Cookie values may contain credentials; share them only with trusted servers."), Operation::ServerCookies);
    row(administration, tr("Test email"), u"mail-inbox"_s, u"WebAPI 2.16.2+"_s,
        tr("Send a test email from server settings. Configure the server's SMTP host, credentials and recipient first; delivery depends on the mail service."), Operation::SendTestEmail);
    row(administration, tr("Network interface and address lists"), u"network-connect"_s, u"WebAPI 2.16.2+"_s,
        tr("Select from interfaces and addresses reported by the server. The list describes the remote host, not this computer. Binding to an unavailable interface can interrupt server transfers."), Operation::NetworkInterfaceList);
    row(discovery, tr("RSS rule import and export"), u"application-rss"_s, u"WebAPI 2.16.2+"_s,
        tr("Import or export RSS download rules as a local file. Review replacement conflicts before importing; referenced feed URLs and server paths must also exist on the destination server."), Operation::RSSImportRules);
    row(discovery, tr("RSS feed refresh interval"), u"view-refresh"_s, u"WebAPI 2.16.0+"_s,
        tr("Set a refresh interval for an individual RSS feed. RSS must be enabled on the server; feed availability and server scheduling still apply."), Operation::RSSSetFeedRefreshInterval);
    row(discovery, tr("RSS rule cloning"), u"edit-copy"_s, u"WebAPI 2.15.4+"_s,
        tr("Clone a selected RSS download rule under another name, then edit its conditions and destination before use."), Operation::RSSCloneRule);
    row(transfers, tr("Remote directory browsing"), u"folder-remote"_s, u"qBittorrent 5.0+ / WebAPI 2.11.2+"_s,
        tr("Browse server directories when choosing a remote path. Only directories exposed to the qBittorrent process are visible; this is not general remote filesystem access."), Operation::DirectoryContent);
    row(transfers, tr("Torrent export"), u"fileicon"_s, CompatibilityStrings::appAndAPIMinimum(u"4.5.0"_s, u"2.8.11"_s),
        tr("Export .torrent metadata for selected transfers to this computer. This does not download their content. Magnet transfers need metadata before export can succeed."), Operation::ExportTorrent);
    row(transfers, tr("Torrent creator"), u"torrent-creator"_s, u"qBittorrent 5.0+ / WebAPI 2.11.2+"_s,
        tr("Create torrents from files on the server, view existing creation jobs and retrieve the resulting .torrent file. Local source files must first be made accessible to the server."), Operation::CreatorAddTask);
    row(transfers, tr("Session pause and resume"), u"pause-session"_s, u"qBittorrent 5.3+ / WebAPI 2.16.2+"_s,
        tr("Pause or resume the remote BitTorrent session without changing each task's stopped state. This affects all transfers on that server. The client uses a conservative compatibility requirement."), Operation::PauseSession);
    row(transfers, tr("Add torrents and magnets"), u"list-add"_s, basic,
        tr("Submit magnet links, HTTP URLs or local .torrent files to the connected server. Downloading and seeding happen there; selecting a local .torrent uploads its metadata, not its content."), Operation::AddTorrentFiles);
    row(transfers, tr("Task controls and speed limits"), u"torrent-start"_s, basic,
        tr("Start, stop, force-start, recheck or remove remote tasks and set speed limits. Deleting remote files is destructive. Global limits apply to the server, not just this client."), Operation::Start);
    row(transfers, tr("Torrent queue priority"), u"queued"_s, basic,
        tr("Move tasks up, down, to the top or to the bottom of the server queue. Queueing must be enabled in server settings; force-started tasks bypass normal queue limits."), Operation::QueueTop);
    row(transfers, tr("Content priorities"), u"go-up"_s, basic,
        tr("Choose which torrent files to download and their priorities in Content. File indexes and multi-file requests are adapted to the connected API; metadata must be available first."), Operation::FilePriority);
    row(transfers, tr("Rename files after adding"), u"edit-rename"_s, u"WebAPI 2.4.0+"_s,
        tr("Rename files in an existing torrent's Content view. Older servers use file indexes; newer ones use paths. Configuring names before submission uses the separate staged add workflow on newer servers."), Operation::RenameFile);
    row(transfers, tr("Rename folders after adding"), u"directory"_s, tr("WebAPI 2.8.0+; also 4.3.3 / 2.7.0"),
        tr("Rename a folder in an existing torrent. The client also supports qBittorrent 4.3.3 with WebAPI 2.7.0, which exposes the path-based rename API."), Operation::RenameFolder);
    row(organization, tr("Tags"), u"tags"_s, u"WebAPI 2.3.0+"_s,
        tr("Create and remove server tags, or assign and unassign them for selected torrents. Tags are shared with other clients connected to the same server."), Operation::AddTags);
    row(organization, tr("Category save paths"), u"view-categories"_s, u"WebAPI 2.1.0+"_s,
        tr("Create or edit a category's server save path. Automatic torrent management can relocate affected tasks. Older APIs have additional category-editing restrictions to preserve existing options."), Operation::EditCategory);
    row(organization, tr("Edit and remove trackers"), u"trackers"_s, u"WebAPI 2.2.0+"_s,
        tr("Edit or remove trackers for an existing torrent. Tracker URLs may contain private passkeys; avoid sharing them. Adding trackers is also supported on the legacy API."), Operation::EditTracker);
    row(organization, tr("Tracker tiers"), u"trackers"_s, u"WebAPI 2.13.0+"_s,
        tr("Edit tracker tier numbers where the server supports the tier parameter. Earlier APIs can edit a URL but cannot apply a new tier through this operation."), Operation::EditTracker, Feature::TrackerTiers);
    row(organization, tr("Edit web seeds"), u"application-url"_s, u"WebAPI 2.11.4+"_s,
        tr("Add, edit or remove HTTP web seeds for existing torrents. The server must be able to reach the supplied URLs."), Operation::AddWebSeeds);
    row(organization, tr("Add and ban peers"), u"peers"_s, u"WebAPI 2.3.0+"_s,
        tr("Add peer endpoints or ban selected peers on the server. Banning affects server connections; it is not a firewall rule on this computer."), Operation::AddPeers);
    row(transfers, tr("Per-piece availability"), u"view-statistics"_s, u"WebAPI 2.15.1+"_s,
        tr("Show availability for individual torrent pieces when reported by the server. Earlier versions provide an average availability instead of this detailed view."), Operation::TorrentPieceAvailability);
    row(organization, tr("Torrent share limits"), u"ratio"_s, u"WebAPI 2.x"_s,
        tr("Set per-torrent ratio and seeding-time limits, including batch edits. Inactive-time limits, limit actions and sharing modes have additional version requirements and are enabled separately in the editor."), Operation::SetTorrentShareLimits);
    row(organization, tr("Category share limits"), u"ratio"_s, u"qBittorrent 5.3+ / WebAPI 2.16.2+"_s,
        tr("Set category-level sharing limits in the category editor. The client uses a conservative requirement for preserving category options and applying sharing modes."), Operation::SetCategoryShareLimits);
    row(transfers, tr("Free space at a server path"), u"folder-remote"_s, u"WebAPI 2.15.2+"_s,
        tr("Check available space for a selected server path. The result describes the server filesystem, not the free space on this computer."), Operation::FreeSpaceAtPath);
    row(transfers, tr("Save prefetched metadata"), u"fileicon"_s, u"WebAPI 2.11.9+"_s,
        tr("Save metadata retrieved during the add preview as a local .torrent file. A successful metadata preview is required; no torrent content is downloaded by this action."), Operation::TorrentSaveMetadata);
    row(discovery, tr("RSS feeds and download rules"), u"application-rss"_s, u"WebAPI 2.x"_s,
        tr("Manage server feeds, articles and automatic download rules, and preview matching articles. RSS and automatic downloading must be enabled in server settings for rules to run."), Operation::RSSItems);
    row(discovery, tr("Refresh RSS feeds"), u"view-refresh"_s, tr("qBittorrent 4.1.8+ / WebAPI 2.x"),
        tr("Request a feed refresh on the server. Feed errors, network access and server-side scheduling can still delay new articles."), Operation::RSSRefreshItem);
    row(discovery, tr("Mark RSS articles as read"), u"rss_read_article"_s, u"WebAPI 2.5.1+"_s,
        tr("Mark RSS articles as read on the server. Read state is shared with other connected clients."), Operation::RSSMarkAsRead);
    row(discovery, tr("Change an RSS feed URL"), u"insert-link"_s, u"WebAPI 2.9.2+"_s,
        tr("Replace an existing feed's URL. Check related rule subscriptions and confirm that the new feed is reachable from the server."), Operation::RSSSetFeedURL);
    row(discovery, tr("Search jobs and plugins"), u"plugins"_s, CompatibilityStrings::appAndAPIMinimum(u"4.1.4"_s, u"2.1.1"_s),
        tr("Start, revisit, stop and remove server search jobs; install, update, enable or remove search plugins. Search requires working plugins and their runtime dependencies on the server. Install only trusted plugins."), Operation::SearchStart);
    row(administration, tr("Server preferences"), u"configure"_s, basic,
        tr("Read exposed server settings. Changes require WebAPI 2.6.1 or later; older servers remain read-only in this client. Newer settings are shown or enabled only when the server reports or supports them."), Operation::Preferences);
    row(administration, tr("Execution and peer logs"), u"help-contents"_s, u"WebAPI 2.x"_s,
        tr("View execution and peer log entries returned by the server. Retention and enabled log categories depend on server settings; logs may contain paths and IP addresses."), Operation::LogMain);
    row(administration, tr("Stop remote qBittorrent"), u"application-exit"_s, u"WebAPI 2.x"_s,
        tr("After explicit confirmation, stop the remote qBittorrent process. Active transfers stop and this client disconnects. This does not shut down or restart the remote operating system."), Operation::ShutdownServer);
    row(transfers, tr("Transfer list and statistics"), u"view-statistics"_s, basic,
        tr("Synchronize the remote transfer list, progress, speeds and session statistics. Values describe the server and refresh at the connection's polling interval; they are not measurements of this computer."), Operation::MainData);
    row(transfers, tr("Torrent properties and progress"), u"view-statistics"_s, basic,
        tr("Inspect a selected torrent's sizes, transfer totals, ratio, timing and other properties returned by the server. Available fields depend on the server version and whether metadata has arrived."), Operation::TorrentProperties);
    row(transfers, tr("Peer connection details"), u"peers"_s, CompatibilityStrings::v2OrLegacyMinimum(u"10"_s),
        tr("Inspect peers, connection flags, client names, progress and transfer speeds for a selected torrent. The view describes the server's peer connections; fields may be absent on older servers."), Operation::TorrentPeers);
    row(transfers, tr("Content tree and file progress"), u"fileicon"_s, basic,
        tr("Browse a torrent's folders and files with sizes, priorities and completion progress. A magnet must obtain metadata before its content tree can be displayed."), Operation::TorrentFiles);
    row(transfers, tr("Piece completion map"), u"checked-completed"_s, CompatibilityStrings::v2OrLegacyMinimum(u"14"_s),
        tr("Show which torrent pieces are missing, downloading or complete. This completion map is separate from per-piece availability, which describes copies reported by peers and requires a newer API."), Operation::TorrentPieceStates);
    row(transfers, tr("Rename torrent display name"), u"edit-rename"_s, CompatibilityStrings::v2OrLegacyMinimum(u"16"_s),
        tr("Change the name shown for an existing torrent in the transfer list. This does not rename its files or folders on the server; use Content for those operations."), Operation::RenameTorrent);
    row(transfers, tr("Move remote content"), u"set-location"_s, CompatibilityStrings::v2OrLegacyMinimum(u"16"_s),
        tr("Move a torrent's content to another save location on the server. Enter a remote path, allow time for the move and check server permissions. Automatic management may determine or change the destination."), Operation::SetLocation);
    row(organization, tr("Automatic torrent management"), u"configure"_s, CompatibilityStrings::v2OrLegacyMinimum(u"16"_s),
        tr("Let the server manage a torrent's save location using its category and automatic-management settings. Enabling this can move existing content; review the server's category paths first."), Operation::AutomaticManagement);
    row(transfers, tr("Sequential download"), u"go-down"_s, basic,
        tr("Prefer downloading pieces in sequence for selected torrents. Peer availability still controls what can be fetched; this option does not guarantee uninterrupted media playback."), Operation::SequentialDownload);
    row(transfers, tr("First and last piece priority"), u"go-top"_s, basic,
        tr("Prioritize the first and last pieces of selected torrents. This may help inspect some media formats, but does not change file selection or guarantee that a file is playable."), Operation::FirstLastPiecePriority);
    row(organization, tr("Super seeding"), u"upload"_s, basic,
        tr("Enable the server's super-seeding mode for selected torrents. Use it for completed content when distributing an initial copy; results depend on peer behavior and the server's torrent engine."), Operation::SuperSeeding);
    row(organization, tr("Force reannounce"), u"reannounce"_s, u"WebAPI 2.0.2+"_s,
        tr("Ask the server to announce selected torrents to their trackers again. Tracker minimum intervals and server throttling still apply; the request cannot force a tracker to respond."), Operation::Reannounce);
    row(transfers, tr("Alternative speed limits"), u"speedometer"_s, basic,
        tr("Switch the server between normal and alternative speed limits. The mode affects all transfers on that server and may also be changed by its configured schedule or another client."), Operation::ToggleSpeedLimits);
    row(transfers, tr("Per-torrent download limit"), u"download"_s, basic,
        tr("Set a download speed cap for selected torrents. The server's global limits and queue rules still apply, so a per-torrent cap is not a promised download speed."), Operation::TorrentDownloadLimit);
    row(transfers, tr("Per-torrent upload limit"), u"upload"_s, basic,
        tr("Set an upload speed cap for selected torrents. The server's global limits still apply; changing this value does not change ratio or seeding-time limits."), Operation::TorrentUploadLimit);
    row(organization, tr("Assign or remove a torrent category or label"), u"view-categories"_s, CompatibilityStrings::v2OrLegacyMinimum(u"6"_s),
        tr("Assign or clear a category for selected torrents, or a label on legacy API 6–9. This does not delete the category. With automatic management enabled, changing a category can move content on the server."), Operation::SetCategory);
    row(organization, tr("Add trackers"), u"trackers"_s, basic,
        tr("Add tracker URLs to an existing torrent. This action is also supported by the legacy API, unlike editing or removing trackers. Private tracker URLs can contain account passkeys."), Operation::AddTrackers);
    row(transfers, tr("Explicit save path when adding"), u"set-location"_s, u"WebAPI 2.2.0+"_s,
        tr("Choose an explicit server save path in the add dialog while overriding the server's default automatic management. Older APIs cannot reliably preserve that choice, so this client restricts the option."), Operation::AddTorrentFiles, Feature::ExplicitAddSavePath);
    row(transfers, tr("Structured add results and task IDs"), u"task-complete"_s, u"WebAPI 2.14.0+"_s,
        tr("Read structured add counts and returned torrent IDs to identify submitted tasks. A returned ID still needs to appear in server synchronization before the client can select the task; an accepted HTTP fetch may finish later."), Operation::AddTorrentURLs, Feature::StructuredAddResult);
    row(transfers, tr("Reliable HTTP-add acceptance"), u"application-url"_s, u"qBittorrent 4.1.4+ / WebAPI 2.x"_s,
        tr("Interpret HTTP URL submission responses using the server's corrected acceptance behavior. Earlier servers can report failure after starting the fetch; acceptance is not proof that metadata retrieval or torrent creation has completed."), Operation::AddTorrentURLs, Feature::ReliableHTTPAddAcceptance);
    row(transfers, tr("Multi-file priority requests"), u"go-up"_s, u"WebAPI 2.2.0+"_s,
        tr("Update several file priorities in one server request. Older APIs remain usable: the client sends individual file-priority requests instead. Metadata is required in either case."), Operation::FilePriority, Feature::MultipleFilePriorities);
    row(transfers, tr("Stable file-index responses"), u"fileicon"_s, u"WebAPI 2.8.2+"_s,
        tr("Use explicit file indexes returned by the server to map content rows to file operations. Older APIs use response order as a compatibility fallback; this entry describes the newer response format."), Operation::TorrentFiles, Feature::FileIndexes);
    row(organization, tr("Encoded tracker URL removal"), u"list-remove"_s, u"qBittorrent 5.0.4+ / WebAPI 2.2.0+"_s,
        tr("Encode each tracker URL for servers that decode removal parameters individually, preserving special characters. Earlier supported servers use original URLs instead; an unavailable status here does not mean tracker removal itself is unavailable."), Operation::RemoveTrackers, Feature::TrackerRemoveEncodedURLs);
    row(organization, tr("Partial category updates"), u"view-categories"_s, u"WebAPI 2.16.2+"_s,
        tr("Update selected category fields while preserving its other options. Earlier category-edit APIs rebuild options, so this client restricts edits that could silently reset settings."), Operation::EditCategory, Feature::PartialCategoryEditing);
    row(administration, tr("Safe partial server-setting updates"), u"configure"_s, u"WebAPI 2.6.1+"_s,
        tr("Write only changed server preferences while preserving unrelated values. Earlier servers can reset settings during partial updates; this client blocks those writes rather than risking the existing configuration."), Operation::SetPreferences, Feature::SparsePreferences);
    row(organization, tr("Inactive seeding time limits"), u"ratio"_s, u"qBittorrent 4.6+ / WebAPI 2.9.2+"_s,
        tr("Set how long selected torrents may remain inactive while seeding, independently of their total seeding time. The editor supports server defaults and unlimited values. This client uses a conservative version requirement."), Operation::SetTorrentShareLimits, Feature::InactiveSeedingLimit);
    row(organization, tr("Per-torrent share-limit actions"), u"task-complete"_s, u"WebAPI 2.15.1+"_s,
        tr("Choose the action applied when selected torrents reach their sharing limits. Actions can stop or remove tasks and may delete remote content; review the chosen action before applying it."), Operation::SetTorrentShareLimits, Feature::TorrentShareLimitAction);
    row(organization, tr("Share-limit matching modes"), u"ratio"_s, u"qBittorrent 5.3+ / WebAPI 2.16.2+"_s,
        tr("Choose how ratio and seeding-time conditions combine when evaluating sharing limits. These modes affect when the limit action runs. This client enables them only on its conservatively verified server versions."), Operation::SetTorrentShareLimits, Feature::SharingLimitMode);
    row(discovery, tr("Move RSS feeds and folders"), u"application-rss"_s, u"WebAPI 2.x"_s,
        tr("Move a feed or folder within the server's RSS tree. These are RSS paths rather than filesystem paths; review rule feed subscriptions after reorganizing the tree."), Operation::RSSMoveItem);
    row(discovery, tr("RSS rule matching preview"), u"view-preview"_s, u"WebAPI 2.x"_s,
        tr("Preview articles that match an RSS rule using the server's matching logic. A match does not submit a download; automatic execution also depends on enabled rules, RSS settings and feed refreshes."), Operation::RSSMatchingArticles);
    row(administration, tr("Server build information"), u"network-server"_s, u"WebAPI 2.3.0+"_s,
        tr("Read the connected server's build and library information in server settings. This describes remote qBittorrent dependencies, separate from the local Qbitra build shown in About."), Operation::BuildInfo);
    row(administration, tr("Generate or rotate API key"), u"security-high"_s, u"WebAPI 2.16.2+"_s,
        tr("Generate an API key or replace the server's existing key after confirmation. Replacing a key invalidates the old one; update clients that use it and keep the new value secret."), Operation::RotateAPIKey);
    row(administration, tr("Revoke API key"), u"object-locked"_s, u"WebAPI 2.16.2+"_s,
        tr("Delete the server's API key after confirmation. Clients authenticated with that key lose access and must sign in using another supported method. This affects other clients using the same key."), Operation::DeleteAPIKey);
    row(organization, tr("Tracker status and details"), u"trackers"_s, basic,
        tr("Inspect tracker URLs, status, messages and peer counts returned for a torrent. Reading tracker details is supported even on older APIs that cannot edit or remove trackers. Treat private tracker passkeys as credentials."), Operation::TorrentTrackers);
    row(limits, tr("Remote operating system power controls"), u"preferences-desktop"_s, tr("Not applicable"),
        tr("This client cannot shut down, restart or suspend the remote operating system. Use the server's own administration tools. Stopping the qBittorrent process is a separate supported action."), std::nullopt);
    row(transfers, tr("Rename content before adding"), u"edit-rename"_s, u"WebAPI 2.14.0+"_s,
        tr("Preview one torrent, select a file or folder and press F2. Names are staged without changing the info-hash: add stopped using Original layout, verify the new task, rename and read back every change, then apply the chosen start state. Existing tasks are rejected. Failures stop the workflow without replaying writes or rolling back completed renames."), Operation::AddTorrentURLs, Feature::PreAddContentRename);
    row(transfers, tr("Select files before adding"), u"checked-completed"_s, u"WebAPI 2.11.9+"_s,
        tr("After previewing one source, select individual files or whole folders and assign Normal, High or Maximum priority. Only selected content is requested. Cached metadata must still be available; older servers use file selection after adding instead."), Operation::FetchMetadata, Feature::TorrentMetadata);
    row(transfers, tr("Content layout when adding"), u"directory"_s, u"WebAPI 2.7.0+"_s,
        tr("Keep the original torrent structure, create a subfolder or remove the top-level folder when adding. These are server paths. The staged rename workflow uses Original layout so that preview and server paths agree."), Operation::AddTorrentFiles, Feature::AddContentLayout);
    row(transfers, tr("Add at the top of the queue"), u"go-top"_s, u"qBittorrent 4.6+ / WebAPI 2.x"_s,
        tr("Place a new torrent at the top of the remote queue. Queueing must be enabled for this to affect scheduling; this option does not force a task to start."), Operation::AddTorrentFiles, Feature::AddQueueTop);
    row(transfers, tr("Add stopped or start immediately"), u"torrent-start"_s, CompatibilityStrings::v2OrLegacyMinimum(u"14"_s),
        tr("Choose the initial stopped state or inherit the server default. Legacy and WebAPI 2.x servers before qBittorrent 5.0 use paused; 5.x uses stopped. Queue rules still apply to started tasks."), Operation::AddTorrentFiles, std::nullopt, LegacyFeature::AddPaused);
    row(transfers, tr("Force-start when adding"), u"torrent-start-forced"_s, CompatibilityStrings::appAndAPIMinimum(u"5.1.0"_s, u"2.11.4"_s),
        tr("Use the forced parameter to start a new task outside normal queue limits."), Operation::AddTorrentFiles, Feature::AddForced);
    row(transfers, tr("Stop condition when adding"), u"torrent-start"_s, CompatibilityStrings::appAndAPIMinimum(u"4.5.0"_s, u"2.8.18"_s),
        tr("Use stopCondition to stop after metadata retrieval or file checking. The staged content-rename workflow disables stop conditions until verification finishes."), Operation::AddTorrentFiles, Feature::AddStopCondition);
    row(transfers, tr("Torrent display name when adding"), u"edit-rename"_s, CompatibilityStrings::v2OrLegacyMinimum(u"16"_s),
        tr("Use rename to override the new task's display name, without renaming its files or folders."), Operation::AddTorrentFiles, Feature::AddRename);
    row(transfers, tr("Temporary download path when adding"), u"set-location"_s, u"WebAPI 2.16.2+"_s,
        tr("In the add dialog, inherit the server temporary-path setting, disable it or specify a remote temporary directory. An explicit override uses manual management; final and incomplete paths can be different."), Operation::AddTorrentFiles, Feature::ExplicitTorrentDownloadPath);
    row(transfers, tr("Seed existing server content"), u"upload"_s, CompatibilityStrings::v2OrLegacyMinimum(u"14"_s),
        tr("For local .torrent inputs, seed mode assumes the corresponding content already exists at the remote destination. It does not upload local content and can skip the initial check. Disabled while staging content renames; use a normal check when unsure."), Operation::AddTorrentFiles, Feature::AddSeedMode, LegacyFeature::AddSkipChecking);
    row(transfers, tr("Batch torrent-file uploads"), u"list-add"_s, basic,
        tr("Submit multiple local .torrent files with shared add options, including files with identical basenames. qBittorrent 4.1.0 is handled with separate upload requests to avoid its multipart parser losing files. Outcomes can be partial; writes are not replayed."), Operation::AddTorrentFiles);
    row(transfers, tr("Force-start existing torrents"), u"torrent-start-forced"_s, basic,
        tr("Force selected tasks to run outside normal queue limits. This changes remote tasks, not just their display order; normal start and stop remain separate controls."), Operation::ForceStart);
    row(transfers, tr("Recheck existing content"), u"force-recheck"_s, basic,
        tr("Ask the server to hash-check selected torrents against content on its disks. This can consume server disk and CPU resources and does not transfer local files to the server. Legacy requests are sent one torrent at a time."), Operation::Recheck);
    row(transfers, tr("Remove tasks and optionally delete content"), u"list-remove"_s, basic,
        tr("Remove selected remote tasks, optionally deleting their server-side files after the confirmation dialog. Removing a task while keeping content is different from deleting content; deleted remote data cannot be restored by this client."), Operation::Delete);
    row(organization, tr("Inspect HTTP web seeds"), u"application-url"_s, basic,
        tr("View a torrent's HTTP web-seed URLs even on servers that cannot edit them. URLs refer to sources used by the server and may contain credentials or access tokens."), Operation::TorrentWebSeeds);
    row(organization, tr("Create and remove categories"), u"view-categories"_s, basic,
        tr("Create categories and remove existing categories on the server. Category assignment and category editing have separate controls and version requirements. Automatic management can relocate content when category paths change."), Operation::CreateCategory);
    row(administration, tr("Legacy and modern API connections"), u"network-connect"_s, basic,
        tr("The legacy integer API provides basic management for qBittorrent 3.2.x–3.3.x and 4.0.0–4.0.4. Newer servers use WebAPI 2.x. The 3.1.x Digest/JSON API is not implemented. A successful connection does not grant permission for every operation."), Operation::Login);
    row(administration, tr("Global speed limits and scheduler"), u"speedometer"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit normal and alternative upload/download limits and the server's alternative-limit schedule. Settings affect every client and use the server's clock. Only settings reported by that server are editable; earlier APIs remain read-only here."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Queue and active-task limits"), u"queued"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure active download, upload and total-task limits, slow-task exclusions and checking limits when reported. Force-started tasks bypass normal queueing. This edits the server queue configuration."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Peer connection and upload-slot limits"), u"peers"_s, u"WebAPI 2.6.1+"_s,
        tr("Set global and per-torrent connection and upload-slot limits. The server validates and applies these limits; excessive values may overload its network or process. Unreported fields stay disabled."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Listening port and transport protocols"), u"network-connect"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure the server's listening port, UPnP/NAT-PMP and TCP or µTP transport settings when reported. Router rules and network reachability still apply; changing these controls does not configure this computer's firewall."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Proxy routing and authentication"), u"network-server"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure the server's HTTP or SOCKS proxy, credentials, hostname lookup and exposed routing scopes. Available proxy choices and scopes depend on server and library versions. Credentials are sent only to the connected server."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Peer discovery and encryption"), u"security-high"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure DHT, PeX, local peer discovery, encryption policy and anonymous mode when the server reports them. Private torrents and server libraries may impose further restrictions; anonymous mode is not a guarantee of anonymity."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("IP filtering and banned addresses"), u"object-locked"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit the remote IP-filter path and enabled scopes, or the banned-address list. Filter files must exist on the server. Reloading an unchanged filter file remains a server-side action unavailable in this client."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Default save paths and relocation rules"), u"set-location"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure default final/temporary paths, automatic-management defaults and category relocation policies reported by the server. Paths belong to the remote host; changing relocation rules can move existing content."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Watched server folders"), u"folder-remote"_s, u"WebAPI 2.6.1+"_s,
        tr("Add, edit or remove folders watched by the server for .torrent files, with default or custom save destinations. Both watched and destination paths must be absolute server paths. This does not watch folders on this computer."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Torrent backups and filename filters"), u"fileicon"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure server-side .torrent backup locations, incomplete-file extensions, unwanted-file handling and filename exclusions where reported. Backup paths refer to the server; exclusions can affect newly added file selection."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Global sharing-limit defaults"), u"ratio"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit the server's default ratio and seeding-time policies and exposed limit actions. Per-torrent and category overrides remain separate. Some actions remove tasks or content, so review the action as well as the threshold."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("RSS processing and automatic-download settings"), u"application-rss"_s, u"WebAPI 2.6.1+"_s,
        tr("Enable RSS processing and automatic downloads, and edit refresh intervals, fetch delays and article retention when reported. Rule definitions alone do not enable execution; automation runs on the server."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Automatic tracker sources"), u"trackers"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit the server's extra tracker list, tracker-list URL and merge behavior where supported. These settings can affect future additions; URL-based tracker sources require server network access."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Email notifications and event programs"), u"mail-inbox"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure server email notifications and programs run when torrents are added or completed, when exposed. Programs and paths execute on the server with its account permissions. Test email has its own newer API requirement."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("WebUI authentication and HTTPS settings"), u"security-high"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit exposed WebUI credentials, bind address, port, HTTPS certificate paths, authentication bypass, session and ban limits. Changes can disconnect this client or lock out other clients; certificate paths belong to the server."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Reverse proxy and browser security settings"), u"network-server"_s, u"WebAPI 2.6.1+"_s,
        tr("Configure reported host-header validation, CSRF/clickjacking protection, secure cookies, trusted reverse proxies and custom response headers. Match the actual proxy deployment; disabling protections is not required for normal client use."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("Advanced disk and connection settings"), u"configure"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit explicitly supported advanced preferences such as disk I/O, cache and connection tuning. Controls follow returned fields and the remote libtorrent build; library-specific choices are not inferred from the qBittorrent version alone."), Operation::SetPreferences, Feature::SparsePreferences);
    row(administration, tr("I2P server settings"), u"network-connect"_s, u"WebAPI 2.6.1+"_s,
        tr("Edit exposed I2P router, mixed-mode and tunnel settings when supported by the remote build. This entry does not guarantee I2P support: absent or incompatible fields remain disabled in server settings."), Operation::SetPreferences, Feature::SparsePreferences);
    return result;
}

QString CompatibilityStrings::apiMinimum(const QString &version)
{
    return tr("WebAPI %1+").arg(version);
}

QString CompatibilityStrings::appAndAPIMinimum(const QString &application, const QString &api)
{
    return tr("qBittorrent %1+ and WebAPI %2+").arg(application, api);
}

QString CompatibilityStrings::appMinimumForV2(const QString &version)
{
    return tr("qBittorrent %1+ and WebAPI 2.x").arg(version);
}

QString CompatibilityStrings::legacyMinimum(const QString &version)
{
    return tr("Legacy API %1+").arg(version);
}

QString CompatibilityStrings::v2OrLegacyMinimum(const QString &version)
{
    return tr("Legacy API %1+ or WebAPI 2.x").arg(version);
}

QString CompatibilityStrings::v2WithoutGate()
{
    return tr("WebAPI 2.x; no additional version gate");
}

QList<Remote::APIEndpointEntry> CompatibilityStrings::endpoints()
{
    using Usage = APIEndpointUsage;
    const QString connection = tr("Connection and synchronization");
    const QString transfers = tr("Transfers and files");
    const QString organization = tr("Organization and sharing");
    const QString administration = tr("Server administration");
    const QString rss = tr("RSS");
    const QString search = tr("Search");
    const QString creator = tr("Torrent creator");
    const QString basic = tr("Legacy API / WebAPI 2.x");
    const QString v2 = v2WithoutGate();
    const QString trackers = apiMinimum(u"2.2.0"_s);
    const QString tagsAndPeers = apiMinimum(u"2.3.0"_s);
    const QString webSeeds = apiMinimum(u"2.11.4"_s);
    const QString metadata = apiMinimum(APIProfile::minimumTorrentMetadataAPIVersion().toString());
    const QString earlyV5 = appAndAPIMinimum(u"5.0"_s, u"2.11.2"_s);
    const QString sessionAndSharing = appAndAPIMinimum(u"5.3"_s, u"2.16.2"_s);
    const QString api2160 = apiMinimum(u"2.16.0"_s);
    const QString api2162 = apiMinimum(u"2.16.2"_s);

    // The names are WebAPI action identifiers, not requests or localized descriptions.
    // Requirements describe static client checks, not what every server implements.
    QList<APIEndpointEntry> result;
    result.reserve(static_cast<qsizetype>(Operation::Count));
    const auto row = [&result](const Operation operation, const QString &category, const QString &name,
        const QString &requirement, const QString &description, const Usage usage = Usage::UserFacing)
    {
        result.append({operation, category, name, requirement, description, usage});
    };

    row(Operation::Login, connection, u"auth/login"_s, basic,
        tr("Signs in with WebUI credentials when the connection handshake requires it. Not used for API-key authentication."), Usage::Internal);
    row(Operation::Logout, connection, u"auth/logout"_s, basic,
        tr("The route is declared but not called. Disconnecting clears the local connection and its cookies."), Usage::DeclaredOnly);
    row(Operation::ApplicationVersion, connection, u"app/version"_s, basic,
        tr("Reads the qBittorrent application version during the handshake."), Usage::Internal);
    row(Operation::APIVersion, connection, u"app/webapiVersion"_s, basic,
        tr("Reads the WebAPI version or legacy integer API version during the handshake."), Usage::Internal);
    row(Operation::MainData, connection, u"sync/maindata"_s, basic,
        tr("Synchronizes transfers, server state, categories and tags where returned."), Usage::Internal);

    row(Operation::TorrentPeers, transfers, u"sync/torrentPeers"_s, basic,
        tr("Reads peer connection details for the selected torrent."));
    row(Operation::AddPeers, transfers, u"torrents/addPeers"_s, tagsAndPeers,
        tr("Adds peer addresses to selected torrents."));
    row(Operation::BanPeers, transfers, u"transfer/banPeers"_s, tagsAndPeers,
        tr("Bans selected peer addresses on the server."));
    row(Operation::TorrentProperties, transfers, u"torrents/properties"_s, basic,
        tr("Reads transfer totals, sizes, limits and other torrent properties."));
    row(Operation::TorrentTrackers, organization, u"torrents/trackers"_s, basic,
        tr("Reads tracker URLs, status and tier information."));
    row(Operation::TorrentWebSeeds, organization, u"torrents/webseeds"_s, basic,
        tr("Reads a torrent's HTTP web seeds."));
    row(Operation::TorrentFiles, transfers, u"torrents/files"_s, basic,
        tr("Reads the content tree, file priorities and completion progress."));
    row(Operation::TorrentPieceStates, transfers, u"torrents/pieceStates"_s, basic,
        tr("Reads the completion state of each torrent piece."));
    row(Operation::TorrentPieceAvailability, transfers, u"torrents/pieceAvailability"_s, apiMinimum(u"2.15.1"_s),
        tr("Reads availability for individual torrent pieces."));
    row(Operation::FilePriority, transfers, u"torrents/filePrio"_s, basic,
        tr("Changes file priorities; batch requests have a separate version gate."));
    row(Operation::Start, transfers, u"torrents/start"_s, basic,
        tr("Starts selected transfers. The client uses resume on qBittorrent 4.x and start on 5.x."));
    row(Operation::Stop, transfers, u"torrents/stop"_s, basic,
        tr("Stops selected transfers. The client uses pause on qBittorrent 4.x and stop on 5.x."));
    row(Operation::Delete, transfers, tr("%1 (keep files)").arg(u"torrents/delete"_s), basic,
        tr("Removes tasks without deleting their content."));
    row(Operation::DeleteFiles, transfers, tr("%1 (delete files)").arg(u"torrents/delete"_s), basic,
        tr("Removes tasks and deletes their content; the legacy API uses deletePerm."));
    row(Operation::Recheck, transfers, u"torrents/recheck"_s, basic,
        tr("Hash-checks content for existing torrents on the server."));
    row(Operation::ForceStart, transfers, u"torrents/setForceStart"_s, basic,
        tr("Force-starts existing transfers outside normal queue limits."));
    row(Operation::Reannounce, organization, u"torrents/reannounce"_s, apiMinimum(u"2.0.2"_s),
        tr("Requests a tracker reannounce. Targeting selected tracker URLs requires WebAPI 2.16.2 or later."));
    row(Operation::RenameTorrent, transfers, u"torrents/rename"_s, basic,
        tr("Changes a task's display name without renaming its content."));
    row(Operation::SequentialDownload, transfers, u"torrents/toggleSequentialDownload"_s, basic,
        tr("Toggles sequential downloading for existing transfers."));
    row(Operation::FirstLastPiecePriority, transfers, u"torrents/toggleFirstLastPiecePrio"_s, basic,
        tr("Toggles first and last piece priority for existing transfers."));
    row(Operation::SuperSeeding, organization, u"torrents/setSuperSeeding"_s, basic,
        tr("Changes super-seeding mode for selected torrents."));
    row(Operation::AutomaticManagement, organization, u"torrents/setAutoManagement"_s, basic,
        tr("Changes automatic management for existing torrents."));
    row(Operation::TorrentDownloadLimit, transfers, u"torrents/setDownloadLimit"_s, basic,
        tr("Sets per-torrent download speed limits."));
    row(Operation::TorrentUploadLimit, transfers, u"torrents/setUploadLimit"_s, basic,
        tr("Sets per-torrent upload speed limits."));
    row(Operation::SetLocation, transfers, u"torrents/setLocation"_s, basic,
        tr("Moves torrent content to a different location on the server."));
    row(Operation::SetTorrentSavePath, transfers, u"torrents/setSavePath"_s, api2162,
        tr("Sets an existing torrent's final save path."));
    row(Operation::SetTorrentDownloadPath, transfers, u"torrents/setDownloadPath"_s, api2162,
        tr("Sets an existing torrent's temporary download path."));
    row(Operation::AddWebSeeds, organization, u"torrents/addWebSeeds"_s, webSeeds,
        tr("Adds HTTP web seeds to an existing torrent."));
    row(Operation::EditWebSeed, organization, u"torrents/editWebSeed"_s, webSeeds,
        tr("Changes an existing HTTP web seed URL."));
    row(Operation::RemoveWebSeeds, organization, u"torrents/removeWebSeeds"_s, webSeeds,
        tr("Removes selected HTTP web seeds."));

    row(Operation::BuildInfo, administration, u"app/buildInfo"_s, tagsAndPeers,
        tr("Reads the remote build and library versions."));
    row(Operation::RotateAPIKey, administration, u"app/rotateAPIKey"_s, api2162,
        tr("Generates or replaces the remote API key after confirmation."));
    row(Operation::DeleteAPIKey, administration, u"app/deleteAPIKey"_s, api2162,
        tr("Revokes the remote API key after confirmation."));
    row(Operation::ServerCookies, administration, u"app/cookies"_s, api2162,
        tr("Reads cookies used by the remote qBittorrent instance, not this client's session cookies."));
    row(Operation::SetServerCookies, administration, u"app/setCookies"_s, api2162,
        tr("Updates cookies used by the remote qBittorrent instance."));
    row(Operation::SendTestEmail, administration, u"app/sendTestEmail"_s, api2162,
        tr("Requests a test email from the server's configured mail service."));
    row(Operation::NetworkInterfaceList, administration, u"app/networkInterfaceList"_s, api2162,
        tr("Reads the server's network interfaces for the preferences editor."));
    row(Operation::NetworkInterfaceAddressList, administration, u"app/networkInterfaceAddressList"_s, api2162,
        tr("Reads addresses on the selected server network interface."));
    row(Operation::ShutdownServer, administration, u"app/shutdown"_s, v2,
        tr("Stops the qBittorrent process after confirmation; does not shut down its operating system."));
    row(Operation::QueueTop, transfers, u"torrents/topPrio"_s, basic,
        tr("Moves selected transfers to the top of the queue."));
    row(Operation::QueueUp, transfers, u"torrents/increasePrio"_s, basic,
        tr("Moves selected transfers up in the queue."));
    row(Operation::QueueDown, transfers, u"torrents/decreasePrio"_s, basic,
        tr("Moves selected transfers down in the queue."));
    row(Operation::QueueBottom, transfers, u"torrents/bottomPrio"_s, basic,
        tr("Moves selected transfers to the bottom of the queue."));
    row(Operation::ToggleSpeedLimits, transfers, u"transfer/toggleSpeedLimitsMode"_s, basic,
        tr("Switches the server between normal and alternative speed limits."));
    row(Operation::Preferences, administration, u"app/preferences"_s, basic,
        tr("Reads server preferences; older servers remain read-only in the client."));
    row(Operation::SetPreferences, administration, u"app/setPreferences"_s, tr("WebAPI 2.6.1+ for writes"),
        tr("The route is mapped for both API families, but the client blocks sparse writes before WebAPI 2.6.1. Only exposed, compatible settings can be changed."));
    row(Operation::PauseSession, transfers, u"transfer/pauseSession"_s, sessionAndSharing,
        tr("Pauses the remote BitTorrent session without changing individual task states."));
    row(Operation::ResumeSession, transfers, u"transfer/resumeSession"_s, sessionAndSharing,
        tr("Resumes the remote BitTorrent session."));
    row(Operation::AddTrackers, organization, u"torrents/addTrackers"_s, basic,
        tr("Adds tracker URLs to an existing torrent."));
    row(Operation::EditTracker, organization, u"torrents/editTracker"_s, trackers,
        tr("Changes a selected tracker's URL; changing its tier has a separate version gate."));
    row(Operation::RemoveTrackers, organization, u"torrents/removeTrackers"_s, trackers,
        tr("Removes selected trackers. The URL encoding depends on the server application version."));
    row(Operation::AddTorrentURLs, transfers, tr("%1 (URLs)").arg(u"torrents/add"_s), basic,
        tr("Submits magnet links or torrent URLs; the legacy API uses download. HTTP acceptance reporting has a separate version gate."));
    row(Operation::AddTorrentFiles, transfers, tr("%1 (torrent files)").arg(u"torrents/add"_s), basic,
        tr("Uploads local .torrent metadata; the legacy API uses upload. Does not upload the torrent's content."));
    row(Operation::SetCategory, organization, u"torrents/setCategory"_s, basic,
        tr("Assigns or clears the category for selected torrents."));
    row(Operation::AddTags, organization, u"torrents/addTags"_s, tagsAndPeers,
        tr("Assigns tags to existing torrents."));
    row(Operation::RemoveTags, organization, u"torrents/removeTags"_s, tagsAndPeers,
        tr("Unassigns tags from selected torrents without deleting the tags globally."));
    row(Operation::CreateCategory, organization, u"torrents/createCategory"_s, basic,
        tr("Creates a category; setting its save path has a separate version gate."));
    row(Operation::EditCategory, organization, u"torrents/editCategory"_s, apiMinimum(u"2.1.0"_s),
        tr("Edits a category's options. Older servers rebuild options instead of preserving omitted fields."));
    row(Operation::RemoveCategories, organization, u"torrents/removeCategories"_s, basic,
        tr("Removes selected categories."));
    row(Operation::CreateTags, organization, u"torrents/createTags"_s, tagsAndPeers,
        tr("Creates server tags."));
    row(Operation::DeleteTags, organization, u"torrents/deleteTags"_s, tagsAndPeers,
        tr("Deletes server tags."));
    row(Operation::TorrentInfo, transfers, u"torrents/info"_s, v2,
        tr("Reads current torrent data for the sharing-limit editor and verifies tasks during staged content renaming."), Usage::Internal);
    row(Operation::Categories, organization, u"torrents/categories"_s, appAndAPIMinimum(u"4.1.4"_s, u"2.1.0"_s),
        tr("Reads current category data for the category sharing-limit editor. Older compatible versions can still provide categories through sync/maindata."), Usage::Internal);
    row(Operation::SetTorrentShareLimits, organization, u"torrents/setShareLimits"_s, v2,
        tr("Edits per-torrent sharing limits. Inactive time, actions and matching modes have additional version gates."));
    row(Operation::SetCategoryShareLimits, organization, tr("%1 (sharing limits)").arg(u"torrents/editCategory"_s), sessionAndSharing,
        tr("Edits category sharing limits using the category edit route."));
    row(Operation::RenameFile, transfers, u"torrents/renameFile"_s, apiMinimum(u"2.4.0"_s),
        tr("Renames a torrent file. Depending on the profile, the client sends an index or old and new paths."));
    row(Operation::RenameFolder, transfers, u"torrents/renameFolder"_s,
        tr("WebAPI 2.8.0+; also qBittorrent 4.3.3 with WebAPI 2.7.0"), tr("Renames a directory in a torrent's content tree."));
    row(Operation::DirectoryContent, transfers, u"app/getDirectoryContent"_s, earlyV5,
        tr("Lists server directories for the remote path picker."));
    row(Operation::ExportTorrent, transfers, u"torrents/export"_s, appAndAPIMinimum(u"4.5.0"_s, u"2.8.11"_s),
        tr("Exports metadata from an existing torrent as a .torrent file."));
    row(Operation::LogMain, administration, u"log/main"_s, v2,
        tr("Reads execution log entries returned by the server."));
    row(Operation::LogPeers, administration, u"log/peers"_s, v2,
        tr("Reads peer log entries returned by the server."));
    row(Operation::FetchMetadata, transfers, u"torrents/fetchMetadata"_s, metadata,
        tr("Fetches magnet or URL metadata on the server for the add preview."));
    row(Operation::ParseMetadata, transfers, u"torrents/parseMetadata"_s, metadata,
        tr("Parses uploaded .torrent metadata for the add preview."));
    row(Operation::TorrentSaveMetadata, transfers, u"torrents/saveMetadata"_s, metadata,
        tr("Saves previously fetched or parsed metadata as a .torrent file."));
    row(Operation::TorrentDownloadFile, transfers, u"torrents/downloadFile"_s, api2160,
        tr("Downloads selected completed torrent files to this computer."));
    row(Operation::FreeSpaceAtPath, transfers, u"app/getFreeSpaceAtPath"_s, apiMinimum(u"2.15.2"_s),
        tr("Checks space at a path on the server."));

    row(Operation::RSSItems, rss, u"rss/items"_s, v2,
        tr("Reads the RSS feed tree and articles."));
    row(Operation::RSSRules, rss, u"rss/rules"_s, v2,
        tr("Reads automatic-download rules."));
    row(Operation::RSSAddFeed, rss, u"rss/addFeed"_s, v2,
        tr("Subscribes to an RSS feed."));
    row(Operation::RSSAddFolder, rss, u"rss/addFolder"_s, v2,
        tr("Creates a folder in the RSS tree."));
    row(Operation::RSSRemoveItem, rss, u"rss/removeItem"_s, v2,
        tr("Removes a feed or folder from the RSS tree."));
    row(Operation::RSSMoveItem, rss, u"rss/moveItem"_s, v2,
        tr("Moves a feed or folder in the RSS tree."));
    row(Operation::RSSSetFeedURL, rss, u"rss/setFeedURL"_s, apiMinimum(u"2.9.2"_s),
        tr("Replaces a subscribed RSS feed's URL."));
    row(Operation::RSSRefreshItem, rss, u"rss/refreshItem"_s, appMinimumForV2(u"4.1.8"_s),
        tr("Requests a refresh of the selected RSS feed."));
    row(Operation::RSSMarkAsRead, rss, u"rss/markAsRead"_s, apiMinimum(u"2.5.1"_s),
        tr("Marks RSS articles as read on the server."));
    row(Operation::RSSSetRule, rss, u"rss/setRule"_s, v2,
        tr("Creates or updates an RSS automatic-download rule."));
    row(Operation::RSSRenameRule, rss, u"rss/renameRule"_s, v2,
        tr("Renames an RSS automatic-download rule."));
    row(Operation::RSSRemoveRule, rss, u"rss/removeRule"_s, v2,
        tr("Removes an RSS automatic-download rule."));
    row(Operation::RSSSetFeedRefreshInterval, rss, u"rss/setFeedRefreshInterval"_s, api2160,
        tr("Sets a refresh interval for an individual feed."));
    row(Operation::RSSCloneRule, rss, u"rss/cloneRule"_s, apiMinimum(u"2.15.4"_s),
        tr("Copies an RSS rule under a new name."));
    row(Operation::RSSImportRules, rss, u"rss/importRules"_s, api2162,
        tr("Imports RSS rules from a local file."));
    row(Operation::RSSExportRules, rss, u"rss/exportRules"_s, api2162,
        tr("Exports RSS rules to a local file."));
    row(Operation::RSSMatchingArticles, rss, u"rss/matchingArticles"_s, v2,
        tr("Previews articles that match an RSS rule."));

    const QString searchMinimum = appAndAPIMinimum(u"4.1.4"_s, u"2.1.1"_s);
    row(Operation::SearchStart, search, u"search/start"_s, searchMinimum,
        tr("Starts a search job using server-side plugins."));
    row(Operation::SearchStatus, search, u"search/status"_s, searchMinimum,
        tr("Reads the job list and polls the progress of server searches."));
    row(Operation::SearchResults, search, u"search/results"_s, searchMinimum,
        tr("Reads a page of search results."));
    row(Operation::SearchPlugins, search, u"search/plugins"_s, searchMinimum,
        tr("Lists the search plugins installed on the server."));
    row(Operation::SearchStop, search, u"search/stop"_s, searchMinimum,
        tr("Stops a search job without removing its results."));
    row(Operation::SearchDelete, search, u"search/delete"_s, searchMinimum,
        tr("Removes a search job and its results."));
    row(Operation::SearchDownloadTorrent, search, u"search/downloadTorrent"_s, api2160,
        tr("The route is checked but not called. A selected result opens the add dialog; confirmation sends torrents/add with the downloader parameter."), Usage::DeclaredOnly);
    row(Operation::SearchInstallPlugin, search, u"search/installPlugin"_s, searchMinimum,
        tr("Installs a search plugin on the server."));
    row(Operation::SearchUninstallPlugin, search, u"search/uninstallPlugin"_s, searchMinimum,
        tr("Removes a search plugin from the server."));
    row(Operation::SearchEnablePlugin, search, u"search/enablePlugin"_s, searchMinimum,
        tr("Enables or disables a search plugin."));
    row(Operation::SearchUpdatePlugins, search, u"search/updatePlugins"_s, searchMinimum,
        tr("Requests updates to installed search plugins."));

    row(Operation::CreatorAddTask, creator, u"torrentcreator/addTask"_s, earlyV5,
        tr("Starts creating a .torrent file from server-side content."));
    row(Operation::CreatorStatus, creator, u"torrentcreator/status"_s, earlyV5,
        tr("Reads the list and progress of torrent creation tasks."));
    row(Operation::CreatorTorrentFile, creator, u"torrentcreator/torrentFile"_s, earlyV5,
        tr("Retrieves a .torrent file from a completed creation task."));
    row(Operation::CreatorDeleteTask, creator, u"torrentcreator/deleteTask"_s, earlyV5,
        tr("Removes a torrent creation task."));
    return result;
}

QList<Remote::APICapabilityEntry> CompatibilityStrings::parameters()
{
    const auto capabilities = ServerCapabilityStrings::catalog();
    const QString connection = tr("Connection and synchronization");
    const QString transfers = tr("Transfers and files");
    const QString organization = tr("Organization and sharing");
    const QString administration = tr("Server administration");
    const QString search = tr("Search");
    const QString v2 = v2WithoutGate();
    QList<APICapabilityEntry> result;
    QSet<Feature> included;
    for (const auto &capability : capabilities)
    {
        if (!capability.feature || included.contains(*capability.feature))
            continue;
        included.insert(*capability.feature);
        auto entry = capability;
        if (entry.feature == Feature::AddSeedMode)
            entry.description = tr("For local .torrent inputs, seed existing remote content without uploading it. The client uses seedMode from WebAPI 2.16.0 and skip_checking before it. Seed mode is disabled during staged content renaming.");
        result.append(entry);
    }

    const auto reuse = [&capabilities, &result](const Operation operation, const Feature feature,
        const QString &requirement = {})
    {
        const auto it = std::find_if(capabilities.cbegin(), capabilities.cend(), [operation](const APICapabilityEntry &entry)
        {
            return (entry.operation == operation) && !entry.feature;
        });
        if (it == capabilities.cend())
            return;
        auto entry = *it;
        entry.feature = feature;
        if (!requirement.isEmpty())
            entry.requirement = requirement;
        result.append(entry);
    };
    reuse(Operation::AddTags, Feature::Tags);
    reuse(Operation::AddPeers, Feature::PeerEditing);
    reuse(Operation::RenameFile, Feature::RenameFile);
    reuse(Operation::EditCategory, Feature::EditCategory);
    reuse(Operation::SetTorrentShareLimits, Feature::TorrentShareLimits, v2);
    reuse(Operation::SetCategoryShareLimits, Feature::CategoryShareLimits);
    reuse(Operation::DirectoryContent, Feature::RemoteDirectoryBrowsing);
    reuse(Operation::ExportTorrent, Feature::TorrentExport);
    reuse(Operation::CreatorAddTask, Feature::TorrentCreator);
    reuse(Operation::LogMain, Feature::Logs, v2);
    reuse(Operation::RSSItems, Feature::RSS, v2);
    reuse(Operation::RSSRefreshItem, Feature::RSSRefresh);
    reuse(Operation::RSSMarkAsRead, Feature::RSSMarkRead);

    const auto row = [&result](const QString &category, const QString &name, const QString &icon,
        const QString &requirement, const QString &description, const std::optional<Operation> operation = std::nullopt,
        const std::optional<Feature> feature = std::nullopt)
    {
        result.append({category, name, icon, requirement, description, operation, feature});
    };
    row(organization, tr("Tags when adding torrents"), u"tags"_s, apiMinimum(u"2.6.2"_s),
        tr("The tags parameter assigns tags during submission. Existing torrents can be tagged separately from WebAPI 2.3.0."), Operation::AddTorrentFiles, Feature::AddTorrentTags);
    row(transfers, tr("Path-based file and folder renaming"), u"edit-rename"_s,
        tr("WebAPI 2.8.0+; also qBittorrent 4.3.3 with WebAPI 2.7.0"),
        tr("Use oldPath and newPath for files and folders. Without path-based renaming, only files can be renamed, using their index from WebAPI 2.4.0."), Operation::RenameFolder, Feature::RenamePaths);
    row(organization, tr("Edit a tracker URL"), u"trackers"_s, apiMinimum(u"2.2.0"_s),
        tr("The client sends both origUrl and url for the original tracker URL. WebAPI 2.13.0 renamed the parameter and added tier; the server ignores the unused key."), Operation::EditTracker, Feature::EditTracker);
    row(organization, tr("Remove selected tracker URLs"), u"list-remove"_s, apiMinimum(u"2.2.0"_s),
        tr("Removal applies to selected announce URLs, not DHT, PeX or LSD rows. The urls parameter joins entries with a vertical bar; per-URL encoding changes at qBittorrent 5.0.4."), Operation::RemoveTrackers, Feature::RemoveTrackers);
    row(organization, tr("Save path when creating a category"), u"view-categories"_s, apiMinimum(u"2.1.0"_s),
        tr("Creating a category by name needs no extra route gate, but including a custom save path requires WebAPI 2.1.0 or later."), Operation::CreateCategory, Feature::CategorySavePath);
    row(organization, tr("Reannounce to selected tracker URLs"), u"reannounce"_s, apiMinimum(u"2.16.2"_s),
        tr("The optional urls parameter targets selected trackers. The client percent-encodes each URL before joining them. Reannouncing to all trackers does not require this parameter."), Operation::Reannounce);
    row(transfers, tr("Start and stop routes and add state"), u"torrent-start"_s,
        tr("qBittorrent 4.x and 5.x use different names"),
        tr("qBittorrent 4.x uses resume and pause for existing torrents and paused when adding. Version 5.x uses start and stop for existing torrents and stopped when adding. Inheriting the server's add default omits the parameter."), Operation::AddTorrentFiles);
    row(transfers, tr("Category or label when adding"), u"view-categories"_s, v2OrLegacyMinimum(u"6"_s),
        tr("The add request sends label on legacy API 6–9 and category on legacy API 10 or later and WebAPI 2.x."), Operation::AddTorrentFiles, Feature::AddCategory);
    row(transfers, tr("Piece order when adding"), u"view-categories"_s, v2,
        tr("Sequential download and first and last piece priority during submission require WebAPI 2.x. Existing torrents have separate controls, including on the legacy API."), Operation::AddTorrentFiles);
    row(transfers, tr("Advanced add options"), u"torrent-start-forced"_s, appAndAPIMinimum(u"5.1.0"_s, u"2.11.4"_s),
        tr("The forced, stopCondition and rename parameters can force-start a new task, stop it after metadata retrieval or file checking, or override its display name. Stop conditions are unavailable during staged content renaming."), Operation::AddTorrentFiles, Feature::AdvancedAddOptions);
    row(transfers, tr("Search plugin when adding a result"), u"edit-find"_s, apiMinimum(u"2.16.0"_s),
        tr("The confirmed search result add uses the downloader parameter on torrents/add. Qbitra does not call search/downloadTorrent."), Operation::AddTorrentURLs);
    row(transfers, tr("Metadata source encoding"), u"view-preview"_s,
        tr("Encoding changes at qBittorrent 5.3.1"),
        tr("The client pre-encodes the source parameter on qBittorrent 5.3.0 and earlier because the server decodes it again. From 5.3.1 it sends the source without this extra encoding. The metadata route requirement remains WebAPI 2.11.9 or later."), Operation::FetchMetadata);
    row(administration, tr("API-key authentication"), u"security-high"_s, tr("Server must accept Bearer API keys"),
        tr("An API-key connection sends the key in the Authorization: Bearer header, without credential login or a legacy fallback. Generating, rotating and revoking keys are separate administration actions gated at WebAPI 2.16.2."));
    row(search, tr("Optional engineFullName search-result field"), u"edit-find"_s,
        tr("Optional response field; no API gate"),
        tr("When present, engineFullName is displayed; otherwise engineName is used. The original engineName remains the identifier for adding a search result. This display fallback is not WebAPI 2.17 support."), Operation::SearchResults);
    row(connection, tr("WebAPI 2.17 compatibility"), u"network-connect"_s, v2,
        tr("The client accepts WebAPI 2.x profiles, including 2.17, but declares no operation or parameter specific to 2.17. Accepting the version does not guarantee support for changes on the server."));
    return result;
}

QList<Remote::APICapabilityEntry> Remote::serverCapabilityCatalog()
{
    return ServerCapabilityStrings::catalog();
}

QList<Remote::APIEndpointEntry> Remote::apiEndpointCatalog()
{
    return CompatibilityStrings::endpoints();
}

QList<Remote::APICapabilityEntry> Remote::apiParameterCatalog()
{
    return CompatibilityStrings::parameters();
}
