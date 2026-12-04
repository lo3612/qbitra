// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "queuepreferences.h"

#include <cmath>
#include <limits>

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool validInteger(const QJsonValue &value, const int minimum, const int maximum)
    {
        return value.isDouble() && (value.toDouble() >= minimum)
            && (value.toDouble() <= maximum)
            && (std::floor(value.toDouble()) == value.toDouble());
    }

    bool validCount(const QJsonValue &value)
    {
        return validInteger(value, -1, std::numeric_limits<int>::max());
    }
}

std::optional<Remote::SlowTorrentPreferences> Remote::SlowTorrentPreferences::fromJson(const QJsonObject &preferences)
{
    const QJsonValue enabled = preferences.value(u"dont_count_slow_torrents"_s);
    const QJsonValue downloads = preferences.value(u"slow_torrent_dl_rate_threshold"_s);
    const QJsonValue uploads = preferences.value(u"slow_torrent_ul_rate_threshold"_s);
    const QJsonValue timer = preferences.value(u"slow_torrent_inactive_timer"_s);
    const auto readableInteger = [](const QJsonValue &value)
    {
        return validInteger(value, std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
    };
    if (!enabled.isBool() || !readableInteger(downloads) || !readableInteger(uploads) || !readableInteger(timer))
        return std::nullopt;
    return SlowTorrentPreferences {enabled.toBool(), downloads.toInt(), uploads.toInt(), timer.toInt()};
}

bool Remote::SlowTorrentPreferences::isEditable() const
{
    // The upstream spin boxes use these ranges. 2,000,000 KiB/s also remains
    // inside signed int when the server multiplies it by 1024.
    return (downloadRateThreshold >= 0) && (downloadRateThreshold <= 2000000)
        && (uploadRateThreshold >= 0) && (uploadRateThreshold <= 2000000)
        && (inactiveTimer >= 1) && (inactiveTimer <= 999999);
}

QJsonObject Remote::SlowTorrentPreferences::changedFields(const SlowTorrentPreferences &desired) const
{
    QJsonObject patch;
    if (!isEditable() || !desired.isEditable())
        return patch;
    if (dontCountSlowTorrents != desired.dontCountSlowTorrents)
        patch.insert(u"dont_count_slow_torrents"_s, desired.dontCountSlowTorrents);
    if (downloadRateThreshold != desired.downloadRateThreshold)
        patch.insert(u"slow_torrent_dl_rate_threshold"_s, desired.downloadRateThreshold);
    if (uploadRateThreshold != desired.uploadRateThreshold)
        patch.insert(u"slow_torrent_ul_rate_threshold"_s, desired.uploadRateThreshold);
    if (inactiveTimer != desired.inactiveTimer)
        patch.insert(u"slow_torrent_inactive_timer"_s, desired.inactiveTimer);
    return patch;
}

std::optional<Remote::QueuePreferences> Remote::QueuePreferences::fromJson(const QJsonObject &preferences)
{
    const QJsonValue enabled = preferences.value(u"queueing_enabled"_s);
    const QJsonValue downloads = preferences.value(u"max_active_downloads"_s);
    const QJsonValue uploads = preferences.value(u"max_active_uploads"_s);
    const QJsonValue torrents = preferences.value(u"max_active_torrents"_s);
    if (!enabled.isBool() || !validCount(downloads) || !validCount(uploads) || !validCount(torrents))
        return std::nullopt;
    return QueuePreferences {enabled.toBool(), downloads.toInt(), uploads.toInt(), torrents.toInt(),
        SlowTorrentPreferences::fromJson(preferences)};
}

bool Remote::QueuePreferences::isValidPatch(const QJsonObject &patch)
{
    if (patch.isEmpty())
        return false;
    for (auto it = patch.begin(); it != patch.end(); ++it)
    {
        if ((it.key() == u"queueing_enabled") || (it.key() == u"dont_count_slow_torrents"))
        {
            if (!it.value().isBool())
                return false;
        }
        else if ((it.key() == u"max_active_downloads") || (it.key() == u"max_active_uploads")
            || (it.key() == u"max_active_torrents"))
        {
            if (!validCount(it.value()))
                return false;
        }
        else if ((it.key() == u"slow_torrent_dl_rate_threshold") || (it.key() == u"slow_torrent_ul_rate_threshold"))
        {
            if (!validInteger(it.value(), 0, 2000000))
                return false;
        }
        else if (it.key() == u"slow_torrent_inactive_timer")
        {
            if (!validInteger(it.value(), 1, 999999))
                return false;
        }
        else
        {
            return false;
        }
    }
    return true;
}

QJsonObject Remote::QueuePreferences::changedFields(const QueuePreferences &desired) const
{
    QJsonObject patch;
    if (queueingEnabled != desired.queueingEnabled)
        patch.insert(u"queueing_enabled"_s, desired.queueingEnabled);
    if (maxActiveDownloads != desired.maxActiveDownloads)
        patch.insert(u"max_active_downloads"_s, desired.maxActiveDownloads);
    if (maxActiveUploads != desired.maxActiveUploads)
        patch.insert(u"max_active_uploads"_s, desired.maxActiveUploads);
    if (maxActiveTorrents != desired.maxActiveTorrents)
        patch.insert(u"max_active_torrents"_s, desired.maxActiveTorrents);
    if (slowTorrents && desired.slowTorrents)
    {
        const QJsonObject slowPatch = slowTorrents->changedFields(*desired.slowTorrents);
        for (auto it = slowPatch.constBegin(); it != slowPatch.constEnd(); ++it)
            patch.insert(it.key(), it.value());
    }
    return patch;
}
