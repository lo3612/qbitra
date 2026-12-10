// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-FileCopyrightText: Copyright (C) 2022-2026, 2014 Vladimir Golovnev; Ivan Sorokin (upstream).
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// View interactions adapted from TorrentContentWidget and TorrentContentFilterModel.
// Copyright (C) 2022-2026 Vladimir Golovnev; 2014 Ivan Sorokin (upstream).

#include "contentwidget.h"

#include <algorithm>
#include <array>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCollator>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QPersistentModelIndex>
#include <QProgressBar>
#include <QRegularExpression>
#include <QSet>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QWheelEvent>

#include "connection.h"
#include "contentmodel.h"
#include "gui/torrentcontentitemdelegate.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString localDownloadName(QString remotePath)
    {
        remotePath.replace(u'\\', u'/');
        QString name = remotePath.section(u'/', -1);
        static const QRegularExpression invalidCharacters(uR"([\x00-\x1F\x7F<>:"|?*])"_s);
        name.replace(invalidCharacters, u"_"_s);
        while (name.endsWith(u'.') || name.endsWith(u' '))
            name.chop(1);

        static const QRegularExpression deviceName(uR"(^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|(?:COM|LPT)[1-9¹²³])$)"_s,
            QRegularExpression::CaseInsensitiveOption);
        if (deviceName.match(name.section(u'.', 0, 0).trimmed()).hasMatch())
            name.prepend(u'_');

        return name.isEmpty() ? u"download"_s : name;
    }

    class ContentFilter final : public QSortFilterProxyModel
    {
    public:
        explicit ContentFilter(QObject *parent)
            : QSortFilterProxyModel(parent)
        {
            setFilterKeyColumn(Remote::ContentModel::COL_NAME);
            setFilterCaseSensitivity(Qt::CaseInsensitive);
            setSortRole(Remote::ContentModel::UnderlyingDataRole);
            setRecursiveFilteringEnabled(true);
            m_collator.setCaseSensitivity(Qt::CaseInsensitive);
            m_collator.setNumericMode(true);
        }

    protected:
        bool lessThan(const QModelIndex &a, const QModelIndex &b) const override
        {
            if (a.column() == Remote::ContentModel::COL_NAME)
            {
                const bool folderA = a.data(Remote::ContentModel::FolderRole).toBool();
                const bool folderB = b.data(Remote::ContentModel::FolderRole).toBool();
                if (folderA != folderB) return sortOrder() == Qt::AscendingOrder ? folderA : folderB;
                return m_collator.compare(a.data().toString(), b.data().toString()) < 0;
            }
            return QSortFilterProxyModel::lessThan(a, b);
        }

    private:
        QCollator m_collator;
    };
}

Remote::ContentWidget::ContentWidget(QWidget *parent)
    : QTreeView(parent)
    , m_model {new ContentModel(this)}
    , m_proxy {new ContentFilter(this)}
{
    setObjectName(u"remoteContentList"_s);
    m_proxy->setSourceModel(m_model);
    setModel(m_proxy);
    setItemDelegate(new TorrentContentItemDelegate(this));
    setSelectionMode(QAbstractItemView::MultiSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setExpandsOnDoubleClick(false);
    setSortingEnabled(true);
    setUniformRowHeights(true);
    setDragEnabled(false);
    setEditTriggers(QAbstractItemView::AllEditTriggers);
    header()->setSortIndicator(0, Qt::AscendingOrder);
    header()->setFirstSectionMovable(true);
    header()->setSectionsMovable(true);
    setColumnWidth(ContentModel::COL_NAME, 300);
    connect(this, &QAbstractItemView::clicked, this, qOverload<const QModelIndex &>(&QAbstractItemView::edit));
    connect(m_model, &ContentModel::priorityRequested, this, &ContentWidget::setPriority);
    connect(m_model, &ContentModel::structureUpdated, this, [this]
    {
        QModelIndex current;
        while (model()->rowCount(current) == 1)
        {
            current = model()->index(0, 0, current);
            setExpanded(current, true);
        }
    });
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, &ContentWidget::showContextMenu);
    header()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header(), &QWidget::customContextMenuRequested, this, &ContentWidget::showHeaderMenu);
}

