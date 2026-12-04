// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>
#include <QString>

class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStandardItemModel;
class QTreeView;

namespace Remote
{
    class Connection;

    class RemotePathDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(RemotePathDialog)

    public:
        explicit RemotePathDialog(Connection *connection, const QString &initialPath, QWidget *parent = nullptr);
        QString selectedPath() const;
        static bool isSupported(const Connection *connection);

    private:
        void navigate(const QString &path);
        void updateControls();

        Connection *m_connection;
        QLineEdit *m_path;
        QPushButton *m_go;
        QPushButton *m_up;
        QTreeView *m_tree;
        QStandardItemModel *m_model;
        QLabel *m_status;
        QDialogButtonBox *m_buttons;
        QString m_requestedPath;
        QString m_listedPath;
        quint64 m_requestID = 0;
    };
}
