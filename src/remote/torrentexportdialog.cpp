// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "torrentexportdialog.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QVBoxLayout>

#include "connection.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString exportBaseName(QString name, const QString &torrentID)
    {
        static const QRegularExpression invalid(uR"([<>:"/\\|?*\p{Cc}])"_s);
        static const QRegularExpression trailing(u"[ .]+$"_s);
        static const QRegularExpression device(uR"(^(?:CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|(?:COM|LPT)[0-9¹²³]) *(?:\.|$))"_s,
            QRegularExpression::CaseInsensitiveOption);

        name = name.trimmed();
        name.remove(trailing);
        if (name.endsWith(u".torrent", Qt::CaseInsensitive))
            name.chop(8);
        name.replace(invalid, u"_"_s);
        name.remove(trailing);
        if (name.isEmpty())
            name = u"torrent-"_s + torrentID;
        name.replace(invalid, u"_"_s);

        // Keep room for the suffix under typical 255-byte file name limits.
        name.truncate(200);
        if (!name.isEmpty() && name.at(name.size() - 1).isHighSurrogate())
            name.chop(1);
        while (name.toUtf8().size() > 200)
            name.chop(name.at(name.size() - 1).isLowSurrogate() ? 2 : 1);
        name.remove(trailing);
        if (name.isEmpty())
            name = u"torrent"_s;
        if (device.match(name).hasMatch())
            name.prepend(u'_');
        return name;
    }

    QString saveNewTorrent(const QDir &directory, const QString &baseName, const QByteArray &bytes)
    {
        for (qsizetype suffix = 1; ; ++suffix)
        {
            const QString name = (suffix == 1) ? baseName : u"%1 (%2)"_s.arg(baseName).arg(suffix);
            QFile file(directory.filePath(name + u".torrent"_s));
            if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            {
                const QFileInfo existing(file.fileName());
                if (existing.exists() || existing.isSymLink())
                    continue;
                return file.errorString();
            }
            if ((file.write(bytes) == bytes.size()) && file.flush())
                return {};
            const QString error = file.errorString();
            if (file.remove())
                return error;
            return Remote::TorrentExportDialog::tr("%1 A partial file may remain at %2.").arg(error, file.fileName());
        }
    }
}

Remote::TorrentExportDialog::TorrentExportDialog(Connection *connection, const QString &torrentID, QWidget *parent)
    : TorrentExportDialog(connection, QStringList {torrentID}, parent)
{
}

Remote::TorrentExportDialog::TorrentExportDialog(Connection *connection, const QStringList &torrentIDs, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_torrentIDs {torrentIDs}
    , m_path {new QLineEdit(this)}
    , m_browse {new QPushButton(tr("Browse…"), this)}
    , m_status {new QLabel(this)}
    , m_buttons {new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this)}
{
    m_torrentIDs.removeAll(QString());
    m_torrentIDs.removeDuplicates();
    const bool batch = m_torrentIDs.size() > 1;
    setObjectName(u"remoteTorrentExportDialog"_s);
    setWindowTitle(batch ? tr("Export remote torrents") : tr("Export a remote torrent"));
    resize(600, 180);
    m_path->setObjectName(u"localTorrentExportPath"_s);
    m_path->setReadOnly(true);
    m_browse->setObjectName(u"localTorrentExportBrowse"_s);
    m_status->setObjectName(u"remoteTorrentExportStatus"_s);
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    auto *layout = new QVBoxLayout(this);
    auto *notice = new QLabel(batch
        ? tr("Select a folder on this computer for %1 .torrent files.").arg(m_torrentIDs.size())
        : tr("Save the server's .torrent metadata to this computer. Downloaded content stays on the server."), this);
    notice->setWordWrap(true);
    layout->addWidget(notice);
    auto *row = new QHBoxLayout;
    row->addWidget(m_path, 1);
    row->addWidget(m_browse);
    layout->addLayout(row);
    layout->addWidget(m_status);
    if (batch)
    {
        m_failureDetails = new QPlainTextEdit(this);
        m_failureDetails->setObjectName(u"remoteTorrentExportFailures"_s);
        m_failureDetails->setReadOnly(true);
        m_failureDetails->hide();
        layout->addWidget(m_failureDetails);
    }
    layout->addWidget(m_buttons);
    connect(m_browse, &QPushButton::clicked, this, &TorrentExportDialog::chooseDestination);
    connect(m_path, &QLineEdit::textChanged, this, &TorrentExportDialog::updateControls);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &TorrentExportDialog::exportTorrent);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &TorrentExportDialog::reject);
    connect(m_connection, &Connection::binaryResourceReceived, this, [this](const quint64 id, const QByteArray &bytes)
    {
        if (m_requestID && (id == m_requestID))
            saveMetadata(bytes);
    });
    connect(m_connection, &Connection::resourceFailed, this,
        [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (m_requestID && (id == m_requestID))
            finishItem(message.isEmpty() ? tr("The server could not export this torrent.") : message);
    });
    const auto disconnected = [this]
    {
        if (m_failureDetails && m_requestID)
            finishBatch(tr("The connection to the server was interrupted."));
        else if (!m_batchFinished)
            reject();
    };
    connect(m_connection, &Connection::sessionReset, this, disconnected);
    connect(m_connection, &Connection::stateChanged, this, [disconnected](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            disconnected();
    });
    updateControls();
}

