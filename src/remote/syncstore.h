// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QStringList>

namespace Remote
{
    // A view of remote state only. No task execution or disk persistence.
    class SyncStore final : public QObject
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(SyncStore)

    public:
        explicit SyncStore(QObject *parent = nullptr);

        int responseId() const;
        const QHash<QString, QJsonObject> &torrents() const;
        const QJsonObject &serverState() const;
        const QJsonObject &categories() const;
        const QStringList &tags() const;
        const QJsonObject &trackers() const;
        bool hasTrackerMap() const;
        bool apply(const QJsonObject &response);
        void invalidateCursor();
        void reset();

    signals:
        void changed(const QStringList &updatedIDs, const QStringList &removedIDs);

    private:
        int m_responseId = 0;
        bool m_hasFullUpdate = false;
        QHash<QString, QJsonObject> m_torrents;
        QJsonObject m_serverState;
        QJsonObject m_categories;
        QStringList m_tags;
        QJsonObject m_trackers;
        bool m_hasTrackerMap = false;
    };
}
