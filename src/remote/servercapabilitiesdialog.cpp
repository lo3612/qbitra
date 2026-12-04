// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "servercapabilitiesdialog.h"

#include <optional>

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "connection.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    enum ItemRole
    {
        OperationRole = Qt::UserRole,
        FeatureRole,
        CategoryRole,
        DescriptionRole
    };
}

Remote::ServerCapabilitiesDialog::ServerCapabilitiesDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_server {new QLabel(this)}
    , m_summary {new QLabel(this)}
    , m_filter {new QLineEdit(this)}
    , m_table {new QTreeWidget(this)}
    , m_details {new QTextBrowser(this)}
{
    setObjectName(u"serverCapabilitiesDialog"_s);
    setWindowTitle(tr("Server capabilities"));
    auto *layout = new QVBoxLayout(this);
    m_server->setObjectName(u"serverCapabilitiesServer"_s);
    m_server->setTextFormat(Qt::PlainText);
    m_server->setWordWrap(true);
    m_server->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    layout->addWidget(m_server);
    auto *note = new QLabel(tr("Version compatibility only: permissions, server settings and installed plugins may impose further limits. This panel does not run or test the listed operations."), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *filterLabel = new QLabel(tr("&Find a feature:"), this);
    filterLabel->setBuddy(m_filter);
    layout->addWidget(filterLabel);
    m_filter->setObjectName(u"serverCapabilitiesFilter"_s);
    m_filter->setPlaceholderText(tr("Search features, requirements and descriptions"));
    m_filter->setClearButtonEnabled(true);
    layout->addWidget(m_filter);
    m_summary->setObjectName(u"serverCapabilitiesSummary"_s);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);
    m_table->setObjectName(u"serverCapabilitiesTable"_s);
    m_table->setColumnCount(3);
    m_table->setHeaderLabels({tr("Feature"), tr("Availability"), tr("Required server version")});
    m_table->setRootIsDecorated(false);
    m_table->setUniformRowHeights(true);
    m_table->setAllColumnsShowFocus(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setIconSize({16, 16});
    m_table->setAccessibleName(tr("Server capability list"));
    m_table->header()->setStretchLastSection(false);
    m_table->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(m_table, 1);
    auto *detailsLabel = new QLabel(tr("Usage and limits"), this);
    detailsLabel->setBuddy(m_details);
    layout->addWidget(detailsLabel);
    m_details->setObjectName(u"serverCapabilitiesDetails"_s);
    m_details->setAccessibleName(tr("Usage and limits"));
    m_details->setOpenLinks(false);
    m_details->setMinimumHeight(fontMetrics().lineSpacing() * 5);
    m_details->setMaximumHeight(fontMetrics().lineSpacing() * 7);
    layout->addWidget(m_details);
    auto *requirementsNote = new QLabel(tr("Requirements follow this client's compatibility rules; some are conservative. Select a feature for usage and limits."), this);
    requirementsNote->setWordWrap(true);
    layout->addWidget(requirementsNote);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    const QString transfers = tr("Transfers and files");
    const QString organization = tr("Organization and sharing");
    const QString discovery = tr("Search and RSS");
    const QString administration = tr("Server administration");
    const QString limits = tr("Client boundaries");
    const QString basic = tr("Legacy API or WebAPI 2.x");
    const auto row = [this](const QString &category, const QString &name, const QString &icon,
        const QString &requirement, const QString &description, const std::optional<Operation> operation,
        const std::optional<Feature> feature = std::nullopt)
    {
        auto *item = new QTreeWidgetItem(m_table, {name, {}, requirement});
        if (operation)
            item->setData(0, OperationRole, static_cast<int>(*operation));
        if (feature)
            item->setData(0, FeatureRole, static_cast<int>(*feature));
        item->setData(0, CategoryRole, category);
        item->setData(0, DescriptionRole, description);
        item->setToolTip(0, category + u"\n"_s + description);
        item->setToolTip(2, requirement);
        setThemedIcon(item, icon);
    };
    row(transfers, tr("Metadata preview"), u"view-preview"_s, u"WebAPI 2.11.9+"_s,
        tr("Preview magnet, URL or local .torrent metadata in the add dialog before submission. Metadata retrieval runs on the server and may take time or fail when sources are unavailable."), Operation::FetchMetadata);
    row(transfers, tr("File downloads, queue and resume"), u"download"_s, u"WebAPI 2.16.0+"_s,
        tr("In Content, download selected completed files or folders to this computer. The local queue supports pause and resume. Resume receives the saved prefix again, so it does not save bandwidth; allow extra local disk space for atomic saving. Disconnecting or switching servers clears the queue."), Operation::TorrentDownloadFile);
    row(discovery, tr("Search result add options"), u"edit-find"_s, u"WebAPI 2.16.0+"_s,
        tr("Open a search result in the add dialog with its search plugin, category, tags and save-path options. Nothing is submitted until Download is selected. Older add responses may not identify the resulting task."), Operation::SearchDownloadTorrent);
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
    row(transfers, tr("Torrent export"), u"fileicon"_s, u"qBittorrent 5.0+ / WebAPI 2.11.2+"_s,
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
    row(discovery, tr("Search jobs and plugins"), u"plugins"_s, u"WebAPI 2.x"_s,
        tr("Start, revisit, stop and remove server search jobs; install, update, enable or remove search plugins. Search requires working plugins and their runtime dependencies on the server. Install only trusted plugins."), Operation::SearchStart);
    row(administration, tr("Server preferences"), u"configure"_s, basic,
        tr("Read and change exposed server settings. Changes affect the remote qBittorrent instance and its other clients. Newer settings are shown or enabled only when the server reports or supports them."), Operation::Preferences);
    row(administration, tr("Execution and peer logs"), u"help-contents"_s, u"WebAPI 2.x"_s,
        tr("View execution and peer log entries returned by the server. Retention and enabled log categories depend on server settings; logs may contain paths and IP addresses."), Operation::LogMain);
    row(administration, tr("Stop remote qBittorrent"), u"application-exit"_s, u"WebAPI 2.x"_s,
        tr("After explicit confirmation, stop the remote qBittorrent process. Active transfers stop and this client disconnects. This does not shut down or restart the remote operating system."), Operation::ShutdownServer);
    row(transfers, tr("Transfer list and statistics"), u"view-statistics"_s, basic,
        tr("Synchronize the remote transfer list, progress, speeds and session statistics. Values describe the server and refresh at the connection's polling interval; they are not measurements of this computer."), Operation::MainData);
    row(transfers, tr("Torrent properties and progress"), u"view-statistics"_s, basic,
        tr("Inspect a selected torrent's sizes, transfer totals, ratio, timing and other properties returned by the server. Available fields depend on the server version and whether metadata has arrived."), Operation::TorrentProperties);
    row(transfers, tr("Peer connection details"), u"peers"_s, basic,
        tr("Inspect peers, connection flags, client names, progress and transfer speeds for a selected torrent. The view describes the server's peer connections; fields may be absent on older servers."), Operation::TorrentPeers);
    row(transfers, tr("Content tree and file progress"), u"fileicon"_s, basic,
        tr("Browse a torrent's folders and files with sizes, priorities and completion progress. A magnet must obtain metadata before its content tree can be displayed."), Operation::TorrentFiles);
    row(transfers, tr("Piece completion map"), u"checked-completed"_s, basic,
        tr("Show which torrent pieces are missing, downloading or complete. This completion map is separate from per-piece availability, which describes copies reported by peers and requires a newer API."), Operation::TorrentPieceStates);
    row(transfers, tr("Rename torrent display name"), u"edit-rename"_s, basic,
        tr("Change the name shown for an existing torrent in the transfer list. This does not rename its files or folders on the server; use Content for those operations."), Operation::RenameTorrent);
    row(transfers, tr("Move remote content"), u"set-location"_s, basic,
        tr("Move a torrent's content to another save location on the server. Enter a remote path, allow time for the move and check server permissions. Automatic management may determine or change the destination."), Operation::SetLocation);
    row(organization, tr("Automatic torrent management"), u"configure"_s, basic,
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
    row(organization, tr("Assign or remove torrent category"), u"view-categories"_s, basic,
        tr("Assign selected torrents to a category or remove their category assignment. This does not delete the category. With automatic management enabled, changing a category can move content on the server."), Operation::SetCategory);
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
    row(transfers, tr("Add stopped or start immediately"), u"torrent-start"_s, basic,
        tr("Choose the initial stopped state or inherit the server default. qBittorrent 4.x uses the paused parameter and 5.x uses stopped; the client selects the compatible parameter. Queue rules still apply to started tasks."), Operation::AddTorrentFiles);
    row(transfers, tr("Force-start and stop conditions when adding"), u"torrent-start-forced"_s, u"WebAPI 2.16.2+"_s,
        tr("Use the advanced add-state options to force-start a task, or stop after metadata retrieval or file checking. Stop conditions are disabled for the staged content-rename workflow, which must finish verification before starting."), Operation::AddTorrentFiles, Feature::AdvancedAddOptions);
    row(transfers, tr("Torrent display name when adding"), u"edit-rename"_s, u"WebAPI 2.16.2+"_s,
        tr("Override the new task's display name in the add options. This is distinct from renaming individual files and folders. The client uses a conservative version gate for this add parameter."), Operation::AddTorrentFiles, Feature::AdvancedAddOptions);
    row(transfers, tr("Temporary download path when adding"), u"set-location"_s, u"WebAPI 2.16.2+"_s,
        tr("In the add dialog, inherit the server temporary-path setting, disable it or specify a remote temporary directory. An explicit override uses manual management; final and incomplete paths can be different."), Operation::AddTorrentFiles, Feature::ExplicitTorrentDownloadPath);
    row(transfers, tr("Seed existing server content"), u"upload"_s, u"WebAPI 2.x"_s,
        tr("For local .torrent inputs, seed mode assumes the corresponding content already exists at the remote destination. It does not upload local content and can skip the initial check. Disabled while staging content renames; use a normal check when unsure."), Operation::AddTorrentFiles, Feature::AddSeedMode);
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
        tr("Connect to qBittorrent 4.0.0–4.0.4 through its legacy integer API or to supported 4.1+ and 5.x servers through WebAPI 2.x. Unknown API families are rejected. A successful connection does not grant permission for every operation."), Operation::Login);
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

    connect(m_filter, &QLineEdit::textChanged, this, &ServerCapabilitiesDialog::filterFeatures);
    connect(m_table, &QTreeWidget::currentItemChanged, this, &ServerCapabilitiesDialog::updateDetails);
    connect(connection, &Connection::stateChanged, this, &ServerCapabilitiesDialog::updateAvailability);
    connect(connection, &Connection::sessionReset, this, &ServerCapabilitiesDialog::updateAvailability);
    connect(UIThemeManager::instance(), &UIThemeManager::themeChanged, this, &ServerCapabilitiesDialog::updateAvailability);
    connect(UIThemeManager::instance(), &UIThemeManager::colorModeChanged, this, &ServerCapabilitiesDialog::updateAvailability);
    updateAvailability();
    setMinimumSize(640, 480);
    resize(960, 700);
    m_filter->setFocus();
}

void Remote::ServerCapabilitiesDialog::updateAvailability()
{
    setWindowIcon(themedIcon(u"network-server"_s));
    const bool connected = (m_connection->state() == Connection::State::Connected) && m_connection->profile();
    const QString endpoint = m_connection->serverUrl().toDisplayString();
    const QString name = m_connection->serverDisplayName();
    const QString identity = (name == endpoint) ? endpoint : u"%1 (%2)"_s.arg(name, endpoint);
    m_server->setText(connected ? tr("%1 — qBittorrent %2 / WebAPI %3").arg(identity,
        m_connection->applicationVersion(), m_connection->apiVersion()) : tr("Connect to a server to check availability."));
    for (int index = 0; index < m_table->topLevelItemCount(); ++index)
    {
        auto *item = m_table->topLevelItem(index);
        const QVariant operation = item->data(0, OperationRole);
        const QVariant feature = item->data(0, FeatureRole);
        const bool boundary = !operation.isValid();
        const bool available = !boundary && connected
            && m_connection->profile()->endpoint(static_cast<Operation>(operation.toInt()))
            && (!feature.isValid() || m_connection->profile()->supports(static_cast<Feature>(feature.toInt())));
        item->setText(1, boundary ? tr("Client limitation") : !connected ? tr("Not connected")
            : available ? tr("Available") : tr("Unavailable"));
        setThemedIcon(item, boundary ? u"help-about"_s : !connected ? u"disconnected"_s
            : available ? u"task-complete"_s : u"task-reject"_s, 1);
    }
    filterFeatures();
}

void Remote::ServerCapabilitiesDialog::filterFeatures()
{
    const QString query = m_filter->text().trimmed();
    int visible = 0;
    int available = 0;
    int unavailable = 0;
    int boundaries = 0;
    QTreeWidgetItem *first = nullptr;
    const bool connected = (m_connection->state() == Connection::State::Connected) && m_connection->profile();
    for (int index = 0; index < m_table->topLevelItemCount(); ++index)
    {
        auto *item = m_table->topLevelItem(index);
        const QString searchable = item->text(0) + u'\n' + item->text(1) + u'\n' + item->text(2)
            + u'\n' + item->data(0, CategoryRole).toString() + u'\n' + item->data(0, DescriptionRole).toString();
        const bool matches = searchable.contains(query, Qt::CaseInsensitive);
        item->setHidden(!matches);
        if (!matches)
            continue;
        ++visible;
        if (!first)
            first = item;
        if (!item->data(0, OperationRole).isValid())
            ++boundaries;
        else if (connected)
            (item->text(1) == tr("Available")) ? ++available : ++unavailable;
    }
    m_summary->setText(connected
        ? tr("%1 of %2 shown · %3 available · %4 unavailable · %5 client limitations").arg(visible)
            .arg(m_table->topLevelItemCount()).arg(available).arg(unavailable).arg(boundaries)
        : tr("%1 of %2 shown · connect to check version support · %3 client limitations").arg(visible)
            .arg(m_table->topLevelItemCount()).arg(boundaries));
    if (!m_table->currentItem() || m_table->currentItem()->isHidden())
        m_table->setCurrentItem(first);
    updateDetails();
}

void Remote::ServerCapabilitiesDialog::updateDetails()
{
    const auto *item = m_table->currentItem();
    if (!item || item->isHidden())
    {
        m_details->setPlainText(tr("No matching features. Clear or change the search to see more capabilities."));
        return;
    }
    m_details->setPlainText(tr("%1 — %2\n%3 · %4\n\n%5").arg(item->data(0, CategoryRole).toString(),
        item->text(0), item->text(1), item->text(2), item->data(0, DescriptionRole).toString()));
}
