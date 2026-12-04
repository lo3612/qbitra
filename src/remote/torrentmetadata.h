// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QJsonValue>
#include <QList>
#include <QString>

namespace Remote
{
    // Shared by manual add, clipboard and RSS entry points.
    QString normalizeTorrentSource(const QString &input);

    struct MetadataFile
    {
        QString path;
        qint64 size = 0;
    };

    struct TorrentMetadata
    {
        // A parse request uploads exactly one file, so either response shape
        // identifies that source without relying on multipart iteration order.
        static std::optional<TorrentMetadata> fromResponse(const QJsonValue &value, bool uploadedFile);

        QString name;
        QString comment;
        qint64 creationDate = 0;
        QString infoHashV1;
        QString infoHashV2;
        qint64 totalSize = 0;
        QList<MetadataFile> files;
    };
}
