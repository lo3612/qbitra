// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>

#include <QDialog>
#include <QTimer>

class QJsonObject;
class QJsonValue;
class QLabel;
class QLineEdit;
class QPushButton;
class QShowEvent;
class QSpinBox;
class QTreeWidget;

namespace Ui
{
    class TorrentCreatorDialog;
}

namespace Remote
{
    class Connection;

    // Manages torrent creation tasks on the connected server.
    class TorrentCreatorDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(TorrentCreatorDialog)

    public:
        explicit TorrentCreatorDialog(Connection *connection, QWidget *parent = nullptr);
        ~TorrentCreatorDialog() override;

    public slots:
        void reject() override;

    protected:
        void showEvent(QShowEvent *event) override;

    private:
        void createTorrent();
        void readStatus();
        bool displayTasks(const QJsonValue &value);
        QJsonObject selectedTask() const;
        void updateSelectedTask();
        void saveTorrent();
        void removeTask();
        void resetLocalState();
        void updateControls();

        std::unique_ptr<Ui::TorrentCreatorDialog> m_ui;
        Connection *m_connection;
        QLineEdit *m_path;
        QLabel *m_status;
        QLabel *m_taskError;
        QTreeWidget *m_tasks;
        QPushButton *m_create;
        QPushButton *m_save;
        QPushButton *m_refresh;
        QPushButton *m_remove;
        QSpinBox *m_padding;
        quint64 m_buildInfoID = 0;
        int m_libtorrentMajor = 0;
        QTimer m_timer;
        QString m_taskToSelect;
        QString m_taskBeingRemoved;
        QString m_outputPath;
        quint64 m_createID = 0;
        quint64 m_statusID = 0;
        quint64 m_downloadID = 0;
        quint64 m_removeID = 0;
        quint64 m_session = 0;
    };
}
