// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QCollator>
#include <QJsonObject>
#include <QSet>
#include <QSortFilterProxyModel>

namespace Remote
{
    class TransferListProxy final : public QSortFilterProxyModel
    {
        Q_OBJECT

    public:
        enum class Status
        {
            All, Downloading, Seeding, Completed, Running, Stopped, Active, Inactive,
            Stalled, StalledUploading, StalledDownloading, Checking, Moving, Errored
        };

        explicit TransferListProxy(QObject *parent = nullptr);
        void setSourceModel(QAbstractItemModel *sourceModel) override;
        void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;
        void setStatus(Status status);
        void setCategory(std::optional<QString> category);
        void setTag(std::optional<QString> tag);
        void setTrackerTorrentIDs(std::optional<QSet<QString>> ids);
        static bool matchesStatus(const QJsonObject &torrent, Status status);

    protected:
        bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
        bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

    private:
        int compare(const QModelIndex &left, const QModelIndex &right) const;

        QCollator m_collator;
        QMetaObject::Connection m_sourceDataChangedConnection;
        int m_lastSortColumn = -1;
        int m_subSortColumn;
        Qt::SortOrder m_lastSortOrder = Qt::AscendingOrder;
        Qt::SortOrder m_subSortOrder = Qt::AscendingOrder;
        Status m_status = Status::All;
        std::optional<QString> m_category;
        std::optional<QString> m_tag;
        std::optional<QSet<QString>> m_trackerTorrentIDs;
    };
}
