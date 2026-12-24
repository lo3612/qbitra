// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "resourceoperations.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QJsonDocument>
#include <QStringList>
#include <QUrl>

using namespace Qt::Literals::StringLiterals;

namespace
{
    using Parameters = QMap<QString, QString>;

    bool fields(const Parameters &parameters, const QStringList &required, const QStringList &optional = {})
    {
        for (const QString &key : required)
        {
            if (!parameters.contains(key))
                return false;
        }
        for (auto it = parameters.cbegin(); it != parameters.cend(); ++it)
        {
            if (!required.contains(it.key()) && !optional.contains(it.key()))
                return false;
        }
        return true;
    }

    bool text(const QString &value, const bool allowEmpty = false)
    {
        return (allowEmpty || !value.trimmed().isEmpty()) && !value.contains(QChar::Null)
            && !value.contains(u'\r') && !value.contains(u'\n');
    }

    bool integer(const QString &value, const int minimum = (std::numeric_limits<int>::min)())
    {
        bool ok = false;
        const int number = value.toInt(&ok);
        return ok && (number >= minimum);
    }

    bool optionalInteger(const Parameters &parameters, const QString &key,
                         const int minimum = (std::numeric_limits<int>::min)())
    {
        return !parameters.contains(key) || integer(parameters.value(key), minimum);
    }

    bool optionalBool(const Parameters &parameters, const QString &key)
    {
        if (!parameters.contains(key))
            return true;
        const QString value = parameters.value(key);
        return (value == u"true") || (value == u"false") || (value == u"1") || (value == u"0");
    }

    bool absolutePath(const QString &value)
    {
        if (!text(value))
            return false;
        return value.startsWith(u'/') || value.startsWith(u"\\\\")
            || ((value.size() >= 3) && value.at(0).isLetter() && (value.at(1) == u':')
                && ((value.at(2) == u'/') || (value.at(2) == u'\\')));
    }

    bool relativePath(const QString &value)
    {
        if (!text(value) || absolutePath(value) || value.contains(u'\\') || value.startsWith(u':'))
            return false;
        const QStringList components = value.split(u'/');
        for (const QString &component : components)
        {
            if (component.isEmpty() || (component == u".") || (component == u".."))
                return false;
        }
        return true;
    }

    bool webURL(const QString &value, const bool allowCredentials = false)
    {
        const QUrl url(value, QUrl::StrictMode);
        return text(value) && url.isValid() && !url.host().isEmpty()
            && (allowCredentials || url.userInfo().isEmpty())
            && ((url.scheme() == u"http") || (url.scheme() == u"https"));
    }

    bool webURLList(const QString &value, const bool allowCredentials = false)
    {
        if (!text(value))
            return false;
        const QStringList urls = value.split(u'|', Qt::KeepEmptyParts);
        return !urls.isEmpty() && std::all_of(urls.cbegin(), urls.cend(), [allowCredentials](const QString &url)
        {
            return webURL(url, allowCredentials);
        });
    }

    bool itemPath(const QString &value, const bool allowRoot = false)
    {
        return text(value, allowRoot) && !value.startsWith(u'\\') && !value.endsWith(u'\\')
            && !value.contains(u"\\\\");
    }

    bool sharingValues(const Parameters &parameters)
    {
        if (parameters.contains(u"ratioLimit"_s))
        {
            bool ok = false;
            const double ratio = parameters.value(u"ratioLimit"_s).toDouble(&ok);
            if (!ok || !std::isfinite(ratio) || ((ratio < 0) && (ratio != -1) && (ratio != -2)))
                return false;
        }
        if (!optionalInteger(parameters, u"seedingTimeLimit"_s, -2)
            || !optionalInteger(parameters, u"inactiveSeedingTimeLimit"_s, -2))
            return false;
        const QString action = parameters.value(u"shareLimitAction"_s);
        if (parameters.contains(u"shareLimitAction"_s) && (action != u"Default") && (action != u"Stop")
            && (action != u"Remove") && (action != u"RemoveWithContent") && (action != u"EnableSuperSeeding"))
            return false;
        const QString mode = parameters.value(u"shareLimitsMode"_s);
        return !parameters.contains(u"shareLimitsMode"_s) || (mode == u"Default")
            || (mode == u"MatchAny") || (mode == u"MatchAll");
    }

    bool jsonObject(const QString &value)
    {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(value.toUtf8(), &error);
        return (error.error == QJsonParseError::NoError) && document.isObject();
    }
}