void Remote::ContentWidget::bindConnection(Connection *connection)
{
    m_connection = connection;
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
        {
            ++m_contextGeneration;
            stopCommands();
            m_snapshotReady = false;
            pauseFileDownload();
        }
        updateWritable();
    });
    connect(connection, &Connection::sessionReset, this, [this]
    {
        ++m_contextGeneration;
        m_snapshotReady = false;
        cancelFileDownload();
        updateWritable();
    });
    connect(connection, &Connection::fileDownloadProgress, this, [this](const quint64 id, const qint64 received, const qint64 total)
    {
        if (!m_fileDownloadProgress || (id != m_fileDownloadRequestID))
            return;
        if (total <= 0)
        {
            m_downloadBar->setRange(0, 0);
            return;
        }
        m_downloadBar->setRange(0, 100);
        const double fraction = std::clamp(static_cast<double>(received) / static_cast<double>(total), 0.0, 1.0);
        m_downloadBar->setValue(static_cast<int>(fraction * 100));
    });
    connect(connection, &Connection::fileDownloadFinished, this, [this](const quint64 id)
    {
        if (m_fileDownloadRequestID && (id == m_fileDownloadRequestID))
        {
            m_fileDownloadRequestID = 0;
            if (!m_downloadQueue.isEmpty())
                m_downloadQueue.removeFirst();
            startNextDownload();
        }
    });
    connect(connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_fileDownloadRequestID || (id != m_fileDownloadRequestID))
            return;
        m_fileDownloadRequestID = 0;
        if (m_fileDownloadProgress)
        {
            m_downloadLabel->setText(message);
            m_resumeDownload->setText(tr("Resume"));
        }
        emit errorOccurred(message);
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (id != m_commandID) return;
        m_commandID = 0;
        if (m_renamePending)
        {
            m_renamePending = false;
            m_verifyRename = true;
            m_snapshotReady = false;
            updateWritable();
            emit refreshRequested();
            return;
        }
        if (!m_queuedPriorities.isEmpty()) sendNextPriority();
        else
        {
            m_snapshotReady = false; // Confirm from a new files snapshot before enabling another edit.
            updateWritable();
            emit refreshRequested();
        }
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (id != m_commandID) return;
        stopCommands();
        m_snapshotReady = false;
        updateWritable();
        emit errorOccurred(message);
        emit refreshRequested(); // Read back any earlier successful legacy requests; never replay writes.
    });
}

void Remote::ContentWidget::setTorrentID(const QString &id)
{
    if (id == m_torrentID) return;
    ++m_contextGeneration;
    stopCommands();
    m_torrentID = id;
    m_snapshotReady = false;
    m_model->clearFiles();
    updateWritable();
}

void Remote::ContentWidget::refreshFormattedValues()
{
    m_model->refreshFormattedValues();
}

bool Remote::ContentWidget::applySnapshot(const QJsonArray &files)
{
    const bool indexed = m_connection && m_connection->profile() && m_connection->profile()->supports(Feature::FileIndexes);
    m_snapshotReady = m_model->apply(files, indexed);
    if (m_verifyRename && m_snapshotReady)
    {
        for (auto it = m_renamedPaths.constBegin(); it != m_renamedPaths.constEnd(); ++it)
        {
            const QModelIndex index = m_model->indexForFile(it.key());
            if (!index.isValid() || (index.data(ContentModel::PathRole).toString() != it.value()))
            {
                m_snapshotReady = false;
                break;
            }
        }
        m_verifyRename = false;
        m_renamedPaths.clear();
        if (!m_snapshotReady)
        {
            m_queuedRenames.clear();
            emit errorOccurred(tr("The rename was not confirmed by the remote file list. Refresh before editing again."));
        }
        else if (!m_queuedRenames.isEmpty())
            sendNextRename();
    }
    updateWritable();
    setToolTip(files.isEmpty() ? tr("No files returned. Torrent metadata may not yet be available.") : QString());
    return m_snapshotReady;
}

bool Remote::ContentWidget::canWrite() const
{
    return m_connection && (m_connection->state() == Connection::State::Connected) && m_snapshotReady
        && !m_torrentID.isEmpty() && (m_model->rowCount() > 0) && !m_commandID && m_queuedPriorities.isEmpty()
        && m_queuedRenames.isEmpty()
        && !m_renameDialogOpen && !m_verifyRename;
}

bool Remote::ContentWidget::canRenameIndex(const QModelIndex &index) const
{
    if (!canWrite() || !index.isValid() || (index.model() != m_model))
        return false;
    const auto &profile = m_connection->profile();
    return profile && profile->supports(index.data(ContentModel::FolderRole).toBool()
        ? Feature::RenamePaths : Feature::RenameFile);
}

