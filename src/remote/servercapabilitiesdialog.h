// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QTextBrowser;
class QTreeWidget;

namespace Remote
{
    class Connection;

    class ServerCapabilitiesDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ServerCapabilitiesDialog)

    public:
        explicit ServerCapabilitiesDialog(Connection *connection, QWidget *parent = nullptr);

    private:
        void updateAvailability();
        void filterFeatures();
        void updateDetails();

        Connection *m_connection;
        QLabel *m_server;
        QLabel *m_summary;
        QLineEdit *m_filter;
        QTreeWidget *m_table;
        QTextBrowser *m_details;
    };
}
