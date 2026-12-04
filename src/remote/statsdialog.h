// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>

#include <QDialog>

class QLabel;

namespace Ui
{
    class StatsDialog;
}

namespace Remote
{
    class Connection;

    class StatsDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(StatsDialog)

    public:
        explicit StatsDialog(Connection *connection, QWidget *parent = nullptr);
        ~StatsDialog() override;

    private:
        void updateValues();

        Connection *m_connection;
        std::unique_ptr<Ui::StatsDialog> m_ui;
        QLabel *m_status;
    };
}
