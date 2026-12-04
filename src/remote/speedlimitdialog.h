// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <array>
#include <memory>

#include <QDialog>

class QSpinBox;

namespace Ui
{
    class SpeedLimitDialog;
}

namespace Remote
{
    class Connection;

    class SpeedLimitDialog final : public QDialog
    {
        Q_OBJECT

    public:
        explicit SpeedLimitDialog(Connection *connection, QWidget *parent = nullptr);
        ~SpeedLimitDialog() override;
        void accept() override;

    private:
        void setEditable(bool editable);
        std::unique_ptr<Ui::SpeedLimitDialog> m_ui;
        Connection *m_connection;
        std::array<QSpinBox *, 4> m_controls;
        std::array<int, 4> m_initial {};
        quint64 m_readID = 0;
        quint64 m_writeID = 0;
        bool m_loaded = false;
    };
}