bool Remote::ContentWidget::canDownloadFile(const QModelIndex &index) const
{
    if (!m_connection || (m_connection->state() != Connection::State::Connected)
        || !m_snapshotReady || m_torrentID.isEmpty() || !m_downloadQueue.isEmpty()
        || !index.isValid() || (index.model() != m_model) || index.data(ContentModel::FolderRole).toBool())
        return false;

    const auto &profile = m_connection->profile();
    if (!profile || !profile->endpoint(Operation::TorrentDownloadFile))
        return false;

    bool hasFileIndex = false;
    const int fileIndex = index.data(ContentModel::FileIndexRole).toInt(&hasFileIndex);
    const QVariant progress = index.siblingAtColumn(ContentModel::COL_PROGRESS).data(ContentModel::UnderlyingDataRole);
    return hasFileIndex && (fileIndex >= 0) && (progress.toDouble() == 100.0);
}

void Remote::ContentWidget::downloadFile(const QModelIndex &index)
{
    if (!canDownloadFile(index))
        return;

    const QPersistentModelIndex target(index);
    const quint64 generation = m_contextGeneration;
    const QString torrentID = m_torrentID;
    const int fileIndex = index.data(ContentModel::FileIndexRole).toInt();
    const QString remotePath = index.data(ContentModel::PathRole).toString();
    const QString name = localDownloadName(remotePath);
    const QDir downloads(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));

    QFileDialog dialog(this, tr("Download file to this computer"), downloads.filePath(name));
    dialog.setObjectName(u"remoteFileDownloadSaveDialog"_s);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    connect(m_connection, &Connection::sessionReset, &dialog, &QDialog::reject);
    connect(m_connection, &Connection::stateChanged, &dialog, [&dialog](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            dialog.reject();
    });
    connect(m_model, &QAbstractItemModel::rowsAboutToBeRemoved, &dialog, &QDialog::reject);
    if ((dialog.exec() != QDialog::Accepted) || (generation != m_contextGeneration) || (torrentID != m_torrentID)
        || !canDownloadFile(target) || (target.data(ContentModel::FileIndexRole).toInt() != fileIndex)
        || (target.data(ContentModel::PathRole).toString() != remotePath))
        return;

    const QString path = dialog.selectedFiles().value(0);
    if (path.isEmpty())
        return;
    m_downloadQueue.append({torrentID, fileIndex, path});
    m_downloadTotal = 1;
    startNextDownload();
}

bool Remote::ContentWidget::hasFileDownloads() const
{
    return !m_downloadQueue.isEmpty();
}

void Remote::ContentWidget::downloadFiles(const QList<int> &indexes)
{
    if (indexes.isEmpty())
        return;
    const quint64 generation = m_contextGeneration;
    const QString torrentID = m_torrentID;
    QMap<int, QString> names;
    for (const int id : indexes)
    {
        const QModelIndex index = m_model->indexForFile(id);
        if (!canDownloadFile(index))
            return;
        names.insert(id, index.data(ContentModel::PathRole).toString());
    }
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Download selected files to this computer"),
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    if (folder.isEmpty() || (generation != m_contextGeneration) || (torrentID != m_torrentID))
        return;
    QSet<QString> used;
    QList<Download> queue;
    for (auto it = names.cbegin(); it != names.cend(); ++it)
    {
        const QModelIndex index = m_model->indexForFile(it.key());
        if (!canDownloadFile(index) || index.data(ContentModel::PathRole).toString() != it.value())
            return;
        QString name = localDownloadName(it.value());
        const QString base = QFileInfo(name).completeBaseName();
        const QString suffix = QFileInfo(name).suffix();
        for (int n = 2; used.contains(name.toCaseFolded()) || QFileInfo::exists(QDir(folder).filePath(name)); ++n)
            name = base + u" (%1)"_s.arg(n) + (suffix.isEmpty() ? QString() : u'.' + suffix);
        used.insert(name.toCaseFolded());
        queue.append({torrentID, it.key(), QDir(folder).filePath(name)});
    }
    m_downloadQueue = std::move(queue);
    m_downloadTotal = m_downloadQueue.size();
    startNextDownload();
}

