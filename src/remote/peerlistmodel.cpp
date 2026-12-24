// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "peerlistmodel.h"

#include <array>

#include <QCoreApplication>
#include <QFile>
#include <QIcon>
#include <QJsonArray>
#include <QLocale>

#include "transferlistmodel.h"
#include "localization.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    const std::array<const char *, PeerListColumnDefinitions::COL_COUNT> fields {
        "country", "ip", "port", "connection", "flags", "client", "peer_id_client", "progress",
        "dl_speed", "up_speed", "downloaded", "uploaded", "relevance", "files", "contribution", "ip"
    };

    bool numericColumn(const int column)
    {
        return (column == PeerListColumnDefinitions::PORT)
            || ((column >= PeerListColumnDefinitions::PROGRESS) && (column <= PeerListColumnDefinitions::RELEVANCE))
            || (column == PeerListColumnDefinitions::CONTRIBUTION);
    }
}

Remote::PeerListModel::PeerListModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int Remote::PeerListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int Remote::PeerListModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : COL_COUNT;
}

QVariant Remote::PeerListModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    if ((orientation != Qt::Horizontal) || (section < 0) || (section >= COL_COUNT))
        return {};
    if (role == Qt::TextAlignmentRole && numericColumn(section))
        return int(Qt::AlignRight | Qt::AlignVCenter);
    if (role != Qt::DisplayRole)
        return {};
    const std::array<const char *, COL_COUNT> names {
        "Country/Region", "IP/Address", "Port", "Connection", "Flags", "Client", "Peer ID Client",
        "Progress", "Down Speed", "Up Speed", "Downloaded", "Uploaded", "Relevance", "Files", "Contribution", ""
    };
    return QCoreApplication::translate("PeerListWidget", names.at(section));
}

QVariant Remote::PeerListModel::data(const QModelIndex &index, const int role) const
{
    if (!index.isValid() || (index.row() < 0) || (index.row() >= m_rows.size()) || (index.column() >= COL_COUNT))
        return {};
    const QString &id = m_rows.at(index.row());
    const QJsonObject peer = m_peers.value(id);
    const int column = index.column();
    const QJsonValue value = peer.value(QLatin1StringView(fields.at(column)));
    const QString ip = peer.value(u"ip"_s).toString();
    const QString i2p = peer.value(u"i2p_dest"_s).toString();
    if (role == EndpointRole)
    {
        if (!i2p.isEmpty()) return i2p;
        const QJsonValue port = peer.value(u"port"_s);
        if (ip.isEmpty() || !port.isDouble() || (port.toDouble() != port.toInt()) || (port.toInt() <= 0) || (port.toInt() > 65535))
            return {};
        return ip.contains(u':') ? u"[%1]:%2"_s.arg(ip).arg(port.toInt()) : u"%1:%2"_s.arg(ip).arg(port.toInt());
    }
    if (role == Qt::TextAlignmentRole)
        return numericColumn(column) ? QVariant(int(Qt::AlignRight | Qt::AlignVCenter)) : QVariant();
    if ((role == Qt::DecorationRole) && (column == COUNTRY))
    {
        const QString code = peer.value(u"country_code"_s).toString().toLower();
        const QString path = u":/icons/flags/%1.svg"_s.arg(code);
        if (m_showFlags && QFile::exists(path)) return QIcon(path);
        return {};
    }
    if (role == Qt::ToolTipRole)
    {
        if (column == FLAGS) return peer.value(u"flags_desc"_s).toString();
        if (column == IP) return ip.isEmpty() ? i2p : ip;
        if (column == COUNTRY) return peer.value(u"country"_s).toString();
        if (column == DOWNLOADING_PIECE) return peer.value(u"files"_s).toString();
        if (column == CLIENT) return value.toString();
        return {};
    }
    QString address = peer.value(u"host_name"_s).toString();
    if (address.isEmpty()) address = ip.isEmpty() ? i2p : ip;
    if (role == SortRole)
    {
        if (column == IP) return address;
        return value.toVariant();
    }
    if (role != Qt::DisplayRole)
        return {};
    if (column == IP) return address.isEmpty() ? tr("N/A") : address;
    if (column == COUNTRY) return value.toString().isEmpty() ? tr("N/A") : value.toString();
    if (numericColumn(column))
    {
        if (!value.isDouble() || (value.toDouble() < 0)) return tr("N/A");
        if (column == PORT) return QString::number(value.toInt());
        if ((column == PROGRESS) || (column == RELEVANCE) || (column == CONTRIBUTION))
            return QString(Remote::numberDateLocale().toString(value.toDouble() * 100, 'f', 1) + u'%');
        return TransferListModel::friendlyUnit(value.toDouble(), (column == DOWN_SPEED) || (column == UP_SPEED));
    }
    if (value.isString())
    {
        QString text = value.toString();
        if (column == DOWNLOADING_PIECE) text.replace(u'\n', u';');
        return text;
    }
    return tr("N/A");
}

