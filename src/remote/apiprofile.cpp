// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "apiprofile.h"

#include <utility>

using namespace Qt::Literals::StringLiterals;

std::optional<Remote::APIProfile> Remote::APIProfile::fromVersions(
        const QString &applicationVersion, const QString &apiVersion)
{
    QString versionString = applicationVersion.trimmed();
    if (versionString.startsWith(u'v'))
        versionString.remove(0, 1);
    const QVersionNumber application = QVersionNumber::fromString(versionString);
    if ((application.segmentCount() < 3) || (application < QVersionNumber(4, 0, 0)))
        return std::nullopt;

    if ((application.majorVersion() == 4) && (application.minorVersion() == 0))
    {
        bool valid = false;
        const int legacyVersion = apiVersion.trimmed().toInt(&valid);
        if (!valid || (legacyVersion <= 0) || (application.microVersion() > 4))
            return std::nullopt;
        return APIProfile(APIFamily::Legacy, application, QVersionNumber(legacyVersion));
    }

    qsizetype suffixIndex = 0;
    const QString apiString = apiVersion.trimmed();
    const QVersionNumber api = QVersionNumber::fromString(apiString, &suffixIndex);
    if ((api.majorVersion() != 2) || (api.segmentCount() < 2) || (suffixIndex != apiString.size()))
        return std::nullopt;
    QVersionNumber comparableAPI = api.normalized();
    if (comparableAPI.segmentCount() < 3)
        comparableAPI = QVersionNumber(comparableAPI.majorVersion(), comparableAPI.minorVersion(), 0);
    return APIProfile(APIFamily::V2, application, comparableAPI);
}

Remote::APIProfile::APIProfile(const APIFamily family, QVersionNumber applicationVersion, QVersionNumber apiVersion)
    : m_family {family}
    , m_applicationVersion {std::move(applicationVersion)}
    , m_apiVersion {std::move(apiVersion)}
{
}

Remote::APIFamily Remote::APIProfile::family() const
{
    return m_family;
}

QVersionNumber Remote::APIProfile::minimumTorrentMetadataAPIVersion()
{
    return QVersionNumber(2, 11, 9);
}

