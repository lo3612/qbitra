// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>
#include <QStringList>

class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace Remote
{
    class Connection;

    class TorrentExportDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(TorrentExportDialog)

    public:
        explicit TorrentExportDialog(Connection *connection, const QString &torrentID, QWidget *parent = nullptr);
        explicit TorrentExportDialog(Connection *connection, const QStringList &torrentIDs, QWidget *parent = nullptr);
        static bool isSupported(const Connection *connection);

    public slots:
        void reject() override;

    private:
        void chooseDestination();
        void exportTorrent();
        void requestMetadata();
        void saveMetadata(const QByteArray &bytes);
        void finishItem(const QString &error);
        void finishBatch(const QString &message = {});
        void updateControls();

        Connection *m_connection;
        QStringList m_torrentIDs;
        QString m_destination;
        QStringList m_failures;
        QLineEdit *m_path;
        QPushButton *m_browse;
        QLabel *m_status;
        QPlainTextEdit *m_failureDetails = nullptr;
        QDialogButtonBox *m_buttons;
        quint64 m_requestID = 0;
        qsizetype m_completed = 0;
        bool m_batchFinished = false;
    };
}
