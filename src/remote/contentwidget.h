// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QMap>
#include <utility>
#include <QTreeView>

#include "gui/filterpatternformat.h"

class QDialog;
class QProgressBar;
class QLabel;
class QPushButton;
class QSettings;
class QSortFilterProxyModel;

namespace Remote
{
    class Connection;
    class ContentModel;

    class ContentWidget final : public QTreeView
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ContentWidget)

    public:
        explicit ContentWidget(QWidget *parent = nullptr);
        void bindConnection(Connection *connection);
        void setTorrentID(const QString &id);
        bool applySnapshot(const QJsonArray &files);
        void refreshFormattedValues();
        void setFilterPattern(const QString &pattern, FilterPatternFormat format);
        void checkAll();
        void checkNone();
        bool canWrite() const;
        bool hasFileDownloads() const;
        void saveSettings(QSettings &settings) const;
        void restoreSettings(const QSettings &settings);

    public slots:
        void renameSelected();
        void batchRenameSelected();
        void prioritizeByShownOrder();

    signals:
        void errorOccurred(const QString &message);
        void refreshRequested();
        void writeAvailabilityChanged(bool writable);

    protected:
        void keyPressEvent(QKeyEvent *event) override;
        void wheelEvent(QWheelEvent *event) override;

    private:
        void updateWritable();
        void setPriority(const QList<int> &indexes, int priority);
        void sendNextPriority();
        void sendNextRename();
        void stopCommands();
        bool canRenameIndex(const QModelIndex &index) const;
        void renameIndex(const QModelIndex &index);
        bool canDownloadFile(const QModelIndex &index) const;
        void downloadFile(const QModelIndex &index);
        void downloadFiles(const QList<int> &indexes);
        void startNextDownload();
        void pauseFileDownload();
        void closeFileDownload();
        void cancelFileDownload();
        QList<int> visibleRootFileIndexes() const;
        QList<int> selectedFileIndexes() const;
        void showContextMenu(const QPoint &point);
        void showHeaderMenu();

        Connection *m_connection = nullptr;
        ContentModel *m_model;
        QSortFilterProxyModel *m_proxy;
        QString m_torrentID;
        QList<std::pair<QString, int>> m_queuedPriorities;
        struct RenameCommand { int index; QString oldPath; QString newPath; };
        QList<RenameCommand> m_queuedRenames;
        quint64 m_commandID = 0;
        quint64 m_contextGeneration = 0;
        quint64 m_fileDownloadRequestID = 0;
        QDialog *m_fileDownloadProgress = nullptr;
        QLabel *m_downloadLabel = nullptr;
        QProgressBar *m_downloadBar = nullptr;
        QPushButton *m_resumeDownload = nullptr;
        struct Download { QString torrent; int index; QString path; };
        QList<Download> m_downloadQueue;
        int m_downloadTotal = 0;
        QMap<int, QString> m_renamedPaths;
        bool m_renamePending = false;
        bool m_verifyRename = false;
        bool m_renameDialogOpen = false;
        bool m_snapshotReady = false;
    };
}