bool Remote::APIProfile::supports(const Feature feature) const
{
    if (m_family == APIFamily::Legacy)
        return false;

    switch (feature)
    {
    case Feature::Tags: return m_apiVersion >= QVersionNumber(2, 3, 0);
    // WebAPI 2.6.2 added the tags parameter to torrents/add.
    case Feature::AddTorrentTags: return m_apiVersion >= QVersionNumber(2, 6, 2);
    // Both peer write actions are absent in 4.1.5 / 2.2.0 and present in 4.2.0 / 2.3.0.
    case Feature::PeerEditing: return m_apiVersion >= QVersionNumber(2, 3, 0);
    case Feature::MultipleFilePriorities: return m_apiVersion >= QVersionNumber(2, 2, 0);
    case Feature::FileIndexes: return m_apiVersion >= QVersionNumber(2, 8, 2);
    case Feature::RenameFile: return m_apiVersion >= QVersionNumber(2, 4, 0);
    case Feature::RenamePaths:
        // 4.3.3 shipped the path-based rename API while reporting 2.7.0.
        return (m_apiVersion >= QVersionNumber(2, 8, 0))
            || ((m_applicationVersion == QVersionNumber(4, 3, 3)) && (m_apiVersion == QVersionNumber(2, 7, 0)));
    // 4.1.0 (API 2.0.0) has neither action; 4.1.5 (API 2.2.0) already has both.
    case Feature::EditTracker:
    case Feature::RemoveTrackers: return m_apiVersion >= QVersionNumber(2, 2, 0);
    // WebAPI 2.13.0 (#22963) added the editTracker "tier" parameter and renamed "origUrl" to "url".
    case Feature::TrackerTiers: return m_apiVersion >= QVersionNumber(2, 13, 0);
    // 5.0.4 added per-URL percent decoding without changing WebAPI 2.11.2 from 5.0.3.
    case Feature::TrackerRemoveEncodedURLs: return m_applicationVersion >= QVersionNumber(5, 0, 4);
    // WebAPI 2.14.0 (#23202) replaced Ok./Fails. with counts and added torrent IDs.
    case Feature::StructuredAddResult: return m_apiVersion >= QVersionNumber(2, 14, 0);
    // The staged workflow needs metadata, path-based rename and confirmed new task IDs.
    case Feature::PreAddContentRename: return m_apiVersion >= QVersionNumber(2, 14, 0);
    case Feature::AddContentLayout: return m_apiVersion >= QVersionNumber(2, 7, 0);
    case Feature::AddQueueTop: return m_applicationVersion >= QVersionNumber(4, 6, 0);
    case Feature::AdvancedAddOptions: return m_apiVersion >= QVersionNumber(2, 16, 2);
    case Feature::AddSeedMode: return true;
    // Earlier Session::addTorrent() returned false after starting an HTTP URL download.
    case Feature::ReliableHTTPAddAcceptance: return m_applicationVersion >= QVersionNumber(4, 1, 4);
    // 2.2.0 added autoTMM, allowing an explicit path to override the server's automatic-management default.
    case Feature::ExplicitAddSavePath: return m_apiVersion >= QVersionNumber(2, 2, 0);
    case Feature::ExplicitTorrentDownloadPath: return m_apiVersion >= QVersionNumber(2, 16, 2);
    case Feature::CategorySavePath:
    case Feature::EditCategory: return m_apiVersion >= QVersionNumber(2, 1, 0);
    // Earlier editCategory reconstructs options rather than patching the existing category.
    case Feature::PartialCategoryEditing: return m_apiVersion >= QVersionNumber(2, 16, 2);
    // 4.3.1 / API 2.6.1 added the missing add_trackers guards. Earlier sparse writes reset unrelated settings.
    case Feature::SparsePreferences: return m_apiVersion >= QVersionNumber(2, 6, 1);
    // Conservative gate based on the inspected 4.6.0 / 2.9.2 snapshot, not its first introduction.
    case Feature::InactiveSeedingLimit:
        return (m_applicationVersion >= QVersionNumber(4, 6, 0)) && (m_apiVersion >= QVersionNumber(2, 9, 2));
    case Feature::TorrentShareLimitAction: return m_apiVersion >= QVersionNumber(2, 15, 1);
    // Conservative gate based on the inspected 5.3.0 / 2.16.2 snapshot, not its first introduction.
    case Feature::SharingLimitMode:
    case Feature::CategoryShareLimits:
        return (m_applicationVersion >= QVersionNumber(5, 3, 0)) && (m_apiVersion >= QVersionNumber(2, 16, 2));
    case Feature::TorrentShareLimits: return true;
    case Feature::RemoteDirectoryBrowsing:
    case Feature::TorrentExport:
    case Feature::TorrentCreator:
        return (m_applicationVersion >= QVersionNumber(5, 0, 0)) && (m_apiVersion >= QVersionNumber(2, 11, 2));
    case Feature::TorrentMetadata: return m_apiVersion >= minimumTorrentMetadataAPIVersion();
    case Feature::Logs:
    case Feature::RSS: return true;
    case Feature::RSSRefresh:
        // 4.1.8 added refreshItem without advancing WebAPI 2.2.
        return m_applicationVersion >= QVersionNumber(4, 1, 8);
    case Feature::RSSMarkRead:
        return m_apiVersion >= QVersionNumber(2, 5, 1);
    }
    return false;
}

QVersionNumber Remote::APIProfile::apiVersion() const
{
    return m_apiVersion;
}

QVersionNumber Remote::APIProfile::applicationVersion() const
{
    return m_applicationVersion;
}

