// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612

#pragma once

#include <QDialog>
#include <QJsonArray>
#include <QList>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace Remote
{
    class Connection;

    class ServerCookiesDialog final : public QDialog
    {
        Q_OBJECT

    public:
        explicit ServerCookiesDialog(Connection *connection, QWidget *parent = nullptr);

    private:
        void load();
        void editCookie(int row);
        void rebuild(int selectedRow = 0);
        void updateControls();
        void accept() override;

        Connection *const m_connection;
        QTreeWidget *m_tree;
        QLabel *m_status;
        QPushButton *m_add;
        QPushButton *m_edit;
        QPushButton *m_remove;
        QPushButton *m_reload;
        QPushButton *m_save;
        QJsonArray m_original;
        QJsonArray m_cookies;
        QList<bool> m_writableValues;
        quint64 m_loadRequest = 0;
        quint64 m_saveRequest = 0;
        bool m_loaded = false;
        bool m_originalValuesWritable = true;
    };
}
