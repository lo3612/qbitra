// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QTimer>

#include "connection.h"
#include "torrentmetadata.h"

namespace Remote
{
    struct ContentRename
    {
        QString oldPath;
        QString newPath;
        bool folder = false;
    };

    // Configure names before submission without changing the torrent's info-hash.
    // The server task stays stopped until each rename has been read back.
    class PreAddRenameJob final : public QObject
    {
        Q_OBJECT

    public:
        explicit PreAddRenameJob(Connection *connection, QObject *parent = nullptr);
        static bool validName(const QString &name);
        static std::optional<QStringList> applyRename(const QStringList &paths, const ContentRename &rename);
        void start(const QString &source, const QString &savePath, AddTorrentOptions options,
            const TorrentMetadata &metadata, const QList<ContentRename> &renames);
        const std::optional<AddTorrentResult> &result() const;

    signals:
        void finished(bool success, const QString &message);

    private:
        enum class Phase { Idle, BeforeAdd, Adding, Inspecting, Files, Renaming, Forcing, Starting, Done };
        void inspect();
        void readFiles();
        void advance();
        void finish(bool success, const QString &message);

        Connection *m_connection;
        Phase m_phase = Phase::Idle;
        QTimer m_timeout;
        QTimer m_poll;
        quint64 m_request = 0;
        QString m_source;
        QString m_savePath;
        QString m_id;
        QStringList m_ids;
        QStringList m_paths;
        QList<qint64> m_sizes;
        QList<ContentRename> m_renames;
        AddTorrentOptions m_options;
        std::optional<AddTorrentResult> m_result;
        int m_next = 0;
        bool m_resume = false;
        bool m_force = false;
        bool m_verifying = false;
    };
}
