// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace Remote
{
    struct RSSFeed
    {
        QString url;
        bool loading = false;
        bool hasError = false;
        QList<QJsonObject> articles;
        qint64 refreshInterval = 0;
    };

    // A complete server snapshot, separate from the local RSS engine.
    struct RSSData
    {
        QJsonObject raw;
        QStringList folders;
        QMap<QString, RSSFeed> feeds;

        static std::optional<RSSData> fromJSON(const QJsonObject &value);
        static QString joinPath(const QString &parent, const QString &name);
        static bool validPath(const QString &path);
        bool contains(const QString &path) const;
        QList<QJsonObject> articles(const QString &path) const;
        QList<QJsonObject> articles(const QStringList &paths) const;
    };
}