std::optional<Remote::ResourceKind> Remote::resourceKind(const Operation operation)
{
    switch (operation)
    {
    case Operation::TorrentInfo:
    case Operation::BuildInfo:
    case Operation::Categories:
    case Operation::DirectoryContent:
    case Operation::LogMain:
    case Operation::LogPeers:
    case Operation::RSSItems:
    case Operation::RSSRules:
    case Operation::CreatorStatus:
    case Operation::FreeSpaceAtPath:
    case Operation::RSSMatchingArticles:
    case Operation::SearchStatus:
    case Operation::SearchResults:
    case Operation::SearchPlugins:
    case Operation::ServerCookies:
    case Operation::NetworkInterfaceList:
    case Operation::NetworkInterfaceAddressList:
        return ResourceKind::JSONRead;
    case Operation::FetchMetadata:
    case Operation::RotateAPIKey:
    case Operation::ParseMetadata:
    case Operation::CreatorAddTask:
    case Operation::SearchStart:
        return ResourceKind::JSONPost;
    case Operation::ExportTorrent:
    case Operation::CreatorTorrentFile:
    case Operation::TorrentSaveMetadata:
    case Operation::TorrentDownloadFile:
    case Operation::RSSExportRules:
        return ResourceKind::BinaryRead;
    case Operation::SetTorrentShareLimits:
    case Operation::SetCategoryShareLimits:
    case Operation::RenameFile:
    case Operation::RenameFolder:
    case Operation::RSSAddFeed:
    case Operation::RSSAddFolder:
    case Operation::RSSRemoveItem:
    case Operation::RSSRefreshItem:
    case Operation::RSSMarkAsRead:
    case Operation::RSSSetRule:
    case Operation::RSSRenameRule:
    case Operation::RSSRemoveRule:
    case Operation::CreatorDeleteTask:
    case Operation::ForceStart:
    case Operation::Reannounce:
    case Operation::RenameTorrent:
    case Operation::SequentialDownload:
    case Operation::FirstLastPiecePriority:
    case Operation::SuperSeeding:
    case Operation::AutomaticManagement:
    case Operation::TorrentDownloadLimit:
    case Operation::TorrentUploadLimit:
    case Operation::SetLocation:
    case Operation::AddWebSeeds:
    case Operation::EditWebSeed:
    case Operation::RemoveWebSeeds:
    case Operation::RSSMoveItem:
    case Operation::RSSSetFeedURL:
    case Operation::DeleteAPIKey:
    case Operation::SetTorrentSavePath:
    case Operation::SetTorrentDownloadPath:
    case Operation::RSSSetFeedRefreshInterval:
    case Operation::RSSCloneRule:
    case Operation::SearchStop:
    case Operation::SearchDelete:
    case Operation::SearchDownloadTorrent:
    case Operation::SearchInstallPlugin:
    case Operation::SearchUninstallPlugin:
    case Operation::SearchEnablePlugin:
    case Operation::SearchUpdatePlugins:
    case Operation::SetServerCookies:
    case Operation::SendTestEmail:
    case Operation::ShutdownServer:
        return ResourceKind::Command;
    default:
        return std::nullopt;
    }
}

