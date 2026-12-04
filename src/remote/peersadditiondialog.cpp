// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Uses the official PeersAdditionDialog form without modifying it.

#include "peersadditiondialog.h"

#include <QDialogButtonBox>
#include <QMessageBox>

#include "connection.h"
#include "ui_peersadditiondialog.h"

using namespace Qt::Literals::StringLiterals;

Remote::PeersAdditionDialog::PeersAdditionDialog(QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::PeersAdditionDialog>()}
{
    m_ui->setupUi(this);
    setObjectName(u"remotePeersAdditionDialog"_s);
    connect(m_ui->buttonBox, &QDialogButtonBox::accepted, this, &PeersAdditionDialog::validateInput);
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    m_ui->textEditPeers->setFocus();
}

Remote::PeersAdditionDialog::~PeersAdditionDialog() = default;

QStringList Remote::PeersAdditionDialog::peers() const
{
    return m_peers;
}

void Remote::PeersAdditionDialog::validateInput()
{
    const QString text = m_ui->textEditPeers->toPlainText().trimmed();
    if (text.isEmpty())
    {
        QMessageBox::warning(this, tr("No peer entered"), tr("Please type at least one peer."));
        return;
    }
    QStringList peers;
    for (const QString &line : text.split(u'\n'))
    {
        const auto peer = Connection::normalizedPeerEndpoint(line);
        if (!peer)
        {
            QMessageBox::warning(this, tr("Invalid peer"), tr("The peer '%1' is invalid.").arg(line));
            return;
        }
        if (!peers.contains(*peer))
            peers.append(*peer);
    }
    m_peers = peers;
    accept();
}
