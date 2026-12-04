// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Uses the unchanged official TorrentCreatorDialog form.
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "torrentcreatordialog.h"

#include <limits>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QHash>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTextEdit>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "ui_torrentcreatordialog.h"

#include "branding.h"
#include "connection.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString encodedURLs(const QString &text, const bool keepEmpty)
    {
        QStringList result;
        for (const QString &line : text.split(u'\n'))
        {
            const QString value = line.trimmed();
            if (keepEmpty || !value.isEmpty())
                result << QString::fromLatin1(QUrl::toPercentEncoding(value));
        }
        return result.join(u'|');
    }

    QJsonObject taskForItem(const QTreeWidgetItem *item)
    {
        return item ? item->data(0, Qt::UserRole).toJsonObject() : QJsonObject {};
    }

    bool isActiveTask(const QString &status)
    {
        return (status == u"Queued") || (status == u"Running");
    }
}

Remote::TorrentCreatorDialog::TorrentCreatorDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::TorrentCreatorDialog>()}
    , m_connection {connection}
    , m_status {new QLabel(this)}
    , m_taskError {new QLabel(this)}
    , m_tasks {new QTreeWidget(this)}
{
    m_ui->setupUi(this);
    m_path = m_ui->textInputPath->findChild<QLineEdit *>(u"remotePathValue"_s, Qt::FindDirectChildrenOnly);
    m_ui->textInputPath->bindConnection(connection);
    setObjectName(u"remoteTorrentCreatorDialog"_s);
    setWindowIcon(applicationIcon());
    setAcceptDrops(false);
    m_ui->groupBox->setTitle(tr("Select a file or folder on the remote server"));
    m_ui->label->setText(tr("Server path:"));
    m_path->setObjectName(u"remoteCreatorSourcePath"_s);
    m_path->setPlaceholderText(tr("Absolute path on the server"));
    m_ui->label_2->setText(tr("The source path belongs to the server."));
    m_ui->label_2->setEnabled(true);
    m_ui->addFileButton->hide();
    m_ui->addFolderButton->hide();
    m_ui->buttonCalcTotalPieces->hide();
    m_ui->labelTotalPieces->hide();
    m_ui->comboTorrentFormat->clear();
    m_ui->comboTorrentFormat->addItem(tr("Server default"));
    m_ui->comboTorrentFormat->setEnabled(false);
    m_ui->checkIgnoreDotfiles->hide();
    m_ui->checkOptimizeAlignment->hide();
    m_ui->checkStartSeeding->setChecked(false);
    m_ui->checkStartSeeding->setEnabled(true);
    m_padding = m_ui->spinPaddedFileSizeLimit;
    m_padding->setObjectName(u"creatorPaddedFileSizeLimit"_s);
    m_padding->setRange(-1, (std::numeric_limits<int>::max)());
    m_padding->setValue(-1);
    m_padding->setSpecialValueText(tr("No limit"));
    m_padding->setSuffix(tr(" bytes"));
    m_ui->checkIgnoreShareLimits->hide();
    m_ui->comboPieceSize->addItem(tr("Automatic"), 0);
    for (int exponent = 14; exponent <= 24; ++exponent)
    {
        const int bytes = 1 << exponent;
        m_ui->comboPieceSize->addItem((bytes < 1048576)
            ? tr("%1 KiB").arg(bytes / 1024) : tr("%1 MiB").arg(bytes / 1048576), bytes);
    }
    m_status->setObjectName(u"remoteCreatorStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_status->setText(tr("Creation runs on the remote server. Closing this window leaves a running server task active."));
    m_ui->verticalLayout->insertWidget(1, m_status);
    auto *tasksLabel = new QLabel(tr("Server creation &tasks:"), this);
    tasksLabel->setBuddy(m_tasks);
    m_tasks->setObjectName(u"remoteCreatorTasks"_s);
    m_tasks->setHeaderLabels({tr("Source path"), tr("Status")});
    m_tasks->setRootIsDecorated(false);
    m_tasks->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tasks->setUniformRowHeights(true);
    m_tasks->setMaximumHeight(150);
    m_tasks->header()->setStretchLastSection(false);
    m_tasks->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tasks->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_taskError->setTextFormat(Qt::PlainText);
    m_taskError->setWordWrap(true);
    m_taskError->hide();
    m_ui->verticalLayout->insertWidget(0, tasksLabel);
    m_ui->verticalLayout->insertWidget(1, m_tasks);
    m_ui->verticalLayout->insertWidget(2, m_taskError);
    m_create = m_ui->buttonBox->button(QDialogButtonBox::Ok);
    m_create->setText(tr("Create torrent"));
    m_ui->buttonBox->button(QDialogButtonBox::Cancel)->setText(tr("Close"));
    m_save = m_ui->buttonBox->addButton(tr("Save torrent…"), QDialogButtonBox::ActionRole);
    m_save->setObjectName(u"remoteCreatorSave"_s);
    m_refresh = m_ui->buttonBox->addButton(tr("Refresh status"), QDialogButtonBox::ActionRole);
    m_refresh->setObjectName(u"remoteCreatorRefresh"_s);
    m_remove = m_ui->buttonBox->addButton(tr("Remove task record"), QDialogButtonBox::DestructiveRole);
    m_remove->setObjectName(u"remoteCreatorRemove"_s);
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_create, &QPushButton::clicked, this, &TorrentCreatorDialog::createTorrent);
    connect(m_save, &QPushButton::clicked, this, &TorrentCreatorDialog::saveTorrent);
    connect(m_refresh, &QPushButton::clicked, this, [this]
    {
        m_status->clear();
        readStatus();
    });
    connect(m_remove, &QPushButton::clicked, this, &TorrentCreatorDialog::removeTask);
    connect(m_tasks, &QTreeWidget::currentItemChanged, this, [this]
    {
        updateSelectedTask();
        updateControls();
    });
    connect(m_path, &QLineEdit::textChanged, this, &TorrentCreatorDialog::updateControls);
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &TorrentCreatorDialog::readStatus);
    connect(m_connection, &Connection::sessionReset, this, [this]
    {
        reject();
    });
    connect(m_connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            resetLocalState();
        else if (isVisible())
        {
            m_status->clear();
            readStatus();
        }
        updateControls();
    });
    connect(m_connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (m_buildInfoID && id == m_buildInfoID)
        {
            m_buildInfoID = 0;
            m_libtorrentMajor = QVersionNumber::fromString(value.toObject().value(u"libtorrent"_s).toString()).majorVersion();
            m_ui->comboTorrentFormat->clear();
            m_ui->comboTorrentFormat->addItem(tr("Server default"));
            if (m_libtorrentMajor == 2)
            {
                m_ui->comboTorrentFormat->addItem(tr("V1"), u"v1"_s);
                m_ui->comboTorrentFormat->addItem(tr("V2"), u"v2"_s);
                m_ui->comboTorrentFormat->addItem(tr("Hybrid"), u"hybrid"_s);
            }
            m_ui->comboTorrentFormat->setEnabled(m_libtorrentMajor == 2);
            m_ui->checkOptimizeAlignment->setVisible(m_libtorrentMajor == 1);
            m_ui->checkOptimizeAlignment->setChecked(true);
        }
        else if (id == m_createID)
        {
            m_createID = 0;
            const QJsonValue task = value.toObject().value(u"taskID"_s);
            if (!value.isObject() || !task.isString() || task.toString().isEmpty())
                m_status->setText(tr("The server did not return a valid task ID. The creation request was not retried."));
            else
            {
                m_taskToSelect = task.toString();
                m_status->setText(tr("The server accepted creation task %1.").arg(m_taskToSelect));
            }
            readStatus();
        }
        else if (id == m_statusID)
        {
            m_statusID = 0;
            if (!displayTasks(value))
            {
                m_timer.stop();
                m_status->setText(tr("The server returned an invalid creation status. Use Refresh status to read it again."));
            }
        }
        updateControls();
    });
    connect(m_connection, &Connection::binaryResourceReceived, this, [this](const quint64 id, const QByteArray &data)
    {
        if (id != m_downloadID) return;
        m_downloadID = 0;
        QSaveFile file(m_outputPath);
        if (!file.open(QIODevice::WriteOnly) || (file.write(data) != data.size()) || !file.commit())
            m_status->setText(tr("Cannot save the torrent file: %1").arg(file.errorString()));
        else
            m_status->setText(tr("Saved the torrent file to %1.").arg(m_outputPath));
        m_outputPath.clear();
        updateControls();
    });
    connect(m_connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (id == m_buildInfoID)
        {
            m_buildInfoID = 0;
        }
        else if (id == m_createID)
        {
            m_createID = 0;
        }
        else if (id == m_statusID)
        {
            m_statusID = 0;
            m_timer.stop();
        }
        else if (id == m_downloadID)
        {
            m_downloadID = 0;
            m_outputPath.clear();
        }
        else
        {
            return;
        }
        m_status->setText(message);
        updateControls();
    });
    connect(m_connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (id != m_removeID) return;
        m_removeID = 0;
        for (int index = 0; index < m_tasks->topLevelItemCount(); ++index)
        {
            QTreeWidgetItem *item = m_tasks->topLevelItem(index);
            if (taskForItem(item).value(u"taskID"_s).toString() == m_taskBeingRemoved)
            {
                delete item;
                break;
            }
        }
        m_taskBeingRemoved.clear();
        m_status->setText(tr("The server task record was removed."));
        updateSelectedTask();
        readStatus();
    });
    connect(m_connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (id != m_removeID) return;
        m_removeID = 0;
        m_taskBeingRemoved.clear();
        m_status->setText(message);
        readStatus();
    });
    if (connection->state() == Connection::State::Connected && connection->profile() && connection->profile()->endpoint(Operation::BuildInfo))
        m_buildInfoID = connection->readResource(Operation::BuildInfo);
    m_ui->checkIgnoreDotfiles->setVisible(connection->profile() && connection->profile()->apiVersion() >= QVersionNumber(2, 16, 0));
    m_ui->checkIgnoreDotfiles->setChecked(true);
    updateControls();
}

