// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QIcon>
#include <QJsonObject>
#include <QMap>
#include <QStandardItemModel>

#include "gui/torrentcontentcolumns.h"

namespace Remote
{
    enum class ContentPriority : int
    {
        Ignored = 0,
        Normal = 1,
        High = 6,
        Maximum = 7,
        Mixed = -1
    };

    class ContentModel final : public QStandardItemModel, public TorrentContentColumns
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ContentModel)

    public:
        enum Role
        {
            UnderlyingDataRole = Qt::UserRole,
            FileIndexRole,
            PathRole,
            FolderRole
        };

        explicit ContentModel(QObject *parent = nullptr);
        bool apply(const QJsonArray &files, bool explicitIndexes);
        void refreshFormattedValues();
        void clearFiles();
        void setWritable(bool writable);
        QModelIndex indexForFile(int id) const;
        QList<int> fileIndexes(const QModelIndex &index = {}) const;
        void requestPriority(const QList<int> &indexes, int priority);
        Qt::ItemFlags flags(const QModelIndex &index) const override;
        bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;

    signals:
        void priorityRequested(const QList<int> &indexes, int priority);
        void structureUpdated();

    private:
        struct Statistics;
        void setupHeaders();
        Statistics render(QStandardItem *item);
        void renderRow(QStandardItem *name, const QJsonObject &values, bool hasIgnored);
        QMap<int, QJsonObject> m_files;
        QMap<int, QString> m_paths;
        QHash<int, QStandardItem *> m_items;
        QIcon m_folderIcon;
        QIcon m_fileIcon;
        bool m_writable = false;
    };
}
