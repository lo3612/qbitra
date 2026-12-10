// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QString>
#include <QVersionNumber>

namespace Remote
{
    enum class APIFamily
    {
        Legacy,
        V2
    };

    enum class Operation
    {
        Login,
        Logout,
        ApplicationVersion,
        APIVersion,
        MainData,
        TorrentPeers,
        AddPeers,
        BanPeers,
        TorrentProperties,
        TorrentTrackers,
        TorrentWebSeeds,
        TorrentFiles,
        TorrentPieceStates,
        TorrentPieceAvailability,
        FilePriority,
        Start,
        Stop,
        Delete,
        DeleteFiles,
        Recheck,
        ForceStart,
        Reannounce,
        RenameTorrent,
        SequentialDownload,
        FirstLastPiecePriority,
        SuperSeeding,
        AutomaticManagement,
        TorrentDownloadLimit,
        TorrentUploadLimit,
        SetLocation,
        SetTorrentSavePath,
        SetTorrentDownloadPath,
        AddWebSeeds,
        EditWebSeed,
        RemoveWebSeeds,
        RSSMoveItem,
        RSSSetFeedURL,
        BuildInfo,
        RotateAPIKey,
        DeleteAPIKey,
        ServerCookies,
        SetServerCookies,
        SendTestEmail,
        NetworkInterfaceList,
        NetworkInterfaceAddressList,
        ShutdownServer,
        QueueTop,
        QueueUp,
        QueueDown,
        QueueBottom,
        ToggleSpeedLimits,
        Preferences,
        SetPreferences,
        PauseSession,
        ResumeSession,
        AddTrackers,
        EditTracker,
        RemoveTrackers,
        AddTorrentURLs,
        AddTorrentFiles,
        SetCategory,
        AddTags,
        RemoveTags,
        CreateCategory,
        EditCategory,
        RemoveCategories,
        CreateTags,
        DeleteTags,
        TorrentInfo,
        Categories,
        SetTorrentShareLimits,
        SetCategoryShareLimits,
        RenameFile,
        RenameFolder,
        DirectoryContent,
        ExportTorrent,
        LogMain,
        LogPeers,
        FetchMetadata,
        ParseMetadata,
        TorrentSaveMetadata,
        TorrentDownloadFile,
        FreeSpaceAtPath,
        RSSItems,
        RSSRules,
        RSSAddFeed,
        RSSAddFolder,
        RSSRemoveItem,
        RSSRefreshItem,
        RSSMarkAsRead,
        RSSSetRule,
        RSSRenameRule,
        RSSRemoveRule,
        RSSSetFeedRefreshInterval,
        RSSCloneRule,
        RSSImportRules,
        RSSExportRules,
        RSSMatchingArticles,
        SearchStart,
        SearchStatus,
        SearchResults,
        SearchPlugins,
        SearchStop,
        SearchDelete,
        SearchDownloadTorrent,
        SearchInstallPlugin,
        SearchUninstallPlugin,
        SearchEnablePlugin,
        SearchUpdatePlugins,
        CreatorAddTask,
        CreatorStatus,
        CreatorTorrentFile,
        CreatorDeleteTask,
        Count
    };

    enum class Feature
    {
        Tags,
        AddTorrentTags,
        PeerEditing,
        MultipleFilePriorities,
        FileIndexes,
        RenameFile,
        RenamePaths,
        EditTracker,
        RemoveTrackers,
        TrackerTiers,
        TrackerRemoveEncodedURLs,
        StructuredAddResult,
        ReliableHTTPAddAcceptance,
        ExplicitAddSavePath,
        ExplicitTorrentDownloadPath,
        CategorySavePath,
        EditCategory,
        PartialCategoryEditing,
        SparsePreferences,
        InactiveSeedingLimit,
        TorrentShareLimitAction,
        SharingLimitMode,
        TorrentShareLimits,
        CategoryShareLimits,
        RemoteDirectoryBrowsing,
        TorrentExport,
        TorrentMetadata,
        TorrentCreator,
        Logs,
        RSS,
        RSSRefresh,
        RSSMarkRead,
        PreAddContentRename,
        AddContentLayout,
        AddQueueTop,
        AddCategory,
        AddRename,
        AddStopCondition,
        AddForced,
        AdvancedAddOptions,
        AddSeedMode,
        Count
    };

    enum class LegacyFeature
    {
        DownloadMultipart,
        AddPaused,
        AddSkipChecking,
        AddRootFolder,
        SetLabel,
        SetCategory,
        TorrentPeers,
        PieceStates,
        RefererRequired,
        Count
    };

    class APIProfile final
    {
    public:
        // Returns no profile for unknown protocol families or malformed versions.
        static std::optional<APIProfile> fromVersions(const QString &applicationVersion, const QString &apiVersion);
        static QVersionNumber minimumTorrentMetadataAPIVersion();

        APIFamily family() const;
        QVersionNumber apiVersion() const;
        QVersionNumber applicationVersion() const;
        bool supports(Feature feature) const;
        bool supportsLegacy(LegacyFeature feature) const;
        std::optional<QString> endpoint(Operation operation) const;
        QString stoppedParameter() const;

    private:
        APIProfile(APIFamily family, QVersionNumber applicationVersion, QVersionNumber apiVersion);

        APIFamily m_family;
        QVersionNumber m_applicationVersion;
        QVersionNumber m_apiVersion;
    };
}
