// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QTextBrowser;
class QTreeWidget;

namespace Remote
{
    class WebAPISupportWidget final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(WebAPISupportWidget)

    public:
        explicit WebAPISupportWidget(QWidget *parent = nullptr);

    private:
        void populateTable();
        void filterRows();
        void updateDetails();

        QLineEdit *m_filter;
        QLabel *m_count;
        QTreeWidget *m_table;
        QTextBrowser *m_details;
    };
}