bool Remote::validResourceParameters(const Operation operation, const Parameters &parameters, const APIProfile &profile)
{
    if (!resourceKind(operation) || !profile.endpoint(operation))
        return false;

    switch (operation)
    {
    case Operation::BuildInfo:
    case Operation::RotateAPIKey:
    case Operation::DeleteAPIKey:
    case Operation::SearchPlugins:
    case Operation::SearchUpdatePlugins:
    case Operation::ServerCookies:
    case Operation::SendTestEmail:
    case Operation::NetworkInterfaceList:
    case Operation::ShutdownServer:
    case Operation::RSSExportRules:
        return parameters.isEmpty();
    case Operation::NetworkInterfaceAddressList:
        return fields(parameters, {u"iface"_s}) && text(parameters.value(u"iface"_s), true);
    case Operation::SetServerCookies:
        return fields(parameters, {u"cookies"_s})
            && QJsonDocument::fromJson(parameters.value(u"cookies"_s).toUtf8()).isArray();
    case Operation::SearchStart:
        return fields(parameters, {u"pattern"_s, u"category"_s, u"plugins"_s})
            && text(parameters.value(u"pattern"_s)) && text(parameters.value(u"category"_s))
            && text(parameters.value(u"plugins"_s));
    case Operation::SearchStatus:
        return fields(parameters, {}, {u"id"_s}) && optionalInteger(parameters, u"id"_s, 0);
    case Operation::SearchResults:
        return fields(parameters, {u"id"_s}, {u"limit"_s, u"offset"_s})
            && integer(parameters.value(u"id"_s), 1)
            && optionalInteger(parameters, u"limit"_s, 0) && optionalInteger(parameters, u"offset"_s, 0);
    case Operation::SearchStop:
    case Operation::SearchDelete:
        return fields(parameters, {u"id"_s}) && integer(parameters.value(u"id"_s), 1);
    case Operation::SearchDownloadTorrent:
    {
        const QString url = parameters.value(u"torrentUrl"_s);
        const bool magnet = url.startsWith(u"magnet:", Qt::CaseInsensitive);
        return fields(parameters, {u"torrentUrl"_s, u"pluginName"_s})
            && (magnet ? text(url) : webURL(url)) && text(parameters.value(u"pluginName"_s), magnet);
    }
    case Operation::SearchInstallPlugin:
        return fields(parameters, {u"sources"_s}) && webURL(parameters.value(u"sources"_s));
    case Operation::SearchEnablePlugin:
        return fields(parameters, {u"names"_s, u"enable"_s}) && text(parameters.value(u"names"_s))
            && optionalBool(parameters, u"enable"_s);
    case Operation::SearchUninstallPlugin:
        return fields(parameters, {u"names"_s}) && text(parameters.value(u"names"_s));
    case Operation::ForceStart:
    case Operation::SuperSeeding:
        return fields(parameters, {u"hashes"_s, u"value"_s})
            && text(parameters.value(u"hashes"_s)) && optionalBool(parameters, u"value"_s);
    case Operation::SequentialDownload:
    case Operation::FirstLastPiecePriority:
        return fields(parameters, {u"hashes"_s}) && text(parameters.value(u"hashes"_s));
    case Operation::AutomaticManagement:
        return fields(parameters, {u"hashes"_s, u"enable"_s})
            && text(parameters.value(u"hashes"_s)) && optionalBool(parameters, u"enable"_s);
    case Operation::TorrentDownloadLimit:
    case Operation::TorrentUploadLimit:
        return fields(parameters, {u"hashes"_s, u"limit"_s})
            && text(parameters.value(u"hashes"_s)) && integer(parameters.value(u"limit"_s), -1);
    case Operation::SetLocation:
        return fields(parameters, {u"hashes"_s, u"location"_s})
            && text(parameters.value(u"hashes"_s)) && absolutePath(parameters.value(u"location"_s));
    case Operation::SetTorrentSavePath:
    case Operation::SetTorrentDownloadPath:
        return fields(parameters, {u"id"_s, u"path"_s}) && text(parameters.value(u"id"_s))
            && (absolutePath(parameters.value(u"path"_s))
                || ((operation == Operation::SetTorrentDownloadPath) && parameters.value(u"path"_s).isEmpty()));
    case Operation::RenameTorrent:
        return fields(parameters, {u"hash"_s, u"name"_s})
            && text(parameters.value(u"hash"_s)) && text(parameters.value(u"name"_s));
    case Operation::Reannounce:
        return fields(parameters, {u"hashes"_s}, {u"urls"_s}) && text(parameters.value(u"hashes"_s))
            && (!parameters.contains(u"urls"_s) || ((profile.apiVersion() >= QVersionNumber(2, 16, 2))
                && text(parameters.value(u"urls"_s))));
    case Operation::AddWebSeeds:
        return fields(parameters, {u"hash"_s, u"urls"_s})
            && text(parameters.value(u"hash"_s)) && webURLList(parameters.value(u"urls"_s));
    case Operation::RemoveWebSeeds:
        return fields(parameters, {u"hash"_s, u"urls"_s})
            && text(parameters.value(u"hash"_s)) && webURLList(parameters.value(u"urls"_s), true);
    case Operation::EditWebSeed:
        return fields(parameters, {u"hash"_s, u"origUrl"_s, u"newUrl"_s})
            && text(parameters.value(u"hash"_s)) && webURL(parameters.value(u"origUrl"_s), true)
            && webURL(parameters.value(u"newUrl"_s));
    case Operation::RSSMoveItem:
        return fields(parameters, {u"itemPath"_s, u"destPath"_s})
            && text(parameters.value(u"itemPath"_s)) && text(parameters.value(u"destPath"_s))
            && !parameters.value(u"destPath"_s).startsWith(parameters.value(u"itemPath"_s) + u'\\');
    case Operation::RSSSetFeedURL:
        return fields(parameters, {u"path"_s, u"url"_s})
            && text(parameters.value(u"path"_s)) && text(parameters.value(u"url"_s));
    case Operation::TorrentInfo:
        return fields(parameters, {}, {u"hashes"_s, u"filter"_s, u"category"_s, u"tag"_s, u"sort"_s,
            u"reverse"_s, u"limit"_s, u"offset"_s}) && optionalBool(parameters, u"reverse"_s)
            && optionalInteger(parameters, u"limit"_s) && optionalInteger(parameters, u"offset"_s)
            && (!parameters.contains(u"hashes"_s) || text(parameters.value(u"hashes"_s)));
    case Operation::Categories:
    case Operation::RSSRules:
    case Operation::ParseMetadata:
        return parameters.isEmpty();
    case Operation::DirectoryContent:
        return fields(parameters, {u"dirPath"_s}, {u"mode"_s, u"withMetadata"_s})
            && absolutePath(parameters.value(u"dirPath"_s)) && optionalBool(parameters, u"withMetadata"_s)
            && (!parameters.contains(u"mode"_s) || (parameters.value(u"mode"_s) == u"all")
                || (parameters.value(u"mode"_s) == u"dirs") || (parameters.value(u"mode"_s) == u"files"));
    case Operation::FreeSpaceAtPath:
        return fields(parameters, {u"path"_s}) && absolutePath(parameters.value(u"path"_s));
    case Operation::LogMain:
        return fields(parameters, {}, {u"last_known_id"_s, u"normal"_s, u"info"_s, u"warning"_s, u"critical"_s})
            && optionalInteger(parameters, u"last_known_id"_s, -1) && optionalBool(parameters, u"normal"_s)
            && optionalBool(parameters, u"info"_s) && optionalBool(parameters, u"warning"_s)
            && optionalBool(parameters, u"critical"_s);
    case Operation::LogPeers:
        return fields(parameters, {}, {u"last_known_id"_s}) && optionalInteger(parameters, u"last_known_id"_s, -1);
    case Operation::RSSItems:
        return fields(parameters, {}, {u"withData"_s}) && optionalBool(parameters, u"withData"_s);
    case Operation::CreatorStatus:
        return fields(parameters, {}, {u"taskID"_s})
            && (!parameters.contains(u"taskID"_s) || text(parameters.value(u"taskID"_s), true));
    case Operation::ExportTorrent:
        return fields(parameters, {u"hash"_s}) && text(parameters.value(u"hash"_s));
    case Operation::TorrentDownloadFile:
        return fields(parameters, {u"hash"_s, u"file"_s}) && text(parameters.value(u"hash"_s))
            && integer(parameters.value(u"file"_s), 0);
    case Operation::CreatorTorrentFile:
    case Operation::CreatorDeleteTask:
        return fields(parameters, {u"taskID"_s}) && text(parameters.value(u"taskID"_s));
    case Operation::FetchMetadata:
        return fields(parameters, {u"source"_s}, {u"downloader"_s}) && text(parameters.value(u"source"_s))
            && (!parameters.contains(u"downloader"_s) || text(parameters.value(u"downloader"_s), true));
    case Operation::TorrentSaveMetadata:
        return fields(parameters, {u"source"_s}) && text(parameters.value(u"source"_s));
    case Operation::CreatorAddTask:
        return fields(parameters, {u"sourcePath"_s, u"startSeeding"_s},
            {u"torrentFilePath"_s, u"pieceSize"_s, u"private"_s, u"ignoreDotfiles"_s, u"format"_s,
                u"optimizeAlignment"_s, u"paddedFileSizeLimit"_s, u"comment"_s, u"source"_s, u"trackers"_s, u"urlSeeds"_s})
            && absolutePath(parameters.value(u"sourcePath"_s)) && optionalBool(parameters, u"startSeeding"_s)
            && (!parameters.contains(u"torrentFilePath"_s) || absolutePath(parameters.value(u"torrentFilePath"_s)))
            && optionalInteger(parameters, u"pieceSize"_s, 0) && optionalInteger(parameters, u"paddedFileSizeLimit"_s, -1)
            && optionalBool(parameters, u"private"_s) && optionalBool(parameters, u"ignoreDotfiles"_s)
            && optionalBool(parameters, u"optimizeAlignment"_s)
            && (!parameters.contains(u"format"_s) || (parameters.value(u"format"_s) == u"v1")
                || (parameters.value(u"format"_s) == u"v2") || (parameters.value(u"format"_s) == u"hybrid"));
    case Operation::SetTorrentShareLimits:
    {
        QStringList required {u"hashes"_s, u"ratioLimit"_s, u"seedingTimeLimit"_s};
        if (profile.supports(Feature::InactiveSeedingLimit))
            required.append(u"inactiveSeedingTimeLimit"_s);
        if (profile.supports(Feature::TorrentShareLimitAction))
            required.append(u"shareLimitAction"_s);
        if (profile.supports(Feature::SharingLimitMode))
            required.append(u"shareLimitsMode"_s);
        return fields(parameters, required) && text(parameters.value(u"hashes"_s)) && sharingValues(parameters);
    }
    case Operation::SetCategoryShareLimits:
        return fields(parameters, {u"category"_s}, {u"ratioLimit"_s, u"seedingTimeLimit"_s,
            u"inactiveSeedingTimeLimit"_s, u"shareLimitAction"_s, u"shareLimitsMode"_s})
            && (parameters.size() > 1) && text(parameters.value(u"category"_s)) && sharingValues(parameters);
    case Operation::RenameFile:
        if (!profile.supports(Feature::RenamePaths))
        {
            const QString name = parameters.value(u"name"_s);
            return fields(parameters, {u"hash"_s, u"id"_s, u"name"_s})
                && text(parameters.value(u"hash"_s)) && integer(parameters.value(u"id"_s), 0)
                && relativePath(name) && !name.contains(u'/');
        }
        [[fallthrough]];
    case Operation::RenameFolder:
        return profile.supports(Feature::RenamePaths) && fields(parameters, {u"hash"_s, u"oldPath"_s, u"newPath"_s})
            && text(parameters.value(u"hash"_s)) && relativePath(parameters.value(u"oldPath"_s))
            && relativePath(parameters.value(u"newPath"_s));
    case Operation::RSSAddFeed:
        return fields(parameters, {u"url"_s, u"path"_s}, {u"refreshInterval"_s})
            && webURL(parameters.value(u"url"_s)) && itemPath(parameters.value(u"path"_s), true)
            && optionalInteger(parameters, u"refreshInterval"_s, 0);
    case Operation::RSSAddFolder:
    case Operation::RSSRemoveItem:
        return fields(parameters, {u"path"_s}) && itemPath(parameters.value(u"path"_s));
    case Operation::RSSRefreshItem:
        return fields(parameters, {u"itemPath"_s}) && itemPath(parameters.value(u"itemPath"_s), true);
    case Operation::RSSMarkAsRead:
        return fields(parameters, {u"itemPath"_s}, {u"articleId"_s})
            && itemPath(parameters.value(u"itemPath"_s), true)
            && (!parameters.contains(u"articleId"_s) || text(parameters.value(u"articleId"_s)));
    case Operation::RSSSetRule:
        return fields(parameters, {u"ruleName"_s, u"ruleDef"_s}) && text(parameters.value(u"ruleName"_s))
            && jsonObject(parameters.value(u"ruleDef"_s));
    case Operation::RSSSetFeedRefreshInterval:
        return fields(parameters, {u"path"_s, u"refreshInterval"_s}) && itemPath(parameters.value(u"path"_s))
            && integer(parameters.value(u"refreshInterval"_s), 0);
    case Operation::RSSCloneRule:
        return fields(parameters, {u"sourceName"_s, u"cloneName"_s}) && text(parameters.value(u"sourceName"_s))
            && text(parameters.value(u"cloneName"_s));
    case Operation::RSSMatchingArticles:
        return fields(parameters, {u"ruleName"_s}) && text(parameters.value(u"ruleName"_s));
    case Operation::RSSRenameRule:
        return fields(parameters, {u"ruleName"_s, u"newRuleName"_s})
            && text(parameters.value(u"ruleName"_s)) && text(parameters.value(u"newRuleName"_s));
    case Operation::RSSRemoveRule:
        return fields(parameters, {u"ruleName"_s}) && text(parameters.value(u"ruleName"_s));
    default:
        return false;
    }
}