Remote::TorrentCreatorDialog::~TorrentCreatorDialog() = default;

void Remote::TorrentCreatorDialog::reject()
{
    resetLocalState();
    QDialog::reject();
}

void Remote::TorrentCreatorDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    readStatus();
}

void Remote::TorrentCreatorDialog::createTorrent()
{
    if (!m_create->isEnabled()) return;
    QMap<QString, QString> parameters {{u"sourcePath"_s, m_path->text().trimmed()},
        {u"startSeeding"_s, m_ui->checkStartSeeding->isChecked() ? u"true"_s : u"false"_s},
        {u"private"_s, m_ui->checkPrivate->isChecked() ? u"true"_s : u"false"_s},
        {u"pieceSize"_s, QString::number(m_ui->comboPieceSize->currentData().toInt())}};
    if (!m_ui->checkIgnoreDotfiles->isHidden()) parameters.insert(u"ignoreDotfiles"_s, m_ui->checkIgnoreDotfiles->isChecked() ? u"true"_s : u"false"_s);
    if (m_libtorrentMajor == 2 && m_ui->comboTorrentFormat->currentData().isValid())
        parameters.insert(u"format"_s, m_ui->comboTorrentFormat->currentData().toString());
    if (m_libtorrentMajor == 1)
    {
        parameters.insert(u"optimizeAlignment"_s, m_ui->checkOptimizeAlignment->isChecked() ? u"true"_s : u"false"_s);
        parameters.insert(u"paddedFileSizeLimit"_s, QString::number(m_padding->value()));
    }
    if (!m_ui->txtComment->toPlainText().isEmpty())
        parameters.insert(u"comment"_s, m_ui->txtComment->toPlainText());
    if (!m_ui->lineEditSource->text().isEmpty())
        parameters.insert(u"source"_s, m_ui->lineEditSource->text());
    if (!m_ui->trackersList->toPlainText().trimmed().isEmpty())
        parameters.insert(u"trackers"_s, encodedURLs(m_ui->trackersList->toPlainText(), true));
    if (!m_ui->URLSeedsList->toPlainText().trimmed().isEmpty())
        parameters.insert(u"urlSeeds"_s, encodedURLs(m_ui->URLSeedsList->toPlainText(), false));
    m_status->setText(tr("Submitting a creation task to the remote server…"));
    m_statusID = 0;
    m_createID = m_connection->postResource(Operation::CreatorAddTask, parameters);
    updateControls();
}