std::optional<QString> Remote::APIProfile::endpoint(const Operation operation) const
{
    if (m_family == APIFamily::Legacy)
    {
        switch (operation)
        {
        case Operation::Login: return u"/login"_s;
        case Operation::Logout: return u"/logout"_s;
        case Operation::ApplicationVersion: return u"/version/qbittorrent"_s;
        case Operation::APIVersion: return u"/version/api"_s;
        case Operation::MainData: return u"/sync/maindata"_s;
        case Operation::TorrentPeers: return u"/sync/torrent_peers"_s;
        case Operation::AddPeers:
        case Operation::BanPeers: return std::nullopt;
        case Operation::TorrentProperties: return u"/query/propertiesGeneral"_s;
        case Operation::TorrentTrackers: return u"/query/propertiesTrackers"_s;
        case Operation::TorrentWebSeeds: return u"/query/propertiesWebSeeds"_s;
        case Operation::TorrentFiles: return u"/query/propertiesFiles"_s;
        case Operation::TorrentPieceStates: return u"/query/getPieceStates"_s;
        case Operation::TorrentPieceAvailability: return std::nullopt;
        case Operation::FilePriority: return u"/command/setFilePrio"_s;
        case Operation::Start: return u"/command/resume"_s;
        case Operation::Stop: return u"/command/pause"_s;
        case Operation::Delete: return u"/command/delete"_s;
        case Operation::DeleteFiles: return u"/command/deletePerm"_s;
        case Operation::Recheck: return u"/command/recheck"_s;
        case Operation::ForceStart: return u"/command/setForceStart"_s;
        case Operation::RenameTorrent: return u"/command/rename"_s;
        case Operation::SequentialDownload: return u"/command/toggleSequentialDownload"_s;
        case Operation::FirstLastPiecePriority: return u"/command/toggleFirstLastPiecePrio"_s;
        case Operation::SuperSeeding: return u"/command/setSuperSeeding"_s;
        case Operation::AutomaticManagement: return u"/command/setAutoTMM"_s;
        case Operation::TorrentDownloadLimit: return u"/command/setTorrentsDlLimit"_s;
        case Operation::TorrentUploadLimit: return u"/command/setTorrentsUpLimit"_s;
        case Operation::SetLocation: return u"/command/setLocation"_s;
        case Operation::Reannounce:
        case Operation::AddWebSeeds:
        case Operation::EditWebSeed:
        case Operation::RemoveWebSeeds:
        case Operation::RSSMoveItem:
        case Operation::RSSSetFeedURL:
        case Operation::BuildInfo:
        case Operation::RotateAPIKey:
        case Operation::DeleteAPIKey:
            return std::nullopt;
        case Operation::QueueTop: return u"/command/topPrio"_s;
        case Operation::QueueUp: return u"/command/increasePrio"_s;
        case Operation::QueueDown: return u"/command/decreasePrio"_s;
        case Operation::QueueBottom: return u"/command/bottomPrio"_s;
        case Operation::ToggleSpeedLimits: return u"/command/toggleAlternativeSpeedLimits"_s;
        case Operation::Preferences: return u"/query/preferences"_s;
        case Operation::SetPreferences: return u"/command/setPreferences"_s;
        case Operation::AddTrackers: return u"/command/addTrackers"_s;
        case Operation::AddTorrentURLs: return u"/command/download"_s;
        case Operation::AddTorrentFiles: return u"/command/upload"_s;
        case Operation::SetCategory: return u"/command/setCategory"_s;
        case Operation::CreateCategory: return u"/command/addCategory"_s;
        case Operation::RemoveCategories: return u"/command/removeCategories"_s;
        case Operation::EditCategory:
        case Operation::CreateTags:
        case Operation::DeleteTags:
        case Operation::AddTags:
        case Operation::RemoveTags: return std::nullopt;
        // The legacy WebUI only shipped addTrackers; editing and removing need the v2 API.
        case Operation::EditTracker:
        case Operation::RemoveTrackers: return std::nullopt;
        case Operation::PauseSession:
        case Operation::ResumeSession:
        case Operation::TorrentInfo:
        case Operation::Categories:
        case Operation::SetTorrentShareLimits:
        case Operation::SetCategoryShareLimits:
        case Operation::RenameFile:
        case Operation::RenameFolder:
        case Operation::DirectoryContent:
        case Operation::ExportTorrent:
        case Operation::LogMain:
        case Operation::LogPeers:
        case Operation::FetchMetadata:
        case Operation::ParseMetadata:
        case Operation::RSSItems:
        case Operation::RSSRules:
        case Operation::RSSAddFeed:
        case Operation::RSSAddFolder:
        case Operation::RSSRemoveItem:
        case Operation::RSSRefreshItem:
        case Operation::RSSMarkAsRead:
        case Operation::RSSSetRule:
        case Operation::RSSRenameRule:
        case Operation::RSSRemoveRule:
        case Operation::CreatorAddTask:
        case Operation::CreatorStatus:
        case Operation::CreatorTorrentFile:
        case Operation::CreatorDeleteTask:
            return std::nullopt;
        }
        // Unlisted operations are v2-only. A legacy integer API version must
        // never fall through to the dotted WebAPI version comparisons below.
        return std::nullopt;
    }

    const auto gated = [this](const Feature feature, const QString &route) -> std::optional<QString>
    {
        return supports(feature) ? std::optional<QString>(route) : std::nullopt;
    };
    switch (operation)
    {
    case Operation::Login: return u"/api/v2/auth/login"_s;
    case Operation::Logout: return u"/api/v2/auth/logout"_s;
    case Operation::ApplicationVersion: return u"/api/v2/app/version"_s;
    case Operation::APIVersion: return u"/api/v2/app/webapiVersion"_s;
    case Operation::TorrentInfo: return u"/api/v2/torrents/info"_s;
    case Operation::Categories:
        // 4.1.3 reports API 2.1 and supports editing, but exposes categories
        // only through sync/maindata. The separate read route arrives in 4.1.4.
        return ((m_apiVersion >= QVersionNumber(2, 1, 0)) && (m_applicationVersion >= QVersionNumber(4, 1, 4)))
            ? std::optional(u"/api/v2/torrents/categories"_s) : std::nullopt;
    case Operation::SetTorrentShareLimits:
        return gated(Feature::TorrentShareLimits, u"/api/v2/torrents/setShareLimits"_s);
    case Operation::SetCategoryShareLimits:
        return gated(Feature::CategoryShareLimits, u"/api/v2/torrents/editCategory"_s);
    case Operation::RenameFile:
        return gated(Feature::RenameFile, u"/api/v2/torrents/renameFile"_s);
    case Operation::RenameFolder:
        return gated(Feature::RenamePaths, u"/api/v2/torrents/renameFolder"_s);
    case Operation::DirectoryContent:
        return gated(Feature::RemoteDirectoryBrowsing, u"/api/v2/app/getDirectoryContent"_s);
    case Operation::ExportTorrent:
        return gated(Feature::TorrentExport, u"/api/v2/torrents/export"_s);
    case Operation::LogMain: return u"/api/v2/log/main"_s;
    case Operation::LogPeers: return u"/api/v2/log/peers"_s;
    case Operation::FetchMetadata:
        return gated(Feature::TorrentMetadata, u"/api/v2/torrents/fetchMetadata"_s);
    case Operation::ParseMetadata:
        return gated(Feature::TorrentMetadata, u"/api/v2/torrents/parseMetadata"_s);
    case Operation::RSSItems: return u"/api/v2/rss/items"_s;
    case Operation::RSSRules: return u"/api/v2/rss/rules"_s;
    case Operation::RSSAddFeed: return u"/api/v2/rss/addFeed"_s;
    case Operation::RSSAddFolder: return u"/api/v2/rss/addFolder"_s;
    case Operation::RSSRemoveItem: return u"/api/v2/rss/removeItem"_s;
    case Operation::RSSRefreshItem:
        return gated(Feature::RSSRefresh, u"/api/v2/rss/refreshItem"_s);
    case Operation::RSSMarkAsRead:
        return gated(Feature::RSSMarkRead, u"/api/v2/rss/markAsRead"_s);
    case Operation::RSSSetRule: return u"/api/v2/rss/setRule"_s;
    case Operation::RSSRenameRule: return u"/api/v2/rss/renameRule"_s;
    case Operation::RSSRemoveRule: return u"/api/v2/rss/removeRule"_s;
    case Operation::CreatorAddTask:
        return gated(Feature::TorrentCreator, u"/api/v2/torrentcreator/addTask"_s);
    case Operation::CreatorStatus:
        return gated(Feature::TorrentCreator, u"/api/v2/torrentcreator/status"_s);
    case Operation::CreatorTorrentFile:
        return gated(Feature::TorrentCreator, u"/api/v2/torrentcreator/torrentFile"_s);
    case Operation::CreatorDeleteTask:
        return gated(Feature::TorrentCreator, u"/api/v2/torrentcreator/deleteTask"_s);
    case Operation::MainData: return u"/api/v2/sync/maindata"_s;
    case Operation::TorrentPeers: return u"/api/v2/sync/torrentPeers"_s;
    case Operation::AddPeers:
        return supports(Feature::PeerEditing) ? std::optional<QString>(u"/api/v2/torrents/addPeers"_s) : std::nullopt;
    case Operation::BanPeers:
        return supports(Feature::PeerEditing) ? std::optional<QString>(u"/api/v2/transfer/banPeers"_s) : std::nullopt;
    case Operation::TorrentProperties: return u"/api/v2/torrents/properties"_s;
    case Operation::TorrentTrackers: return u"/api/v2/torrents/trackers"_s;
    case Operation::TorrentWebSeeds: return u"/api/v2/torrents/webseeds"_s;
    case Operation::TorrentFiles: return u"/api/v2/torrents/files"_s;
    case Operation::TorrentPieceStates: return u"/api/v2/torrents/pieceStates"_s;
    case Operation::TorrentPieceAvailability:
        // Added for 5.2.0 / WebAPI 2.15.1; earlier servers only report an average availability.
        return (m_apiVersion >= QVersionNumber(2, 15, 1)) ? std::optional<QString>(u"/api/v2/torrents/pieceAvailability"_s) : std::nullopt;
    case Operation::FilePriority: return u"/api/v2/torrents/filePrio"_s;
    case Operation::Start:
        return (m_applicationVersion.majorVersion() >= 5) ? u"/api/v2/torrents/start"_s : u"/api/v2/torrents/resume"_s;
    case Operation::Stop:
        return (m_applicationVersion.majorVersion() >= 5) ? u"/api/v2/torrents/stop"_s : u"/api/v2/torrents/pause"_s;
    case Operation::Delete: return u"/api/v2/torrents/delete"_s;
    case Operation::DeleteFiles: return u"/api/v2/torrents/delete"_s;
    case Operation::Recheck: return u"/api/v2/torrents/recheck"_s;
    case Operation::ForceStart: return u"/api/v2/torrents/setForceStart"_s;
    case Operation::RenameTorrent: return u"/api/v2/torrents/rename"_s;
    case Operation::SequentialDownload: return u"/api/v2/torrents/toggleSequentialDownload"_s;
    case Operation::FirstLastPiecePriority: return u"/api/v2/torrents/toggleFirstLastPiecePrio"_s;
    case Operation::SuperSeeding: return u"/api/v2/torrents/setSuperSeeding"_s;
    case Operation::AutomaticManagement: return u"/api/v2/torrents/setAutoManagement"_s;
    case Operation::TorrentDownloadLimit: return u"/api/v2/torrents/setDownloadLimit"_s;
    case Operation::TorrentUploadLimit: return u"/api/v2/torrents/setUploadLimit"_s;
    case Operation::SetLocation: return u"/api/v2/torrents/setLocation"_s;
    case Operation::Reannounce:
        return (m_apiVersion >= QVersionNumber(2, 0, 2)) ? std::optional<QString>(u"/api/v2/torrents/reannounce"_s) : std::nullopt;
    case Operation::AddWebSeeds:
        return (m_apiVersion >= QVersionNumber(2, 11, 4)) ? std::optional<QString>(u"/api/v2/torrents/addWebSeeds"_s) : std::nullopt;
    case Operation::EditWebSeed:
        return (m_apiVersion >= QVersionNumber(2, 11, 4)) ? std::optional<QString>(u"/api/v2/torrents/editWebSeed"_s) : std::nullopt;
    case Operation::RemoveWebSeeds:
        return (m_apiVersion >= QVersionNumber(2, 11, 4)) ? std::optional<QString>(u"/api/v2/torrents/removeWebSeeds"_s) : std::nullopt;
    case Operation::RSSMoveItem: return gated(Feature::RSS, u"/api/v2/rss/moveItem"_s);
    case Operation::RSSSetFeedURL:
        return m_apiVersion >= QVersionNumber(2, 9, 2) ? std::optional(u"/api/v2/rss/setFeedURL"_s) : std::nullopt;
    case Operation::BuildInfo:
        return m_apiVersion >= QVersionNumber(2, 3, 0) ? std::optional(u"/api/v2/app/buildInfo"_s) : std::nullopt;
    case Operation::RotateAPIKey: return m_apiVersion >= QVersionNumber(2, 16, 2) ? std::optional(u"/api/v2/app/rotateAPIKey"_s) : std::nullopt;
    case Operation::DeleteAPIKey: return m_apiVersion >= QVersionNumber(2, 16, 2) ? std::optional(u"/api/v2/app/deleteAPIKey"_s) : std::nullopt;
    case Operation::QueueTop: return u"/api/v2/torrents/topPrio"_s;
    case Operation::QueueUp: return u"/api/v2/torrents/increasePrio"_s;
    case Operation::QueueDown: return u"/api/v2/torrents/decreasePrio"_s;
    case Operation::QueueBottom: return u"/api/v2/torrents/bottomPrio"_s;
    case Operation::ToggleSpeedLimits: return u"/api/v2/transfer/toggleSpeedLimitsMode"_s;
    case Operation::Preferences: return u"/api/v2/app/preferences"_s;
    case Operation::SetPreferences: return u"/api/v2/app/setPreferences"_s;
    case Operation::AddTrackers: return u"/api/v2/torrents/addTrackers"_s;
    case Operation::AddTorrentURLs:
    case Operation::AddTorrentFiles: return u"/api/v2/torrents/add"_s;
    case Operation::SetCategory: return u"/api/v2/torrents/setCategory"_s;
    case Operation::CreateCategory: return u"/api/v2/torrents/createCategory"_s;
    case Operation::RemoveCategories: return u"/api/v2/torrents/removeCategories"_s;
    case Operation::EditCategory:
        return supports(Feature::EditCategory) ? std::optional<QString>(u"/api/v2/torrents/editCategory"_s) : std::nullopt;
    case Operation::CreateTags:
        return supports(Feature::Tags) ? std::optional<QString>(u"/api/v2/torrents/createTags"_s) : std::nullopt;
    case Operation::DeleteTags:
        return supports(Feature::Tags) ? std::optional<QString>(u"/api/v2/torrents/deleteTags"_s) : std::nullopt;
    case Operation::AddTags:
        return supports(Feature::Tags) ? std::optional<QString>(u"/api/v2/torrents/addTags"_s) : std::nullopt;
    case Operation::RemoveTags:
        return supports(Feature::Tags) ? std::optional<QString>(u"/api/v2/torrents/removeTags"_s) : std::nullopt;
    case Operation::EditTracker:
        return supports(Feature::EditTracker) ? std::optional<QString>(u"/api/v2/torrents/editTracker"_s) : std::nullopt;
    case Operation::RemoveTrackers:
        return supports(Feature::RemoveTrackers) ? std::optional<QString>(u"/api/v2/torrents/removeTrackers"_s) : std::nullopt;
    case Operation::SetTorrentSavePath:
        return gated(Feature::ExplicitTorrentDownloadPath, u"/api/v2/torrents/setSavePath"_s);
    case Operation::SetTorrentDownloadPath:
        return gated(Feature::ExplicitTorrentDownloadPath, u"/api/v2/torrents/setDownloadPath"_s);
    case Operation::TorrentDownloadFile:
        return (m_apiVersion >= QVersionNumber(2, 16, 0)) ? std::optional(u"/api/v2/torrents/downloadFile"_s) : std::nullopt;
    case Operation::TorrentSaveMetadata:
        return gated(Feature::TorrentMetadata, u"/api/v2/torrents/saveMetadata"_s);
    case Operation::FreeSpaceAtPath:
        return (m_apiVersion >= QVersionNumber(2, 15, 2)) ? std::optional(u"/api/v2/app/getFreeSpaceAtPath"_s) : std::nullopt;
    case Operation::RSSSetFeedRefreshInterval:
        return (m_apiVersion >= QVersionNumber(2, 16, 0)) ? std::optional(u"/api/v2/rss/setFeedRefreshInterval"_s) : std::nullopt;
    case Operation::RSSCloneRule:
        return (m_apiVersion >= QVersionNumber(2, 15, 4)) ? std::optional(u"/api/v2/rss/cloneRule"_s) : std::nullopt;
    case Operation::RSSImportRules:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/rss/importRules"_s) : std::nullopt;
    case Operation::RSSExportRules:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/rss/exportRules"_s) : std::nullopt;
    case Operation::RSSMatchingArticles: return u"/api/v2/rss/matchingArticles"_s;
    case Operation::SearchStart: return u"/api/v2/search/start"_s;
    case Operation::SearchStatus: return u"/api/v2/search/status"_s;
    case Operation::SearchResults: return u"/api/v2/search/results"_s;
    case Operation::SearchPlugins: return u"/api/v2/search/plugins"_s;
    case Operation::SearchStop: return u"/api/v2/search/stop"_s;
    case Operation::SearchDelete: return u"/api/v2/search/delete"_s;
    case Operation::SearchDownloadTorrent:
        return (m_apiVersion >= QVersionNumber(2, 16, 0)) ? std::optional(u"/api/v2/search/downloadTorrent"_s) : std::nullopt;
    case Operation::SearchInstallPlugin: return u"/api/v2/search/installPlugin"_s;
    case Operation::SearchUninstallPlugin: return u"/api/v2/search/uninstallPlugin"_s;
    case Operation::SearchEnablePlugin: return u"/api/v2/search/enablePlugin"_s;
    case Operation::SearchUpdatePlugins: return u"/api/v2/search/updatePlugins"_s;
    case Operation::ServerCookies:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/app/cookies"_s) : std::nullopt;
    case Operation::SetServerCookies:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/app/setCookies"_s) : std::nullopt;
    case Operation::SendTestEmail:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/app/sendTestEmail"_s) : std::nullopt;
    case Operation::NetworkInterfaceList:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/app/networkInterfaceList"_s) : std::nullopt;
    case Operation::NetworkInterfaceAddressList:
        return (m_apiVersion >= QVersionNumber(2, 16, 2)) ? std::optional(u"/api/v2/app/networkInterfaceAddressList"_s) : std::nullopt;
    case Operation::ShutdownServer: return u"/api/v2/app/shutdown"_s;
    case Operation::PauseSession:
    case Operation::ResumeSession:
        // Conservative gate based on the inspected 5.3.0 / 2.16.2 snapshot.
        if ((m_applicationVersion < QVersionNumber(5, 3, 0)) || (m_apiVersion < QVersionNumber(2, 16, 2)))
            return std::nullopt;
        return (operation == Operation::PauseSession) ? u"/api/v2/transfer/pauseSession"_s : u"/api/v2/transfer/resumeSession"_s;
    }
    return std::nullopt;
}

QString Remote::APIProfile::stoppedParameter() const
{
    return (m_applicationVersion.majorVersion() >= 5) ? u"stopped"_s : u"paused"_s;
}