void Remote::ContentWidget::startNextDownload()
{
    if (m_downloadQueue.isEmpty())
    {
        closeFileDownload();
        return;
    }
    if (m_fileDownloadRequestID || m_connection->state() != Connection::State::Connected)
        return;
    const Download &item = m_downloadQueue.first();
    if (!m_fileDownloadProgress)
    {
        auto *progress = new QDialog(this);
        m_fileDownloadProgress = progress;
        progress->setObjectName(u"remoteFileDownloadProgress"_s);
        progress->setWindowTitle(tr("Download file to this computer"));
        progress->setWindowModality(Qt::NonModal);
        m_downloadLabel = new QLabel(progress);
        m_downloadLabel->setTextFormat(Qt::PlainText);
        m_downloadLabel->setWordWrap(true);
        m_downloadBar = new QProgressBar(progress);
        m_resumeDownload = new QPushButton(tr("Pause"), progress);
        m_resumeDownload->setObjectName(u"resumeFileDownload"_s);
        auto *buttons = new QDialogButtonBox(progress);
        buttons->addButton(m_resumeDownload, QDialogButtonBox::ActionRole);
        auto *cancel = buttons->addButton(tr("Cancel queue"), QDialogButtonBox::RejectRole);
        auto *layout = new QVBoxLayout(progress);
        layout->addWidget(m_downloadLabel);
        layout->addWidget(m_downloadBar);
        layout->addWidget(buttons);
        progress->resize(520, 180);
        connect(m_resumeDownload, &QPushButton::clicked, this, [this]
        {
            if (m_fileDownloadRequestID)
                pauseFileDownload();
            else
                startNextDownload();
        });
        connect(cancel, &QPushButton::clicked, progress, &QDialog::reject);
        connect(progress, &QDialog::rejected, this, &ContentWidget::cancelFileDownload);
    }
    m_resumeDownload->setText(tr("Pause"));
    m_downloadBar->setRange(0, 0);
    m_downloadLabel->setText(tr("File %1 of %2: %3\nResuming checks saved data; the server may resend it.")
        .arg(m_downloadTotal - m_downloadQueue.size() + 1).arg(m_downloadTotal).arg(QFileInfo(item.path).fileName()));
    m_fileDownloadProgress->show();
    m_fileDownloadRequestID = m_connection->downloadTorrentFile(item.torrent, item.index, item.path);
}

void Remote::ContentWidget::closeFileDownload()
{
    m_fileDownloadRequestID = 0;
    m_downloadQueue.clear();
    m_resumeDownload = nullptr;
    m_downloadLabel = nullptr;
    m_downloadBar = nullptr;
    if (auto *progress = std::exchange(m_fileDownloadProgress, nullptr))
    {
        progress->hide();
        progress->deleteLater();
    }
}

void Remote::ContentWidget::pauseFileDownload()
{
    const quint64 requestID = std::exchange(m_fileDownloadRequestID, 0);
    if (requestID)
        m_connection->cancelFileDownload(requestID);
    if (m_fileDownloadProgress)
    {
        m_downloadLabel->setText(tr("Download paused. Resume after connecting to the same server. Partial files are kept beside the destination."));
        m_resumeDownload->setText(tr("Resume"));
    }
}

void Remote::ContentWidget::cancelFileDownload()
{
    const quint64 requestID = m_fileDownloadRequestID;
    closeFileDownload();
    if (requestID)
        m_connection->cancelFileDownload(requestID);
}

void Remote::ContentWidget::renameSelected()
{
    const QModelIndexList selected = selectionModel()->selectedRows();
    if (selected.size() == 1)
        renameIndex(m_proxy->mapToSource(selected.first()));
}