void Remote::TorrentCreatorDialog::readStatus()
{
    const auto &profile = m_connection->profile();
    if ((m_connection->state() == Connection::State::Connected) && profile && profile->supports(Feature::TorrentCreator)
        && !m_statusID && !m_createID && !m_removeID)
    {
        m_statusID = m_connection->readResource(Operation::CreatorStatus, {});
    }
    updateControls();
}

bool Remote::TorrentCreatorDialog::displayTasks(const QJsonValue &value)
{
    if (!value.isArray())
        return false;

    const QJsonArray tasks = value.toArray();
    QSet<QString> ids;
    bool hasActiveTask = false;
    for (const QJsonValue &entry : tasks)
    {
        const QJsonObject task = entry.toObject();
        const QString id = task.value(u"taskID"_s).toString();
        const QString status = task.value(u"status"_s).toString();
        const bool active = isActiveTask(status);
        const int progress = task.value(u"progress"_s).toInt(-1);
        if (id.isEmpty() || ids.contains(id) || (!active && (status != u"Finished") && (status != u"Failed"))
            || ((status == u"Running") && ((progress < 0) || (progress > 100))))
            return false;

        ids.insert(id);
        hasActiveTask |= active;
    }

    const QSignalBlocker blocker(m_tasks);
    const QString selectedID = selectedTask().value(u"taskID"_s).toString();
    QHash<QString, QTreeWidgetItem *> items;
    for (int index = m_tasks->topLevelItemCount() - 1; index >= 0; --index)
    {
        QTreeWidgetItem *item = m_tasks->topLevelItem(index);
        const QString id = taskForItem(item).value(u"taskID"_s).toString();
        if (ids.contains(id))
            items.insert(id, item);
        else
            delete item;
    }

    for (const QJsonValue &entry : tasks)
    {
        const QJsonObject task = entry.toObject();
        const QString id = task.value(u"taskID"_s).toString();
        QTreeWidgetItem *item = items.value(id);
        if (!item)
        {
            item = new QTreeWidgetItem(m_tasks);
            items.insert(id, item);
        }
        const QString sourcePath = task.value(u"sourcePath"_s).toString();
        item->setText(0, sourcePath.isEmpty() ? id : sourcePath);
        item->setToolTip(0, sourcePath.isEmpty() ? id.toHtmlEscaped()
            : u"<qt>%1<br>%2</qt>"_s.arg(sourcePath.toHtmlEscaped(), id.toHtmlEscaped()));
        item->setData(0, Qt::UserRole, task);

        const QString status = task.value(u"status"_s).toString();
        if (status == u"Queued")
            item->setText(1, tr("Queued"));
        else if (status == u"Running")
            item->setText(1, tr("Running (%1%)").arg(task.value(u"progress"_s).toInt()));
        else if (status == u"Finished")
            item->setText(1, tr("Finished"));
        else
            item->setText(1, tr("Failed"));
    }

    QTreeWidgetItem *selection = items.value(m_taskToSelect, items.value(selectedID, m_tasks->topLevelItem(0)));
    m_taskToSelect.clear();
    if (selection != m_tasks->currentItem())
        m_tasks->setCurrentItem(selection);
    updateSelectedTask();

    if (hasActiveTask)
        m_timer.start();
    else
        m_timer.stop();
    return true;
}

