// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Uses the official PeersAdditionDialog form without modifying it.

#pragma once

#include <memory>

#include <QDialog>
#include <QStringList>

namespace Ui
{
    class PeersAdditionDialog;
}

namespace Remote
{
    class PeersAdditionDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(PeersAdditionDialog)

    public:
        explicit PeersAdditionDialog(QWidget *parent = nullptr);
        ~PeersAdditionDialog() override;
        QStringList peers() const;

    private:
        void validateInput();
        std::unique_ptr<Ui::PeersAdditionDialog> m_ui;
        QStringList m_peers;
    };
}