void Remote::ContentWidget::renameIndex(const QModelIndex &index)
{
    if (!canRenameIndex(index))
        return;
    const QPersistentModelIndex target(index);
    const QString torrentID = m_torrentID;
    const quint64 generation = m_contextGeneration;
    const QString oldPath = index.data(ContentModel::PathRole).toString();
    const bool folder = index.data(ContentModel::FolderRole).toBool();
    const QList<int> ids = m_model->fileIndexes(index);
    QMap<int, QString> originalPaths;
    for (const int id : ids)
        originalPaths.insert(id, m_model->indexForFile(id).data(ContentModel::PathRole).toString());

    QInputDialog dialog(this);
    dialog.setObjectName(u"remoteContentRenameDialog"_s);
    dialog.setWindowTitle(folder ? tr("Rename remote folder") : tr("Rename remote file"));
    dialog.setLabelText(tr("New name on the remote server:"));
    dialog.setInputMode(QInputDialog::TextInput);
    dialog.setTextEchoMode(QLineEdit::Normal);
    dialog.setTextValue(oldPath.section(u'/', -1));
    connect(m_connection, &Connection::sessionReset, &dialog, &QDialog::reject);
    connect(m_connection, &Connection::stateChanged, &dialog, [&dialog](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            dialog.reject();
    });
    connect(m_model, &QAbstractItemModel::rowsAboutToBeRemoved, &dialog, &QDialog::reject);
    m_renameDialogOpen = true;
    updateWritable();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    m_renameDialogOpen = false;
    updateWritable();
    if (!accepted || (generation != m_contextGeneration) || (torrentID != m_torrentID)
        || !target.isValid() || !canRenameIndex(target)
        || (target.data(ContentModel::PathRole).toString() != oldPath))
        return;
    const QString name = dialog.textValue();
    if (name.trimmed().isEmpty() || (name == u".") || (name == u"..")
        || name.contains(u'/') || name.contains(u'\\') || name.contains(QChar::Null))
    {
        emit errorOccurred(tr("Enter a single file or folder name without path separators."));
        return;
    }
    const qsizetype separator = oldPath.lastIndexOf(u'/');
    const QString newPath = oldPath.first(separator + 1) + name;
    if (newPath == oldPath)
        return;
    QMap<int, QString> renamedPaths;
    for (auto it = originalPaths.constBegin(); it != originalPaths.constEnd(); ++it)
    {
        if (m_model->indexForFile(it.key()).data(ContentModel::PathRole).toString() != it.value())
            return;
        renamedPaths.insert(it.key(), folder ? newPath + it.value().sliced(oldPath.size()) : newPath);
    }
    QMap<QString, QString> parameters {{u"hash"_s, torrentID}};
    if (m_connection->profile()->supports(Feature::RenamePaths))
    {
        parameters.insert(u"oldPath"_s, oldPath);
        parameters.insert(u"newPath"_s, newPath);
    }
    else
    {
        parameters.insert(u"id"_s, QString::number(target.data(ContentModel::FileIndexRole).toInt()));
        parameters.insert(u"name"_s, name);
    }
    m_renamedPaths = std::move(renamedPaths);
    m_renamePending = true;
    m_commandID = m_connection->submit(folder ? Operation::RenameFolder : Operation::RenameFile, parameters);
    updateWritable();
}

void Remote::ContentWidget::updateWritable()
{
    const bool writable = canWrite();
    m_model->setWritable(writable);
    emit writeAvailabilityChanged(writable);
}

void Remote::ContentWidget::setPriority(const QList<int> &indexes, const int priority)
{
    if (!canWrite() || indexes.isEmpty()) return;
    QStringList ids;
    for (const int id : indexes) ids.append(QString::number(id));
    const auto groups = m_connection->profile()->supports(Feature::MultipleFilePriorities) ? QStringList {ids.join(u'|')} : ids;
    for (const auto &group : groups)
        m_queuedPriorities.append({group, priority});
    sendNextPriority();
}

void Remote::ContentWidget::sendNextPriority()
{
    if (m_queuedPriorities.isEmpty() || (m_connection->state() != Connection::State::Connected)) return;
    const auto [ids, priority] = m_queuedPriorities.takeFirst();
    m_commandID = m_connection->submit(Operation::FilePriority, {{u"hash"_s, m_torrentID}, {u"id"_s, ids}, {u"priority"_s, QString::number(priority)}});
    updateWritable();
}

void Remote::ContentWidget::prioritizeByShownOrder()
{
    if (!canWrite())
        return;
    QModelIndexList rows = selectionModel()->selectedRows();
    const auto position = [](QModelIndex index)
    {
        QList<int> path;
        while (index.isValid())
        {
            path.prepend(index.row());
            index = index.parent();
        }
        return path;
    };
    std::sort(rows.begin(), rows.end(), [&position](const QModelIndex &a, const QModelIndex &b)
        { const auto x = position(a); const auto y = position(b); return std::lexicographical_compare(x.cbegin(), x.cend(), y.cbegin(), y.cend()); });
    const int groupSize = (std::max)(static_cast<int>(rows.size()) / 3, 1);
    QMap<int, int> assignments;
    for (int row = 0; row < rows.size(); ++row)
    {
        const int priority = row / groupSize == 0 ? 7 : row / groupSize == 1 ? 6 : 1;
        for (const int id : m_model->fileIndexes(m_proxy->mapToSource(rows.at(row))))
            assignments[id] = priority;
    }
    QMap<int, QStringList> groups;
    for (auto it = assignments.cbegin(); it != assignments.cend(); ++it)
    {
        const auto current = m_model->indexForFile(it.key()).siblingAtColumn(ContentModel::COL_PRIO).data(ContentModel::UnderlyingDataRole);
        if (current.isValid() && current.toInt() != it.value())
            groups[it.value()].append(QString::number(it.key()));
    }
    for (const int priority : {7, 6, 1})
    {
        const QStringList ids = groups.value(priority);
        if (ids.isEmpty())
            continue;
        if (m_connection->profile()->supports(Feature::MultipleFilePriorities))
            m_queuedPriorities.append({ids.join(u'|'), priority});
        else
        {
            for (const auto &id : ids)
                m_queuedPriorities.append({id, priority});
        }
    }
    sendNextPriority();
}

