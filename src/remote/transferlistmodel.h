// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <functional>

#include <QAbstractTableModel>
#include <QHash>
#include <QIcon>
#include <QJsonObject>
#include <QStringList>

#include "gui/transferlistcolumns.h"

namespace Remote
{
    class SyncStore;

    class TransferListModel final : public QAbstractTableModel, public TransferListColumns
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(TransferListModel)

    public:
        // The clock returns Unix seconds, matching the server's last_activity values.
        using Clock = std::function<qint64()>;

        enum RemoteRole
        {
            TorrentIDRole = AdditionalUnderlyingDataRole + 1,
            TorrentObjectRole
        };

        explicit TransferListModel(const SyncStore *store, QObject *parent = nullptr, Clock clock = {});
        int rowCount(const QModelIndex &parent = {}) const override;
        int columnCount(const QModelIndex &parent = {}) const override;
        QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
        QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
        QModelIndex indexForID(const QString &id, int column = TR_NAME) const;
        QJsonObject torrent(const QString &id) const;
        void setHideZeroMode(int mode);
        void setStateColorsEnabled(bool enabled);
        void refreshFormattedValues();

        static QString normalizedState(const QJsonObject &torrent);
        static QString friendlyUnit(double bytes, bool speed = false);
        static QString duration(qint64 seconds, qint64 maximum = -1);

    signals:
        // Bracket one synchronized update so controllers can retain selection by ID.
        void synchronizationStarted();
        void synchronizationFinished(bool filtersChanged);

    private:
        int m_hideZeroMode = -1;
        void update(const QStringList &updated, const QStringList &removed);
        QVariant value(const QJsonObject &torrent, int column, bool additional = false) const;
        QString displayValue(const QJsonObject &torrent, int column) const;
        void rebuildRowIndex();
        void refreshLastActivity();

        const SyncStore *m_store;
        Clock m_clock;
        QStringList m_rows;
        QHash<QString, int> m_rowIndex;
        QHash<QString, QJsonObject> m_torrents;
        QHash<QString, QString> m_lastActivityLabels;
        mutable QHash<QString, QIcon> m_stateIcons;
        bool m_stateColorsEnabled = true;
    };
}
