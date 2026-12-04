// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Uses the official TrackersAdditionDialog form without modifying it.

#pragma once

#include <memory>

#include <QDialog>

namespace Ui
{
    class TrackersAdditionDialog;
}

namespace Remote
{
    // Remote variant of the official "Add trackers" dialog.
    // It collects the tracker list only; downloading a list from a URL stays unavailable.
    class TrackersAdditionDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(TrackersAdditionDialog)

    public:
        explicit TrackersAdditionDialog(QWidget *parent = nullptr);
        ~TrackersAdditionDialog() override;

        // Tracker lines exactly as typed, so blank lines keep separating tiers.
        QString trackersText() const;

    private:
        std::unique_ptr<Ui::TrackersAdditionDialog> m_ui;
    };
}