QJsonObject Remote::TorrentCreatorDialog::selectedTask() const
{
    return taskForItem(m_tasks->currentItem());
}

void Remote::TorrentCreatorDialog::updateSelectedTask()
{
    const QJsonObject task = selectedTask();
    const QString status = task.value(u"status"_s).toString();
    const int progress = (status == u"Running") ? task.value(u"progress"_s).toInt() : 0;
    m_ui->progressBar->setValue((status == u"Finished") ? 100 : progress);
    const QString error = task.value(u"errorMessage"_s).toString();
    m_taskError->setText(tr("The server could not create the torrent: %1").arg(error));
    m_taskError->setVisible((status == u"Failed") && !error.isEmpty());
}

void Remote::TorrentCreatorDialog::saveTorrent()
{
    if (!m_save->isEnabled()) return;
    const quint64 session = m_session;
    const QString taskID = selectedTask().value(u"taskID"_s).toString();
    const QString output = QFileDialog::getSaveFileName(this, tr("Save created torrent"), u"created.torrent"_s, tr("Torrent files (*.torrent)"));
    if (output.isEmpty() || (session != m_session) || (taskID != selectedTask().value(u"taskID"_s).toString()) || !m_save->isEnabled())
        return;

    m_outputPath = output;
    m_status->setText(tr("Downloading the created torrent file…"));
    m_downloadID = m_connection->readBinaryResource(Operation::CreatorTorrentFile, {{u"taskID"_s, taskID}});
    updateControls();
}

