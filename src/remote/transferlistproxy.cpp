// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "transferlistproxy.h"

#include <utility>

#include "transferlistmodel.h"

using namespace Qt::Literals::StringLiterals;

Remote::TransferListProxy::TransferListProxy(QObject *parent)
    : QSortFilterProxyModel(parent)
    , m_subSortColumn {TransferListModel::TR_NAME}
{
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
    m_collator.setNumericMode(true);
    setSortRole(TransferListModel::UnderlyingDataRole);
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    setFilterKeyColumn(TransferListModel::TR_NAME);
}

void Remote::TransferListProxy::setSourceModel(QAbstractItemModel *sourceModel)
{
    if (sourceModel == this->sourceModel())
        return;
    disconnect(m_sourceDataChangedConnection);
    QSortFilterProxyModel::setSourceModel(sourceModel);
    if (!sourceModel)
        return;
    m_sourceDataChangedConnection = connect(sourceModel, &QAbstractItemModel::dataChanged, this,
        [this](const QModelIndex &topLeft, const QModelIndex &bottomRight, const QList<int> &roles)
        {
            const int primaryColumn = sortColumn();
            if (!dynamicSortFilter() || (primaryColumn < 0) || (m_subSortColumn < topLeft.column())
                || (m_subSortColumn > bottomRight.column())
                || ((primaryColumn >= topLeft.column()) && (primaryColumn <= bottomRight.column())))
                return;
            const bool changesTotals = roles.contains(TransferListModel::AdditionalUnderlyingDataRole)
                && ((m_subSortColumn == TransferListModel::TR_SEEDS) || (m_subSortColumn == TransferListModel::TR_PEERS));
            if (roles.isEmpty() || roles.contains(sortRole()) || changesTotals)
            {
                // Qt 6.6 tracks the primary sort column only. Re-sort secondary-only
                // changes; ordinary polling and primary changes use Qt's narrow path.
                invalidate();
            }
        });
}

void Remote::TransferListProxy::sort(const int column, const Qt::SortOrder order)
{
    if ((m_lastSortColumn != column) && (m_lastSortColumn != -1))
    {
        m_subSortColumn = m_lastSortColumn;
        m_subSortOrder = m_lastSortOrder;
    }
    m_lastSortColumn = column;
    m_lastSortOrder = order;
    QSortFilterProxyModel::sort(column, order);
}

void Remote::TransferListProxy::setStatus(const Status status)
{
    if (m_status == status)
        return;
    m_status = status;
    invalidateFilter();
}

void Remote::TransferListProxy::setCategory(std::optional<QString> category)
{
    if (m_category == category)
        return;
    m_category = std::move(category);
    invalidateFilter();
}

void Remote::TransferListProxy::setTag(std::optional<QString> tag)
{
    if (m_tag == tag)
        return;
    m_tag = std::move(tag);
    invalidateFilter();
}

bool Remote::TransferListProxy::matchesStatus(const QJsonObject &torrent, const Status status)
{
    if (status == Status::All)
        return true;
    const QString state = TransferListModel::normalizedState(torrent);
    const bool stopped = state.startsWith(u"stopped");
    switch (status)
    {
    case Status::All: return true;
    case Status::Downloading: return state.endsWith(u"DL") || (state == u"downloading");
    case Status::Seeding: return (state.endsWith(u"UP") && !stopped) || (state == u"uploading");
    case Status::Completed: return state.endsWith(u"UP") || (state == u"uploading");
    case Status::Stopped: return stopped;
    case Status::Running: return !stopped;
    case Status::Active:
    case Status::Inactive:
    {
        const bool active = (torrent.value(u"dlspeed"_s).toDouble() > 0) || (torrent.value(u"upspeed"_s).toDouble() > 0);
        return (status == Status::Active) ? active : !active;
    }
    case Status::Stalled: return (state == u"stalledDL") || (state == u"stalledUP");
    case Status::StalledUploading: return state == u"stalledUP";
    case Status::StalledDownloading: return state == u"stalledDL";
    case Status::Checking: return state.startsWith(u"checking");
    case Status::Moving: return state == u"moving";
    case Status::Errored: return (state == u"error") || (state == u"missingFiles");
    }
    return false;
}

void Remote::TransferListProxy::setTrackerTorrentIDs(std::optional<QSet<QString>> ids)
{
    if (m_trackerTorrentIDs == ids)
        return;
    m_trackerTorrentIDs = std::move(ids);
    invalidateFilter();
}

bool Remote::TransferListProxy::filterAcceptsRow(const int row, const QModelIndex &parent) const
{
    if (!QSortFilterProxyModel::filterAcceptsRow(row, parent))
        return false;
    if (m_trackerTorrentIDs && !m_trackerTorrentIDs->contains(sourceModel()->index(row, 0, parent)
            .data(TransferListModel::TorrentIDRole).toString()))
        return false;
    if ((m_status == Status::All) && !m_category && !m_tag)
        return true;
    const QJsonObject torrent = sourceModel()->index(row, 0, parent).data(TransferListModel::TorrentObjectRole).toJsonObject();
    if (!matchesStatus(torrent, m_status))
        return false;
    const QString category = torrent.value(u"category"_s).toString();
    if (m_category && (category != *m_category) && (m_category->isEmpty() || !category.startsWith(*m_category + u'/')))
        return false;
    if (m_tag)
    {
        QStringList tags = torrent.value(u"tags"_s).toString().split(u',', Qt::SkipEmptyParts);
        for (QString &tag : tags)
            tag = tag.trimmed();
        if (m_tag->isEmpty() ? !tags.isEmpty() : !tags.contains(*m_tag))
            return false;
    }
    return true;
}

int Remote::TransferListProxy::compare(const QModelIndex &left, const QModelIndex &right) const
{
    const QVariant a = left.data(sortRole());
    const QVariant b = right.data(sortRole());
    if (left.column() == TransferListModel::TR_QUEUE_POSITION)
    {
        // WebAPI uses 0 for the local engine's negative, unqueued position.
        const bool queuedA = a.isValid() && (a.toLongLong() > 0);
        const bool queuedB = b.isValid() && (b.toLongLong() > 0);
        if (queuedA != queuedB)
            return queuedA ? -1 : 1;
        if (!queuedA)
            return 0;
    }
    if (a.isValid() != b.isValid())
        return a.isValid() ? 1 : -1;
    if (a.metaType().id() == QMetaType::QString)
        return m_collator.compare(a.toString(), b.toString());
    if (a.toDouble() != b.toDouble())
        return (a.toDouble() < b.toDouble()) ? -1 : 1;
    if ((left.column() == TransferListModel::TR_SEEDS) || (left.column() == TransferListModel::TR_PEERS))
    {
        // As upstream, connected peers/seeds take precedence over tracker totals.
        const qlonglong totalA = left.data(TransferListModel::AdditionalUnderlyingDataRole).toLongLong();
        const qlonglong totalB = right.data(TransferListModel::AdditionalUnderlyingDataRole).toLongLong();
        if (totalA != totalB)
            return (totalA < totalB) ? -1 : 1;
    }
    return 0;
}

bool Remote::TransferListProxy::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    const int result = compare(left, right);
    if (result != 0)
        return result < 0;
    const int subResult = compare(left.siblingAtColumn(m_subSortColumn), right.siblingAtColumn(m_subSortColumn));
    // Qt reverses the primary comparison for descending order, including this result.
    return (m_lastSortOrder != m_subSortOrder) ? (subResult > 0) : (subResult < 0);
}
