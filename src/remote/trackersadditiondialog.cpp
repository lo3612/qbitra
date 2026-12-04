// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Uses the official TrackersAdditionDialog form without modifying it.

#include "trackersadditiondialog.h"

#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>

#include "ui_trackersadditiondialog.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

Remote::TrackersAdditionDialog::TrackersAdditionDialog(QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::TrackersAdditionDialog>()}
{
    m_ui->setupUi(this);
    // The official dialog downloads a µTorrent-compatible list first. A remote client has no
    // reason to fetch it locally, so the row stays visible and disabled with an explanation.
    const QString listNote = tr("Downloading a tracker list is not available in the remote client. "
        "Paste the trackers above instead.");
    m_ui->label_2->setEnabled(false);
    m_ui->lineEditListURL->setEnabled(false);
    m_ui->lineEditListURL->setToolTip(listNote);
    m_ui->downloadButton->setEnabled(false);
    m_ui->downloadButton->setToolTip(listNote);
    setThemedIcon(m_ui->downloadButton, u"download"_s);
    m_ui->downloadButton->setIconSize({16, 16});
    m_ui->textEditTrackersList->setToolTip(tr("One tracker URL per line. Leave a blank line to start a new tier."));
    connect(m_ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    m_ui->textEditTrackersList->setFocus();
}

Remote::TrackersAdditionDialog::~TrackersAdditionDialog() = default;

QString Remote::TrackersAdditionDialog::trackersText() const
{
    return m_ui->textEditTrackersList->toPlainText();
}