bool Remote::TorrentExportDialog::isSupported(const Connection *connection)
{
    return connection && (connection->state() == Connection::State::Connected) && connection->profile()
        && connection->profile()->endpoint(Operation::ExportTorrent).has_value();
}

void Remote::TorrentExportDialog::chooseDestination()
{
    if (m_requestID || m_batchFinished || m_torrentIDs.isEmpty() || !isSupported(m_connection))
        return;
    const QString path = m_failureDetails
        ? QFileDialog::getExistingDirectory(this, tr("Choose a folder for exported torrents"), m_path->text())
        : QFileDialog::getSaveFileName(this, tr("Save exported torrent on this computer"),
            m_path->text().isEmpty() ? m_torrentIDs.first() + u".torrent"_s : m_path->text(), tr("Torrent files (*.torrent)"));
    if (!path.isEmpty() && isSupported(m_connection))
    {
        m_path->setText(path);
        updateControls();
    }
}

void Remote::TorrentExportDialog::exportTorrent()
{
    if (m_requestID || m_batchFinished || !isSupported(m_connection) || m_torrentIDs.isEmpty() || m_path->text().isEmpty())
        return;
    m_destination = m_path->text();
    if (m_failureDetails && !QDir(m_destination).exists())
    {
        m_status->setText(tr("The selected folder no longer exists. Choose another folder."));
        return;
    }
    requestMetadata();
}

void Remote::TorrentExportDialog::requestMetadata()
{
    m_status->setText(m_failureDetails
        ? tr("Exporting torrent %1 of %2…").arg(m_completed + 1).arg(m_torrentIDs.size())
        : tr("Reading torrent metadata from the remote server…"));
    m_requestID = m_connection->readBinaryResource(Operation::ExportTorrent, {{u"hash"_s, m_torrentIDs.at(m_completed)}});
    updateControls();
}

void Remote::TorrentExportDialog::saveMetadata(const QByteArray &bytes)
{
    if (m_failureDetails)
    {
        const QString &torrentID = m_torrentIDs.at(m_completed);
        const QString name = m_connection->store()->torrents().value(torrentID).value(u"name"_s).toString();
        const QString error = saveNewTorrent(QDir(m_destination), exportBaseName(name, torrentID), bytes);
        finishItem(error.isEmpty() ? QString() : tr("Cannot save the exported torrent: %1").arg(error));
        return;
    }
    QSaveFile file(m_destination);
    if (!file.open(QIODevice::WriteOnly) || (file.write(bytes) != bytes.size()) || !file.commit())
        finishItem(tr("Cannot save the exported torrent: %1").arg(file.errorString()));
    else
        finishItem({});
}

void Remote::TorrentExportDialog::finishItem(const QString &error)
{
    m_requestID = 0;
    if (!m_failureDetails)
    {
        if (error.isEmpty())
            accept();
        else
            m_status->setText(error);
        updateControls();
        return;
    }
    if (!error.isEmpty())
    {
        const QString &torrentID = m_torrentIDs.at(m_completed);
        const QString name = m_connection->store()->torrents().value(torrentID).value(u"name"_s).toString();
        m_failures.append(u"%1 (%2): %3"_s.arg(exportBaseName(name, torrentID), torrentID, error));
    }
    ++m_completed;
    if (m_completed == m_torrentIDs.size())
        finishBatch();
    else if (!isSupported(m_connection))
        finishBatch(tr("The connection to the server was interrupted."));
    else
        requestMetadata();
}

void Remote::TorrentExportDialog::finishBatch(const QString &message)
{
    m_requestID = 0;
    m_batchFinished = true;
    const QString summary = tr("Exported %1 of %2 torrent files.").arg(m_completed - m_failures.size()).arg(m_torrentIDs.size());
    m_status->setText(message.isEmpty() ? summary : summary + u' ' + message);
    m_failureDetails->setPlainText(m_failures.join(u'\n'));
    m_failureDetails->setVisible(!m_failures.isEmpty());
    m_buttons->button(QDialogButtonBox::Cancel)->setText(tr("Close"));
    updateControls();
}

void Remote::TorrentExportDialog::updateControls()
{
    const bool available = !m_requestID && !m_batchFinished && isSupported(m_connection) && !m_torrentIDs.isEmpty();
    m_browse->setEnabled(available);
    m_buttons->button(QDialogButtonBox::Save)->setEnabled(available && !m_path->text().isEmpty());
}

void Remote::TorrentExportDialog::reject()
{
    if (m_failureDetails && m_requestID)
    {
        finishBatch(tr("Export stopped."));
        return;
    }
    m_requestID = 0;
    m_destination.clear();
    QDialog::reject();
}