bool Remote::PeerListModel::apply(const QJsonObject &response)
{
    const QJsonValue rid = response.value(u"rid"_s);
    const int responseID = rid.toInt(-1);
    if (!rid.isDouble() || (responseID < 0) || (rid.toDouble() != responseID)) return false;
    const QJsonValue full = response.value(u"full_update"_s);
    const bool fullUpdate = full.toBool();
    if ((!full.isUndefined() && !full.isBool()) || (!m_hasFullUpdate && !fullUpdate)) return false;
    const QJsonValue peers = response.value(u"peers"_s);
    const QJsonValue removed = response.value(u"peers_removed"_s);
    const QJsonValue flags = response.value(u"show_flags"_s);
    if ((!peers.isUndefined() && !peers.isObject()) || (!removed.isUndefined() && !removed.isArray())
        || (!flags.isUndefined() && !flags.isBool())) return false;
    const QJsonObject incoming = peers.toObject();
    for (auto it = incoming.begin(); it != incoming.end(); ++it)
    {
        if (it.key().isEmpty() || !it.value().isObject()) return false;
    }
    for (const QJsonValue &id : removed.toArray())
    {
        if (!id.isString()) return false;
    }

    // Validate before touching either rows or the accepted response ID.
    QHash<QString, QJsonObject> next = fullUpdate ? QHash<QString, QJsonObject>() : m_peers;
    for (auto it = incoming.begin(); it != incoming.end(); ++it)
    {
        QJsonObject peer = next.value(it.key());
        const QJsonObject patch = it.value().toObject();
        for (auto field = patch.begin(); field != patch.end(); ++field)
            peer.insert(field.key(), field.value());
        next.insert(it.key(), peer);
    }
    for (const QJsonValue &id : removed.toArray()) next.remove(id.toString());
    for (int row = m_rows.size() - 1; row >= 0; --row)
    {
        if (next.contains(m_rows.at(row))) continue;
        beginRemoveRows({}, row, row);
        m_peers.remove(m_rows.at(row));
        m_rows.removeAt(row);
        endRemoveRows();
    }
    rebuildRowIndex();
    m_showFlags = flags.isBool() ? flags.toBool() : fullUpdate ? false : m_showFlags;
    QStringList ids = next.keys();
    ids.sort();
    for (const QString &id : ids)
    {
        if (!m_rowIndex.contains(id))
        {
            const int row = m_rows.size();
            beginInsertRows({}, row, row);
            m_rows.append(id);
            m_peers.insert(id, next.value(id));
            m_rowIndex.insert(id, row);
            endInsertRows();
        }
        else if ((m_peers.value(id) != next.value(id)) || fullUpdate || flags.isBool())
        {
            m_peers.insert(id, next.value(id));
            const int row = m_rowIndex.value(id);
            emit dataChanged(index(row, 0), index(row, COL_COUNT - 1));
        }
    }
    m_responseID = responseID; // IDs wrap at the server; do not compare their numeric order.
    m_hasFullUpdate = true;
    return true;
}

void Remote::PeerListModel::rebuildRowIndex()
{
    m_rowIndex.clear();
    for (int row = 0; row < m_rows.size(); ++row) m_rowIndex.insert(m_rows.at(row), row);
}

void Remote::PeerListModel::clear()
{
    beginResetModel();
    m_peers.clear();
    m_rows.clear();
    m_rowIndex.clear();
    m_responseID = 0;
    m_hasFullUpdate = false;
    m_showFlags = false;
    endResetModel();
}

int Remote::PeerListModel::responseID() const
{
    return m_responseID;
}

bool Remote::PeerListModel::showFlags() const
{
    return m_showFlags;
}
