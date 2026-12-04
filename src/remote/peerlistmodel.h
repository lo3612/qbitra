// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QAbstractTableModel>
#include <QHash>
#include <QJsonObject>
#include <QStringList>

#include "gui/properties/peerlistcolumns.h"

namespace Remote
{
    class PeerListModel final : public QAbstractTableModel, public PeerListColumnDefinitions
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(PeerListModel)

    public:
        enum Role
        {
            SortRole = Qt::UserRole,
            EndpointRole
        };

        explicit PeerListModel(QObject *parent = nullptr);
        int rowCount(const QModelIndex &parent = {}) const override;
        int columnCount(const QModelIndex &parent = {}) const override;
        QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
        QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
        bool apply(const QJsonObject &response);
        void clear();
        int responseID() const;
        bool showFlags() const;

    private:
        void rebuildRowIndex();
        QHash<QString, QJsonObject> m_peers;
        QStringList m_rows;
        QHash<QString, int> m_rowIndex;
        int m_responseID = 0;
        bool m_hasFullUpdate = false;
        bool m_showFlags = false;
    };
}