void Remote::TorrentCreatorDialog::removeTask()
{
    if (!m_remove->isEnabled()) return;

    const QJsonObject task = selectedTask();
    const QString taskID = task.value(u"taskID"_s).toString();
    if (isActiveTask(task.value(u"status"_s).toString()))
    {
        const quint64 session = m_session;
        const auto answer = QMessageBox::question(this, tr("Cancel creation task"),
            tr("Cancel this creation task and remove its record from the server?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        const QJsonObject currentTask = selectedTask();
        if ((answer != QMessageBox::Yes) || (session != m_session) || !m_remove->isEnabled()
            || (taskID != currentTask.value(u"taskID"_s).toString()) || !isActiveTask(currentTask.value(u"status"_s).toString()))
            return;
    }

    m_statusID = 0;
    m_taskBeingRemoved = taskID;
    m_removeID = m_connection->submit(Operation::CreatorDeleteTask, {{u"taskID"_s, taskID}});
    updateControls();
}

void Remote::TorrentCreatorDialog::resetLocalState()
{
    ++m_session;
    m_timer.stop();
    m_createID = m_statusID = m_downloadID = m_removeID = 0;
    m_buildInfoID = 0;
    m_taskToSelect.clear();
    m_taskBeingRemoved.clear();
    m_outputPath.clear();
    m_tasks->clear();
    updateSelectedTask();
}

void Remote::TorrentCreatorDialog::updateControls()
{
    const auto &profile = m_connection->profile();
    const bool supported = (m_connection->state() == Connection::State::Connected) && profile && profile->supports(Feature::TorrentCreator);
    const QJsonObject task = selectedTask();
    const QString status = task.value(u"status"_s).toString();
    const bool busy = m_createID || m_downloadID || m_removeID;
    const bool editable = supported && !busy;
    m_ui->scrollArea->setEnabled(editable);
    m_tasks->setEnabled(supported);
    m_create->setEnabled(editable && !m_path->text().trimmed().isEmpty());
    m_save->setEnabled(supported && (status == u"Finished") && !busy);
    m_refresh->setEnabled(supported && !m_createID && !m_removeID);
    m_remove->setEnabled(supported && !task.isEmpty() && !busy);
    m_remove->setText(isActiveTask(status) ? tr("Cancel task…") : tr("Remove task record"));
    if (!supported) m_status->setText(tr("Connect to a server with WebAPI torrent creation support."));
}
