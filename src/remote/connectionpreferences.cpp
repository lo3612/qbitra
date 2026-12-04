// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connectionpreferences.h"

#include <cmath>
#include <limits>

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool readableInteger(const QJsonValue &value)
    {
        return value.isDouble() && (value.toDouble() >= (std::numeric_limits<int>::min)())
            && (value.toDouble() <= (std::numeric_limits<int>::max)())
            && (std::floor(value.toDouble()) == value.toDouble());
    }

    bool canonicalLimit(const int value)
    {
        return (value == -1) || (value > 0);
    }
}

std::optional<Remote::ConnectionPreferences> Remote::ConnectionPreferences::fromJson(const QJsonObject &preferences)
{
    const QJsonValue connections = preferences.value(u"max_connec"_s);
    const QJsonValue connectionsPerTorrent = preferences.value(u"max_connec_per_torrent"_s);
    const QJsonValue uploads = preferences.value(u"max_uploads"_s);
    const QJsonValue uploadsPerTorrent = preferences.value(u"max_uploads_per_torrent"_s);
    if (!readableInteger(connections) || !readableInteger(connectionsPerTorrent)
        || !readableInteger(uploads) || !readableInteger(uploadsPerTorrent))
    {
        return std::nullopt;
    }
    return ConnectionPreferences {connections.toInt(), connectionsPerTorrent.toInt(), uploads.toInt(), uploadsPerTorrent.toInt()};
}

bool Remote::ConnectionPreferences::isEditable() const
{
    return canonicalLimit(maxConnections) && canonicalLimit(maxConnectionsPerTorrent)
        && canonicalLimit(maxUploads) && canonicalLimit(maxUploadsPerTorrent);
}

bool Remote::ConnectionPreferences::isValidPatch(const QJsonObject &patch)
{
    if (patch.isEmpty())
        return false;
    for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
    {
        if ((it.key() != u"max_connec") && (it.key() != u"max_connec_per_torrent")
            && (it.key() != u"max_uploads") && (it.key() != u"max_uploads_per_torrent"))
        {
            return false;
        }
        if (!readableInteger(it.value()) || !canonicalLimit(it.value().toInt()))
            return false;
    }
    return true;
}

QJsonObject Remote::ConnectionPreferences::changedFields(const ConnectionPreferences &desired) const
{
    QJsonObject patch;
    if (!isEditable() || !desired.isEditable())
        return patch;
    if (maxConnections != desired.maxConnections)
        patch.insert(u"max_connec"_s, desired.maxConnections);
    if (maxConnectionsPerTorrent != desired.maxConnectionsPerTorrent)
        patch.insert(u"max_connec_per_torrent"_s, desired.maxConnectionsPerTorrent);
    if (maxUploads != desired.maxUploads)
        patch.insert(u"max_uploads"_s, desired.maxUploads);
    if (maxUploadsPerTorrent != desired.maxUploadsPerTorrent)
        patch.insert(u"max_uploads_per_torrent"_s, desired.maxUploadsPerTorrent);
    return patch;
}