void Remote::ContentWidget::batchRenameSelected()
{
    if (!canWrite() || !m_connection->profile()->supports(Feature::RenameFile))
        return;
    const QList<int> ids = selectedFileIndexes();
    if (ids.isEmpty())
        return;
    const quint64 generation = m_contextGeneration;
    const QString torrent = m_torrentID;
    QMap<int, QString> original;
    QSet<QString> originalPaths;
    for (const int id : m_model->fileIndexes())
    {
        const QString path = m_model->indexForFile(id).data(ContentModel::PathRole).toString();
        original.insert(id, path);
        originalPaths.insert(path);
    }
    QDialog dialog(this);
    dialog.setObjectName(u"batchRenameDialog"_s);
    dialog.setWindowTitle(tr("Batch rename"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(ids.size(), 2, &dialog);
    table->setObjectName(u"batchRenamePaths"_s);
    table->setHorizontalHeaderLabels({tr("Current path"), tr("New path")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int row = 0; row < ids.size(); ++row)
    {
        auto *old = new QTableWidgetItem(original.value(ids.at(row)));
        old->setFlags(old->flags() & ~Qt::ItemIsEditable);
        table->setItem(row, 0, old);
        table->setItem(row, 1, new QTableWidgetItem(old->text()));
    }
    layout->addWidget(table);
    auto *common = new QLineEdit(&dialog);
    common->setObjectName(u"batchRenameCommonPath"_s);
    common->setPlaceholderText(tr("Common path"));
    layout->addWidget(common);
    auto *setCommon = new QPushButton(tr("Apply common path to selected rows"), &dialog);
    layout->addWidget(setCommon);
    connect(setCommon, &QPushButton::clicked, &dialog, [table, common]
    {
        for (const auto &index : table->selectionModel()->selectedRows())
        {
            const QString name = table->item(index.row(), 1)->text().section(u'/', -1);
            table->item(index.row(), 1)->setText(common->text().isEmpty() ? name : common->text() + u'/' + name);
        }
    });
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    const bool pathsSupported = m_connection->profile()->supports(Feature::RenamePaths);
    const auto valid = [table, ids, original, originalPaths, pathsSupported]()
    {
        QMap<int, QString> desired = original;
        bool changed = false;
        for (int row = 0; row < ids.size(); ++row)
        {
            const QString path = table->item(row, 1)->text();
            const auto parts = path.split(u'/');
            if (path.contains(u'\\') || path.contains(u'\n') || path.contains(u'\r') || path.contains(QChar::Null)
                || std::any_of(parts.cbegin(), parts.cend(), [](const QString &part) { return part.isEmpty() || part == u"." || part == u".." || part.contains(u':'); }))
                return false;
            if (!pathsSupported && (path.section(u'/', 0, -2) != original.value(ids.at(row)).section(u'/', 0, -2)))
                return false;
            if (path != original.value(ids.at(row)))
            {
                // Existing names, including swaps, require a separate move first.
                if (originalPaths.contains(path))
                    return false;
                changed = true;
            }
            desired.insert(ids.at(row), path);
        }
        QSet<QString> seen;
        for (const auto &path : desired)
        {
            if (seen.contains(path))
                return false;
            seen.insert(path);
        }
        return changed;
    };
    const auto update = [buttons, status, valid, pathsSupported]
    {
        buttons->button(QDialogButtonBox::Apply)->setEnabled(valid());
        status->setText(pathsSupported ? ContentWidget::tr("Edit relative paths. Names must be unique and must not replace existing files.")
            : ContentWidget::tr("This server supports changing file names within their existing folders only."));
    };
    connect(table, &QTableWidget::itemChanged, &dialog, update);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, [valid, &dialog] { if (valid()) dialog.accept(); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(m_connection, &Connection::sessionReset, &dialog, &QDialog::reject);
    connect(m_connection, &Connection::stateChanged, &dialog, [&dialog](const Connection::State state) { if (state != Connection::State::Connected) dialog.reject(); });
    connect(m_model, &QAbstractItemModel::rowsAboutToBeRemoved, &dialog, &QDialog::reject);
    update();
    dialog.resize(760, 430);
    m_renameDialogOpen = true;
    updateWritable();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    m_renameDialogOpen = false;
    updateWritable();
    if (!accepted || (generation != m_contextGeneration) || (torrent != m_torrentID) || !canWrite())
        return;
    for (const int id : ids)
    {
        if (m_model->indexForFile(id).data(ContentModel::PathRole).toString() != original.value(id))
            return;
    }
    for (int row = 0; row < ids.size(); ++row)
    {
        const QString path = table->item(row, 1)->text();
        if (path != original.value(ids.at(row)))
            m_queuedRenames.append({ids.at(row), original.value(ids.at(row)), path});
    }
    sendNextRename();
}

void Remote::ContentWidget::sendNextRename()
{
    if (m_queuedRenames.isEmpty() || (m_connection->state() != Connection::State::Connected))
        return;
    const auto command = m_queuedRenames.takeFirst();
    if (m_model->indexForFile(command.index).data(ContentModel::PathRole).toString() != command.oldPath)
    {
        stopCommands();
        m_snapshotReady = false;
        emit errorOccurred(tr("The file paths changed. Refresh before continuing the batch rename."));
        return;
    }
    QMap<QString, QString> parameters {{u"hash"_s, m_torrentID}};
    if (m_connection->profile()->supports(Feature::RenamePaths))
    {
        parameters.insert(u"oldPath"_s, command.oldPath);
        parameters.insert(u"newPath"_s, command.newPath);
    }
    else
    {
        parameters.insert(u"id"_s, QString::number(command.index));
        parameters.insert(u"name"_s, command.newPath.section(u'/', -1));
    }
    m_renamedPaths = {{command.index, command.newPath}};
    m_renamePending = true;
    m_commandID = m_connection->submit(Operation::RenameFile, parameters);
    updateWritable();
}

void Remote::ContentWidget::stopCommands()
{
    m_commandID = 0;
    m_queuedPriorities.clear();
    m_queuedRenames.clear();
    m_renamePending = false;
    m_verifyRename = false;
    m_renamedPaths.clear();
}

void Remote::ContentWidget::checkAll()
{
    m_model->requestPriority(visibleRootFileIndexes(), 1);
}

void Remote::ContentWidget::checkNone()
{
    m_model->requestPriority(visibleRootFileIndexes(), 0);
}

void Remote::ContentWidget::setFilterPattern(const QString &pattern, const FilterPatternFormat format)
{
    if (format == FilterPatternFormat::PlainText) m_proxy->setFilterFixedString(pattern);
    else
    {
        const QString expression = format == FilterPatternFormat::Regex ? pattern : QRegularExpression::wildcardToRegularExpression(pattern,
            QRegularExpression::UnanchoredWildcardConversion | QRegularExpression::NonPathWildcardConversion);
        m_proxy->setFilterRegularExpression(QRegularExpression(expression, QRegularExpression::CaseInsensitiveOption));
    }
    if (pattern.isEmpty())
    {
        collapseAll();
        expand(m_proxy->index(0, 0));
    }
    else expandAll();
}

QList<int> Remote::ContentWidget::visibleRootFileIndexes() const
{
    QList<int> ids;
    for (int row = 0; row < m_proxy->rowCount(); ++row)
    {
        // As upstream, a visible folder includes all its descendants, even filtered ones.
        const QModelIndex root = m_proxy->mapToSource(m_proxy->index(row, ContentModel::COL_NAME));
        ids.append(m_model->fileIndexes(root));
    }
    return ids;
}

QList<int> Remote::ContentWidget::selectedFileIndexes() const
{
    QSet<int> ids;
    for (const QModelIndex &index : selectionModel()->selectedRows())
    {
        const QList<int> children = m_model->fileIndexes(m_proxy->mapToSource(index));
        for (const int id : children) ids.insert(id);
    }
    QList<int> result = ids.values();
    std::sort(result.begin(), result.end());
    return result;
}

void Remote::ContentWidget::showContextMenu(const QPoint &point)
{
    const QModelIndexList selected = selectionModel()->selectedRows();
    if (selected.isEmpty()) return;
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    for (const char *text : {"Open", "Open containing folder"})
    {
        auto *action = menu.addAction(tr(text));
        action->setEnabled(false);
        action->setToolTip(tr("Remote files cannot be opened as local files."));
    }
    const QPersistentModelIndex target = selected.size() == 1 ? m_proxy->mapToSource(selected.first()) : QModelIndex();
    const quint64 generation = m_contextGeneration;
    auto *download = menu.addAction(tr("Download to this computer..."));
    download->setObjectName(u"remoteDownloadFileAction"_s);
    const QList<int> downloadIDs = selectedFileIndexes();
    const bool downloadable = !downloadIDs.isEmpty() && std::all_of(downloadIDs.cbegin(), downloadIDs.cend(),
        [this](const int id) { return canDownloadFile(m_model->indexForFile(id)); });
    connect(download, &QAction::triggered, this, [this, generation, downloadIDs]
    {
        if (generation != m_contextGeneration)
            return;
        if (downloadIDs.size() == 1)
            downloadFile(m_model->indexForFile(downloadIDs.first()));
        else
            downloadFiles(downloadIDs);
    });
    download->setEnabled(downloadable);
    if (!download->isEnabled())
    {
        download->setToolTip(!m_downloadQueue.isEmpty() ? tr("A file download is already in progress.")
            : tr("Select completed files on a server that supports file downloads."));
    }
    QAction *rename = menu.addAction(tr("Rename..."), this, [this, target, generation]
    {
        if (generation == m_contextGeneration)
            renameIndex(target);
    });
    rename->setEnabled(canRenameIndex(target));
    if (!rename->isEnabled())
        rename->setToolTip(tr("Select one item on a server that supports renaming."));
    auto *batch = menu.addAction(tr("Batch rename..."), this, &ContentWidget::batchRenameSelected);
    batch->setEnabled(canWrite() && !selectedFileIndexes().isEmpty() && m_connection->profile()->supports(Feature::RenameFile));
    menu.addAction(tr("Copy path"), this, [this]
    {
        QStringList paths;
        for (const QModelIndex &index : selectionModel()->selectedRows()) paths.append(index.data(ContentModel::PathRole).toString());
        QApplication::clipboard()->setText(paths.join(u'\n'));
    });
    menu.addSeparator();
    auto *priority = menu.addMenu(tr("Priority"));
    const QList<int> ids = selectedFileIndexes(); // Capture the target IDs before the menu's nested event loop.
    const QString torrentID = m_torrentID;
    const std::array<const char *, 4> names {"Do not download", "Normal", "High", "Maximum"};
    const std::array<int, 4> values {0, 1, 6, 7};
    for (int item = 0; item < 4; ++item)
        priority->addAction(tr(names.at(item)), this, [this, ids, torrentID, value = values.at(item)]
        {
            if (torrentID == m_torrentID) m_model->requestPriority(ids, value);
        });
    priority->setEnabled(canWrite());
    priority->addSeparator();
    priority->addAction(tr("By shown file order"), this, &ContentWidget::prioritizeByShownOrder)->setEnabled(canWrite() && !ids.isEmpty());
    connect(m_model, &QAbstractItemModel::rowsAboutToBeRemoved, &menu, &QMenu::close);
    menu.exec(viewport()->mapToGlobal(point));
}

void Remote::ContentWidget::showHeaderMenu()
{
    QMenu menu(this);
    for (int column = 0; column < ContentModel::NB_COL; ++column)
    {
        auto *action = menu.addAction(model()->headerData(column, Qt::Horizontal).toString());
        action->setCheckable(true);
        action->setChecked(!isColumnHidden(column));
        action->setEnabled(column != ContentModel::COL_NAME);
        connect(action, &QAction::triggered, this, [this, column](const bool visible) { setColumnHidden(column, !visible); });
    }
    menu.addSeparator();
    menu.addAction(tr("Resize columns"), this, [this]
    {
        for (int column = 0; column < ContentModel::NB_COL; ++column)
        {
            if (!isColumnHidden(column)) resizeColumnToContents(column);
        }
    });
    menu.exec(QCursor::pos());
}

void Remote::ContentWidget::saveSettings(QSettings &settings) const
{
    settings.setValue(u"GUI/ContentHeader"_s, header()->saveState());
}

void Remote::ContentWidget::restoreSettings(const QSettings &settings)
{
    header()->restoreState(settings.value(u"GUI/ContentHeader"_s).toByteArray());
    showColumn(ContentModel::COL_NAME);
}

void Remote::ContentWidget::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_F2)
    {
        event->accept();
        renameSelected();
        return;
    }
    if ((event->key() != Qt::Key_Space) && (event->key() != Qt::Key_Select))
    {
        QTreeView::keyPressEvent(event);
        return;
    }
    event->accept();
    const QVariant state = currentIndex().siblingAtColumn(ContentModel::COL_NAME).data(Qt::CheckStateRole);
    if (state.isValid()) m_model->requestPriority(selectedFileIndexes(), state.toInt() == Qt::Checked ? 0 : 1);
}

void Remote::ContentWidget::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ShiftModifier)
    {
        event->accept();
        QWheelEvent horizontal {event->position(), event->globalPosition(), event->pixelDelta(), event->angleDelta().transposed(),
            event->buttons(), event->modifiers(), event->phase(), event->inverted(), event->source()};
        QTreeView::wheelEvent(&horizontal);
        return;
    }
    QTreeView::wheelEvent(event);
}
