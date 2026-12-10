// SPDX-FileCopyrightText: Copyright (C) 2012 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: Copyright (C) 2022-2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream layout and interaction conventions: src/gui/addnewtorrentdialog.cpp
// Copyright (C) 2022-2026 Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2012 Christophe Dumez <chris@qbittorrent.org>
// Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// Changes copyright (C) 2026 lo3612 (Qbitra remote controller)
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "addtorrentdialog.h"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QStandardItemModel>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLocale>
#include <QMap>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QTextEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "branding.h"
#include "connection.h"
#include "localization.h"
#include "remotepathdialog.h"
#include "tagselector.h"
#include "torrentmetadata.h"
#include "torrentoptionlabels.h"
#include "uitememanager.h"
#include "ui_addtorrentdialog.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QStringList clipboardURLs()
    {
        QStringList result;
        for (const QString &line : QApplication::clipboard()->text().split(u'\n'))
        {
            const QString url = Remote::normalizeTorrentSource(line.trimmed());
            if (!url.isEmpty() && !result.contains(url))
                result.append(url);
        }
        return result;
    }

    bool isAbsoluteServerPath(const QString &path)
    {
        return path.startsWith(u'/') || path.startsWith(u"\\\\")
            || ((path.size() >= 3) && path.at(0).isLetter() && (path.at(1) == u':')
                && ((path.at(2) == u'/') || (path.at(2) == u'\\')));
    }

    void placeDialog(QWidget *dialog, const QSize &size, const QPoint &center, const QScreen *screen)
    {
        const QRect available = screen->availableGeometry();
        dialog->resize(size.boundedTo(available.size() * 0.9));
        QRect frame(QPoint(), dialog->frameSize());
        frame.moveCenter(center);
        frame.moveLeft(std::clamp(frame.left(), available.left(),
            (std::max)(available.left(), available.right() - frame.width() + 1)));
        frame.moveTop(std::clamp(frame.top(), available.top(),
            (std::max)(available.top(), available.bottom() - frame.height() + 1)));
        dialog->move(frame.topLeft());
    }

    QString joinServerPath(const QString &base, const QString &relative)
    {
        if (base.isEmpty() || isAbsoluteServerPath(relative))
            return relative;
        if (relative.isEmpty())
            return base;
        if (base.endsWith(u'/') || (base.endsWith(u'\\') && !base.startsWith(u'/')))
            return base + relative;
        return base + u'/' + relative;
    }

    QString parentCategory(const QString &category)
    {
        return category.left((std::max)(qsizetype{0}, category.lastIndexOf(u'/')));
    }

    QString categoryFolder(const QString &category)
    {
        return category.sliced(category.lastIndexOf(u'/') + 1);
    }

    QLineEdit *makePathPreview(QGroupBox *group, const QString &name)
    {
        auto *preview = new QLineEdit(group);
        preview->setObjectName(name);
        preview->setAccessibleName(group->title());
        preview->setReadOnly(true);
        preview->hide();
        return preview;
    }
} // namespace

Remote::AddTorrentDialog::AddTorrentDialog(Connection *connection, QStringList localFiles, QWidget *parent)
    : AddTorrentDialog(connection, localFiles.isEmpty() ? Mode::URLs : Mode::Files, localFiles, parent)
{
}

Remote::AddTorrentDialog::AddTorrentDialog(Connection *connection, const Mode mode, QWidget *parent)
    : AddTorrentDialog(connection, mode, {}, parent)
{
}

Remote::AddTorrentDialog::AddTorrentDialog(Connection *connection, const Mode mode, QStringList localFiles,
                                           QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::RemoteAddTorrentDialog>()}
    , m_connection {connection}
    , m_mode {mode}
    , m_localFiles {std::move(localFiles)}
{
    m_ui->setupUi(this);
    m_ui->mainlayout_addui->addStretch();
    m_ui->mainlayout_addui->setSizeConstraint(QLayout::SetMinimumSize);
    m_ui->verticalLayout_6->setSizeConstraint(QLayout::SetMinimumSize);
    m_ui->horizontalLayout->insertStretch(0);
    m_ui->splitter->setStretchFactor(1, 1);
    for (auto *combo : {m_ui->torrentAddState, m_ui->torrentAddStopCondition})
        combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setObjectName(u"remoteAddTorrentDialog"_s);
    setWindowIcon(applicationIcon());
    m_localFiles.removeDuplicates();
    m_ui->textUrls->setWordWrapMode(QTextOption::NoWrap);
    m_ui->label_infos->setWordWrap(true);
    auto *layout = m_ui->sourceLayout;
    const bool fileMode = (m_mode == Mode::Files);
    setWindowTitle(fileMode ? tr("Add torrent files") : tr("Add torrent links"));
    m_ui->label_infos->setText(fileMode ? QString() : tr("One link per line."));
    m_ui->label_infos->setVisible(!fileMode);
    if (!fileMode)
    {
        auto *dialogLayout = m_ui->AddNewTorrentDialogLayout;
        dialogLayout->insertWidget(0, m_ui->downloadURL_lbl);
        dialogLayout->insertWidget(1, m_ui->textUrls, 1);
        dialogLayout->insertWidget(2, m_ui->label_infos);
        m_ui->sourceGroup->hide();
        m_ui->textUrls->setPlainText(clipboardURLs().join(u'\n'));
        m_ui->textUrls->setFocus();

        auto *optionsButton = new QToolButton(this);
        optionsButton->setObjectName(u"addTorrentOptionsButton"_s);
        optionsButton->setText(m_ui->torrentAddOptions->title());
        optionsButton->setCheckable(true);
        optionsButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        optionsButton->setArrowType(Qt::RightArrow);
        m_ui->horizontalLayout->insertWidget(0, optionsButton);
        m_ui->splitter->hide();

        connect(optionsButton, &QToolButton::toggled, this,
            [this, optionsButton, dialogLayout](bool expanded)
            {
                const QPoint center = frameGeometry().center();
                if (expanded && isVisible())
                    m_urlEntrySize = size();
                optionsButton->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
                m_ui->splitter->setVisible(expanded);
                dialogLayout->setStretchFactor(m_ui->textUrls, expanded ? 0 : 1);
                dialogLayout->setStretchFactor(m_ui->splitter, expanded ? 1 : 0);
                m_ui->textUrls->setMaximumHeight(expanded
                    ? (std::max)(m_ui->textUrls->minimumSizeHint().height(), fontMetrics().lineSpacing() * 5)
                    : QWIDGETSIZE_MAX);
                updateDialogSize(center);
            });
    }
    else
    {
        m_ui->sourceGroup->setTitle(tr("Torrent files"));
        m_ui->downloadURL_lbl->hide();
        m_ui->textUrls->hide();
        m_fileList = new QListWidget(this);
        m_fileList->setObjectName(u"torrentFiles"_s);
        m_fileList->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_fileList->setMaximumHeight(fontMetrics().lineSpacing() * 4 + 2 * m_fileList->frameWidth());
        m_fileList->setAccessibleName(tr("Torrent files to upload"));
        layout->insertWidget(1, m_fileList);
        auto *fileActions = new QWidget(this);
        auto *fileActionsLayout = new QHBoxLayout(fileActions);
        fileActionsLayout->setContentsMargins(0, 0, 0, 0);
        m_addFiles = new QPushButton(tr("Add files…"), fileActions);
        m_addFiles->setObjectName(u"addTorrentFiles"_s);
        m_removeFiles = new QPushButton(tr("Remove selected"), fileActions);
        m_removeFiles->setObjectName(u"removeTorrentFiles"_s);
        m_fileCount = new QLabel(fileActions);
        m_fileCount->setObjectName(u"torrentFileCount"_s);
        fileActionsLayout->addWidget(m_addFiles);
        fileActionsLayout->addWidget(m_removeFiles);
        fileActionsLayout->addStretch();
        fileActionsLayout->addWidget(m_fileCount);
        layout->insertWidget(2, fileActions);
        connect(m_addFiles, &QPushButton::clicked, this,
                [this]
                {
                    addLocalFiles(QFileDialog::getOpenFileNames(this, tr("Select torrent files"), {},
                                                                tr("Torrent files (*.torrent);;All files (*)")));
                });
        connect(m_removeFiles, &QPushButton::clicked, this,
                [this]
                {
                    QStringList remaining;
                    for (int row = 0; row < m_fileList->count(); ++row)
                    {
                        const auto *item = m_fileList->item(row);
                        if (!item->isSelected())
                            remaining.append(item->data(Qt::UserRole).toString());
                    }
                    m_localFiles = std::move(remaining);
                    updateLocalFileList();
                    metadataInputChanged();
                });
        connect(m_fileList, &QListWidget::itemSelectionChanged, this, &AddTorrentDialog::updateControls);
        updateLocalFileList();
    }
    const auto &profile = connection->profile();
    const bool v2 = profile && profile->family() == APIFamily::V2;
    m_savePath = m_ui->remoteSavePath;
    m_savePath->setEnabled(profile && profile->supports(Feature::ExplicitAddSavePath));
    m_ui->groupBoxSavePath->setTitle(tr("Final save path (server)"));
    m_savePath->setAccessibleName(m_ui->groupBoxSavePath->title());
    m_browsePath = m_ui->browseRemoteSavePath;
    m_browsePath->setAutoDefault(false);
    connect(m_browsePath, &QPushButton::clicked, this,
            [this]
            {
                RemotePathDialog browser(m_connection, saveLocation().path, this);
                if ((browser.exec() == QDialog::Accepted) && m_sameSession && !m_inFlight && !m_finished &&
                    (m_connection->state() == Connection::State::Connected))
                    m_savePath->setText(browser.selectedPath());
            });
    m_savePathPreview = makePathPreview(m_ui->groupBoxSavePath, u"remoteSavePathPreview"_s);
    m_ui->verticalLayout->addWidget(m_savePathPreview);
    m_freeSpace = new QLabel(m_ui->groupBoxSavePath);
    m_freeSpace->setObjectName(u"remoteSavePathFreeSpace"_s);
    m_freeSpace->setWordWrap(true);
    m_freeSpace->setTextFormat(Qt::PlainText);
    m_freeSpace->hide();
    m_ui->verticalLayout->addWidget(m_freeSpace);
    m_freeSpaceTimer.setSingleShot(true);
    m_freeSpaceTimer.setInterval(300);
    connect(&m_freeSpaceTimer, &QTimer::timeout, this,
        [this]
        {
            if (isVisible() && m_sameSession && !m_freeSpacePath.isEmpty()
                && (m_connection->state() == Connection::State::Connected))
            {
                m_freeSpaceRequestID = m_connection->readResource(
                    Operation::FreeSpaceAtPath, {{u"path"_s, m_freeSpacePath}});
            }
        });
    connect(m_savePath, &QLineEdit::textChanged, this, &AddTorrentDialog::updateLocationPreview);

    m_downloadPathGroup = new QGroupBox(tr("Temporary download path (server)"), m_ui->torrentoptionsFrame);
    m_downloadPathGroup->setObjectName(u"remoteDownloadPathGroup"_s);
    auto *downloadPathLayout = new QVBoxLayout(m_downloadPathGroup);
    m_downloadPathMode = new QComboBox(m_downloadPathGroup);
    m_downloadPathMode->setObjectName(u"remoteDownloadPathMode"_s);
    m_downloadPathMode->setAccessibleName(m_downloadPathGroup->title());
    m_downloadPathMode->addItem(QString());
    m_downloadPathMode->addItem(tr("Use this path"), true);
    m_downloadPathMode->addItem(tr("Disable temporary download path"), false);
    downloadPathLayout->addWidget(m_downloadPathMode);
    auto *downloadPathRow = new QHBoxLayout;
    m_downloadPath = new QLineEdit(m_downloadPathGroup);
    m_downloadPath->setObjectName(u"remoteDownloadPath"_s);
    m_downloadPath->setAccessibleName(m_downloadPathGroup->title());
    m_downloadPath->setPlaceholderText(tr("Enter a temporary download path on the server."));
    m_browseDownloadPath = new QPushButton(m_browsePath->text(), m_downloadPathGroup);
    m_browseDownloadPath->setObjectName(u"browseRemoteDownloadPath"_s);
    m_browseDownloadPath->setAutoDefault(false);
    downloadPathRow->addWidget(m_downloadPath, 1);
    downloadPathRow->addWidget(m_browseDownloadPath);
    downloadPathLayout->addLayout(downloadPathRow);
    m_downloadPathPreview = makePathPreview(m_downloadPathGroup, u"remoteDownloadPathPreview"_s);
    downloadPathLayout->addWidget(m_downloadPathPreview);
    m_ui->mainlayout_addui->insertWidget(m_ui->mainlayout_addui->indexOf(m_ui->groupBoxSavePath) + 1, m_downloadPathGroup);
    connect(m_browseDownloadPath, &QPushButton::clicked, this,
        [this]
        {
            const auto location = downloadLocation();
            RemotePathDialog browser(m_connection, location ? location->path : QString(), this);
            if ((browser.exec() == QDialog::Accepted) && m_browseDownloadPath->isEnabled())
                m_downloadPath->setText(browser.selectedPath());
        });
    connect(m_downloadPathMode, &QComboBox::currentIndexChanged, this, &AddTorrentDialog::updateControls);
    connect(m_downloadPath, &QLineEdit::textChanged, this, &AddTorrentDialog::updateLocationPreview);
    m_options = m_ui->torrentAddOptions;
    m_category = m_ui->torrentAddCategory;
    m_category->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_category->setMinimumContentsLength(12);
    m_category->addItem(tr("Uncategorized"), true);
    m_category->addItems(connection->store()->categories().keys());
    m_category->setEnabled(profile && profile->supports(Feature::AddCategory));
    connect(m_category, &QComboBox::currentIndexChanged, this, &AddTorrentDialog::updateLocationPreview);
    connect(m_category, &QComboBox::currentTextChanged, this, &AddTorrentDialog::updateLocationPreview);
    m_tags = m_ui->torrentAddTags;
    const bool tagsSupported = profile && profile->supports(Feature::AddTorrentTags);
    m_tags->setAvailableTags(connection->store()->tags());
    m_ui->tagsLabel->setBuddy(m_tags);
    m_tags->setVisible(tagsSupported);
    m_ui->tagsLabel->setVisible(tagsSupported);
    m_automaticManagement = m_ui->torrentAddManagement;
    m_automaticManagement->addItem(QString());
    m_automaticManagement->addItem(tr("Manual"));
    m_automaticManagement->addItem(tr("Automatic"));
    m_automaticManagement->setEnabled(m_savePath->isEnabled());
    connect(m_automaticManagement, &QComboBox::currentIndexChanged, this, &AddTorrentDialog::updateControls);
    m_rename = m_ui->torrentAddRename;
    const bool renameSupported = profile && profile->supports(Feature::AddRename);
    m_rename->setVisible(renameSupported);
    m_rename->setEnabled(renameSupported);
    m_ui->renameLabel->setVisible(renameSupported);
    m_addState = m_ui->torrentAddState;
    m_addState->addItem(QString());
    m_addState->addItem(tr("Add stopped"), true);
    m_addState->addItem(tr("Start torrent"), false);
    if (profile && profile->supports(Feature::AddForced))
        m_addState->addItem(tr("Force start"), false);
    connect(m_addState, &QComboBox::currentIndexChanged, this, &AddTorrentDialog::updateControls);
    m_contentLayout = m_ui->torrentAddContentLayout;
    m_contentLayout->addItem(QString());
    for (const QString &key : {u"Original"_s, u"Subfolder"_s, u"NoSubfolder"_s})
        m_contentLayout->addItem(contentLayoutText(key), key);
    const bool layoutSupported = profile && profile->supports(Feature::AddContentLayout);
    m_contentLayout->setVisible(layoutSupported);
    m_contentLayout->setEnabled(layoutSupported);
    m_ui->contentLayoutLabel->setVisible(layoutSupported);
    m_stopCondition = m_ui->torrentAddStopCondition;
    m_stopCondition->addItem(QString());
    for (const QString &key : {u"None"_s, u"MetadataReceived"_s, u"FilesChecked"_s})
        m_stopCondition->addItem(stopConditionText(key), key);
    const bool stopConditionSupported = profile && profile->supports(Feature::AddStopCondition);
    m_stopCondition->setVisible(stopConditionSupported);
    m_stopCondition->setEnabled(stopConditionSupported);
    m_ui->stopConditionLabel->setVisible(stopConditionSupported);
    m_addState->setMinimumHeight(m_addState->minimumSizeHint().height());
    m_stopCondition->setMinimumHeight(m_stopCondition->minimumSizeHint().height());
    m_sequential = m_ui->torrentAddSequential;
    m_firstLast = m_ui->torrentAddFirstLast;
    m_seedMode = m_ui->torrentAddSeedMode;
    m_queueTop = m_ui->torrentAddQueueTop;
    for (QCheckBox *check : {m_sequential, m_firstLast})
    {
        check->setVisible(v2);
        check->setEnabled(v2);
    }
    const bool seedModeSupported = fileMode && profile
        && (profile->supports(Feature::AddSeedMode) || profile->supportsLegacy(LegacyFeature::AddSkipChecking));
    m_seedMode->setVisible(seedModeSupported);
    m_seedMode->setEnabled(seedModeSupported);
    const bool queueTopSupported = profile && profile->supports(Feature::AddQueueTop);
    m_queueTop->setVisible(queueTopSupported);
    m_queueTop->setEnabled(queueTopSupported);
    for (auto *check : {m_sequential, m_firstLast, m_seedMode, m_queueTop})
        check->setMinimumHeight(check->minimumSizeHint().height());
    m_previewMetadata = m_ui->previewTorrentMetadata;
    m_stopMetadata = m_ui->stopTorrentMetadata;
    m_saveMetadata = new QPushButton(tr("Save .torrent…"), this);
    m_saveMetadata->setObjectName(u"saveTorrentMetadata"_s);
    m_saveMetadata->setAutoDefault(false);
    m_ui->previewButtons->insertWidget(2, m_saveMetadata);
    m_previewMetadata->setAutoDefault(false);
    m_stopMetadata->setAutoDefault(false);
    m_metadataStatus = m_ui->torrentMetadataStatus;
    m_metadataStatus->setTextFormat(Qt::PlainText);
    m_metadataStatus->setWordWrap(true);
    for (QLabel *label : {m_metadataStatus, m_ui->torrentAddResult, m_ui->torrentMetadataCompatibility})
    {
        auto policy = label->sizePolicy();
        policy.setVerticalPolicy(QSizePolicy::Maximum);
        label->setSizePolicy(policy);
    }
    m_metadataStatus->hide();
    m_ui->metadataLayout->setStretchFactor(m_metadataStatus, 1);
    m_ui->progMetaLoading->setMaximumWidth(fontMetrics().horizontalAdvance(u"0000000000"_s));
    m_metadataDetails = m_ui->torrentMetadataDetails;
    auto commentPolicy = m_ui->labelCommentData->sizePolicy();
    commentPolicy.setHorizontalPolicy(QSizePolicy::Ignored);
    m_ui->labelCommentData->setSizePolicy(commentPolicy);
    m_ui->infoGroup->hide();
    m_metadataFiles = m_ui->torrentMetadataFiles;
    m_ui->verticalLayout_5->setStretchFactor(m_metadataFiles, 1);
    m_metadataFiles->setHeaderLabels({tr("File"), tr("Size"), tr("Priority")});
    m_metadataFiles->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_metadataFiles->setAlternatingRowColors(true);
    m_metadataFiles->setTextElideMode(Qt::ElideMiddle);
    m_metadataFiles->headerItem()->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
    auto *header = m_metadataFiles->header();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(m_metadataFiles, &QTreeWidget::itemChanged, this, &AddTorrentDialog::updateControls);
    auto *renameButtons = new QHBoxLayout;
    m_renameContent = new QPushButton(tr("Rename selected…"), this);
    m_renameContent->setObjectName(u"renamePreviewContent"_s);
    m_renameContent->setAutoDefault(false);
    setThemedIcon(m_renameContent, u"edit-rename"_s);
    m_resetContentNames = new QPushButton(tr("Reset names"), this);
    m_resetContentNames->setObjectName(u"resetPreviewNames"_s);
    m_resetContentNames->setAutoDefault(false);
    renameButtons->addWidget(m_renameContent);
    renameButtons->addWidget(m_resetContentNames);
    renameButtons->addStretch();
    m_ui->verticalLayout_5->addLayout(renameButtons);
    m_renameNotice = new QLabel(this);
    m_renameNotice->setObjectName(u"previewRenameNotice"_s);
    m_renameNotice->setWordWrap(true);
    m_renameNotice->setTextFormat(Qt::PlainText);
    m_ui->verticalLayout_5->addWidget(m_renameNotice);
    connect(m_renameContent, &QPushButton::clicked, this, &AddTorrentDialog::renameMetadataItem);
    connect(m_resetContentNames, &QPushButton::clicked, this, &AddTorrentDialog::resetMetadataNames);
    connect(m_metadataFiles, &QTreeWidget::currentItemChanged, this, &AddTorrentDialog::updateControls);
    auto *renameShortcut = new QShortcut(QKeySequence(Qt::Key_F2), m_metadataFiles);
    renameShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(renameShortcut, &QShortcut::activated, this, &AddTorrentDialog::renameMetadataItem);
    for (const auto &[button, checked] :
         {std::pair {m_ui->buttonSelectAll, true}, std::pair {m_ui->buttonSelectNone, false}})
    {
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this,
                [this, checked]
                {
                    {
                        const QSignalBlocker blocker(m_metadataFiles);
                        for (QTreeWidgetItem *item : m_metadataFileItems)
                            item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
                    }
                    updateControls();
                });
    }
    connect(m_ui->fileFilter, &QLineEdit::textChanged, this, &AddTorrentDialog::filterMetadataFiles);
    m_autoPreviewTimer.setSingleShot(true);
    m_autoPreviewTimer.setInterval(300);
    connect(&m_autoPreviewTimer, &QTimer::timeout, this, &AddTorrentDialog::previewMetadata);
    m_metadataTimer.setSingleShot(true);
    m_metadataTimer.setInterval(1000);
    connect(&m_metadataTimer, &QTimer::timeout, this, &AddTorrentDialog::requestMetadata);
    connect(m_previewMetadata, &QPushButton::clicked, this, &AddTorrentDialog::previewMetadata);
    connect(m_stopMetadata, &QPushButton::clicked, this,
            [this] { stopMetadataPreview(tr("Retrieval stopped. The server may still be fetching metadata.")); });
    connect(m_saveMetadata, &QPushButton::clicked, this, &AddTorrentDialog::saveMetadata);
    connect(connection, &Connection::binaryResourceReceived, this,
        [this](const quint64 id, const QByteArray &bytes)
        {
            if (id != m_metadataSaveRequestID)
                return;
            m_metadataSaveRequestID = 0;
            QSaveFile file(std::exchange(m_metadataDestination, {}));
            if (!file.open(QIODevice::WriteOnly) || (file.write(bytes) != bytes.size()) || !file.commit())
                setMetadataStatus(tr("Cannot save torrent metadata: %1").arg(file.errorString()));
            else
                setMetadataStatus(tr("Torrent metadata saved to this computer."));
            updateControls();
        }, Qt::QueuedConnection);
    connect(connection, &Connection::resourceReceived, this,
            [this](const quint64 id, const QJsonValue &value, const int status)
            {
                if (!m_metadataBusy || (!m_metadataIssuing && (id != m_metadataRequestID)))
                    return;
                m_metadataRequestID = 0;
                if (!m_sameSession || (metadataSource() != m_metadataSource))
                {
                    stopMetadataPreview();
                    return;
                }
                if ((status == 202) && (m_mode == Mode::URLs) && value.isObject())
                {
                    setMetadataStatus(tr("The server is still retrieving metadata…"));
                    m_metadataTimer.start();
                    return;
                }
                const auto metadata =
                    (status == 200) ? TorrentMetadata::fromResponse(value, m_mode == Mode::Files) : std::nullopt;
                m_metadataBusy = false;
                if (!metadata)
                    stopMetadataPreview(
                        tr("The server returned unavailable or invalid metadata. The inputs have been kept."));
                else
                    showMetadata(*metadata);
                updateControls();
            });
    connect(connection, &Connection::resourceFailed, this,
            [this](const quint64 id, const Connection::Failure, const QString &message)
            {
                if (m_metadataBusy && (m_metadataIssuing || (id == m_metadataRequestID)))
                    stopMetadataPreview(tr("Metadata preview failed: %1").arg(message));
            });
    // Queue replies so even a synchronous transport failure can be matched to its request ID.
    connect(connection, &Connection::resourceReceived, this,
        [this](const quint64 id, const QJsonValue &value, const int status)
        {
            if (id == m_freeSpaceRequestID)
                showFreeSpace((status == 200) ? value.toInteger(-1) : -1);
        }, Qt::QueuedConnection);
    connect(connection, &Connection::resourceFailed, this,
        [this](const quint64 id, const Connection::Failure, const QString &message)
        {
            if (id == m_freeSpaceRequestID)
                showFreeSpace(-1);
            else if (id == m_metadataSaveRequestID)
            {
                m_metadataSaveRequestID = 0;
                m_metadataDestination.clear();
                setMetadataStatus(tr("Cannot retrieve torrent metadata: %1").arg(message));
                updateControls();
            }
        }, Qt::QueuedConnection);
    connect(connection, &Connection::preferencesReceived, this,
        [this](const quint64 id, const QJsonObject &preferences)
        {
            if (id != m_serverDefaultsRequestID)
                return;
            m_serverDefaultsRequestID = 0;
            m_serverDefaults = preferences;
            updateServerDefaults();
        }, Qt::QueuedConnection);
    connect(connection, &Connection::preferencesFailed, this,
        [this](const quint64 id, const QString &)
        {
            if (id == m_serverDefaultsRequestID)
            {
                m_serverDefaultsRequestID = 0;
                updateServerDefaults();
            }
        }, Qt::QueuedConnection);
    m_resultLabel = m_ui->torrentAddResult;
    m_resultLabel->setTextFormat(Qt::PlainText);
    m_resultLabel->hide();
    m_locate = m_ui->buttonBox->addButton(tr("Show added torrents"), QDialogButtonBox::ActionRole);
    m_locate->setObjectName(u"showAddedTorrents"_s);
    m_locate->hide();
    connect(m_locate, &QPushButton::clicked, this, [this] { emit locateRequested(m_observedIDs); });
    m_ui->buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Download"));
    connect(m_ui->buttonBox, &QDialogButtonBox::accepted, this, &AddTorrentDialog::accept);
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &AddTorrentDialog::reject);
    connect(m_ui->textUrls, &QTextEdit::textChanged, this, &AddTorrentDialog::metadataInputChanged);
    auto *submitShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), this);
    connect(submitShortcut, &QShortcut::activated, this, &AddTorrentDialog::accept);
    auto *enterShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), this);
    connect(enterShortcut, &QShortcut::activated, this, &AddTorrentDialog::accept);
    connect(connection, &Connection::torrentAddFinished, this,
            [this](const quint64 id, const AddTorrentResult &result)
            {
                if (!m_inFlight || (!m_issuing && (id != m_requestID)))
                    return;
                m_requestID = 0;
                m_inFlight = false;
                m_finished = true;
                m_result = result;
                m_result->addedTorrentIDs.removeDuplicates();
                showResult();
                updateControls();
            });
    connect(connection, &Connection::torrentAddFailed, this,
            [this](const quint64 id, const Connection::Failure failure, const QString &message)
            {
                if (!m_inFlight || (!m_issuing && (id != m_requestID)))
                    return;
                m_requestID = 0;
                m_inFlight = false;
                showMessage(
                    failure == Connection::Failure::Unsupported
                        ? tr("%1\nThe inputs have been kept.").arg(message)
                        : tr("%1\nThe inputs have been kept. Check the remote task list before submitting again; "
                             "some items may already have been added. No automatic retry was made.")
                              .arg(message));
                updateControls();
            });
    connect(connection, &Connection::stateChanged, this,
            [this](const Connection::State state)
            {
                if (state != Connection::State::Connected)
                {
                    m_serverDefaultsRequestID = 0;
                    m_serverDefaults = {};
                    updateServerDefaults();
                    if (m_metadataBusy || !m_metadataSource.isEmpty())
                        stopMetadataPreview(
                            tr("The connection was interrupted. Preview metadata again after reconnecting."));
                    connectionInterrupted();
                }
                else
                    loadServerDefaults();
                updateControls();
            });
    connect(connection, &Connection::sessionReset, this,
            [this]
            {
                const bool pending = m_inFlight || m_interruptedRequest;
                m_sameSession = false;
                m_tags->setAvailableTags({});
                m_serverDefaultsRequestID = 0;
                m_serverDefaults = {};
                updateServerDefaults();
                stopMetadataPreview(tr("The server session changed. Reopen this dialog to preview metadata."));
                connectionInterrupted();
                if (m_result)
                    showResult();
                else
                    showMessage(pending ? tr("The server session changed while adding torrents. The result is unknown "
                                             "and the inputs have been kept. "
                                             "Check the previous server's task list, then close and reopen this dialog "
                                             "for the current server.")
                                        : tr("The server session changed. The inputs have been kept. Close and reopen "
                                             "this dialog before adding "
                                             "torrents to the current server."));
                updateControls();
            });
    connect(connection, &Connection::synchronized, this,
            [this]
            {
                if (m_sameSession)
                    m_tags->setAvailableTags(m_connection->store()->tags());
                updateLocationPreview();
                if (!m_result || !m_sameSession)
                    return;
                for (const QString &id : m_result->addedTorrentIDs)
                {
                    if (m_connection->store()->torrents().contains(id) && !m_observedIDs.contains(id))
                        m_observedIDs.append(id);
                }
                showResult();
            });
    updateServerDefaults();
    updateControls();
}

Remote::AddTorrentDialog::~AddTorrentDialog() = default;

void Remote::AddTorrentDialog::loadServerDefaults()
{
    const auto &profile = m_connection->profile();
    if (isVisible() && m_sameSession && !m_serverDefaultsRequestID
        && (m_connection->state() == Connection::State::Connected) && profile
        && profile->endpoint(Operation::Preferences))
    {
        m_serverDefaultsRequestID = m_connection->readPreferences();
        updateServerDefaults();
    }
}

void Remote::AddTorrentDialog::updateServerDefaults()
{
    const auto defaultText = [this](const QString &value)
    {
        if (!value.isEmpty())
            return value;
        return m_serverDefaultsRequestID ? tr("Reading server defaults…") : tr("Server default unavailable");
    };
    QJsonValue stopped = m_serverDefaults.value(u"add_stopped_enabled"_s);
    for (const QString &key : {u"add_paused_enabled"_s, u"start_paused"_s})
    {
        if (!stopped.isBool())
            stopped = m_serverDefaults.value(key);
    }
    m_addState->setItemText(0, defaultText(stopped.isBool() ? m_addState->itemText(stopped.toBool() ? 1 : 2) : QString()));
    m_contentLayout->setItemText(0, defaultText(contentLayoutText(m_serverDefaults.value(u"torrent_content_layout"_s).toString())));
    m_stopCondition->setItemText(0, defaultText(stopConditionText(m_serverDefaults.value(u"torrent_stop_condition"_s).toString())));
    updateLocationPreview();
}

QString Remote::AddTorrentDialog::selectedCategory() const
{
    const QString text = m_category->currentText();
    if (m_category->currentData().toBool() && (text == m_category->itemText(m_category->currentIndex())))
        return {};
    return text.trimmed();
}

bool Remote::AddTorrentDialog::automaticManagement(const bool includeDownloadOverride) const
{
    const int management = m_automaticManagement->currentIndex();
    // Connection sends manual management when a path is overridden and no mode was selected.
    return (management == 2) || ((management == 0) && m_savePath->text().trimmed().isEmpty()
        && !(includeDownloadOverride && overridesDownloadPath()) && m_serverDefaults.value(u"auto_tmm_enabled"_s).toBool());
}

bool Remote::AddTorrentDialog::overridesDownloadPath() const
{
    const auto &profile = m_connection->profile();
    return (m_automaticManagement->currentIndex() != 2) && m_downloadPathMode->currentData().isValid()
        && profile && profile->supports(Feature::ExplicitTorrentDownloadPath);
}

bool Remote::AddTorrentDialog::usesCategoryPaths(const bool automatic) const
{
    return !selectedCategory().isEmpty() && (automatic
        || m_serverDefaults.value(u"use_category_paths_in_manual_mode"_s).toBool());
}

Remote::AddTorrentDialog::Location Remote::AddTorrentDialog::saveLocation() const
{
    const QString path = (m_automaticManagement->currentIndex() == 2) ? QString() : m_savePath->text().trimmed();
    if (isAbsoluteServerPath(path))
        return {path};

    QString base = m_serverDefaults.value(u"save_path"_s).toString();
    const bool fromCategory = usesCategoryPaths(automaticManagement());
    if (fromCategory)
    {
        // An implicit subcategory inherits its parent's path. An explicit
        // relative category path is rooted at the server's default save path.
        QString suffix;
        const auto &categories = m_connection->store()->categories();
        for (QString category = selectedCategory(); !category.isEmpty(); category = parentCategory(category))
        {
            const QString configured = categories.value(category).toObject().value(u"savePath"_s).toString();
            if (!configured.isEmpty())
            {
                base = joinServerPath(base, configured);
                break;
            }
            suffix = joinServerPath(categoryFolder(category), suffix);
        }
        base = joinServerPath(base, suffix);
    }
    return {joinServerPath(base, path), fromCategory};
}

std::optional<Remote::AddTorrentDialog::Location> Remote::AddTorrentDialog::downloadLocation(const bool includeOverride) const
{
    const bool manualOverride = includeOverride && overridesDownloadPath();
    const bool automatic = automaticManagement(includeOverride);
    const QString path = manualOverride ? m_downloadPath->text().trimmed() : QString();
    if (manualOverride && !m_downloadPathMode->currentData().toBool())
        return Location {};
    if (isAbsoluteServerPath(path))
        return Location {path};

    const QString base = m_serverDefaults.value(u"temp_path"_s).toString();
    const QJsonValue enabled = m_serverDefaults.value(u"temp_path_enabled"_s);
    if (!automatic && !manualOverride)
    {
        if (!enabled.isBool())
            return std::nullopt;
        if (!enabled.toBool())
            return Location {};
    }
    if (usesCategoryPaths(automatic))
    {
        const QString category = selectedCategory();
        const auto &categories = m_connection->store()->categories();
        const auto optionFor = [&categories](const QString &name)
        {
            return categories.value(name).toObject().value(u"download_path"_s);
        };
        QJsonValue option = enabled;
        bool configuredForCategory = false;
        for (QString name = category; !name.isEmpty(); name = parentCategory(name))
        {
            const QJsonValue configured = optionFor(name);
            if (configured.isString() || configured.isBool())
            {
                option = configured;
                configuredForCategory = true;
                break;
            }
        }
        if (automatic && option.isBool() && !option.toBool())
            return Location {QString(), configuredForCategory};
        if (option.isString() || option.toBool())
        {
            // Relative temporary paths build on the parent's temporary directory.
            QString folder = option.toString();
            if (folder.isEmpty())
                folder = categoryFolder(category);
            for (QString name = parentCategory(category); !name.isEmpty() && !isAbsoluteServerPath(folder);
                 name = parentCategory(name))
            {
                QString parent = optionFor(name).toString();
                if (parent.isEmpty())
                    parent = categoryFolder(name);
                folder = joinServerPath(parent, folder);
            }
            return Location {joinServerPath(joinServerPath(base, folder), path), true};
        }
    }
    if (automatic && enabled.isBool() && !enabled.toBool())
        return Location {};
    if (automatic && !enabled.isBool())
        return std::nullopt;
    if (base.isEmpty())
        return std::nullopt;
    return Location {joinServerPath(base, path)};
}

void Remote::AddTorrentDialog::updateLocationPreview()
{
    const QString unavailable = m_serverDefaultsRequestID ? tr("Reading server defaults…") : tr("Server default unavailable");
    const auto describe = [this, &unavailable](const Location &location)
    {
        if (!isAbsoluteServerPath(location.path))
            return unavailable;
        return location.fromCategory ? tr("%1 (category setting)").arg(location.path) : location.path;
    };
    const QJsonValue serverAutomatic = m_serverDefaults.value(u"auto_tmm_enabled"_s);
    QString management = unavailable;
    if (serverAutomatic.isBool())
    {
        const QString configured = m_automaticManagement->itemText(serverAutomatic.toBool() ? 2 : 1);
        management = configured;
        if ((m_automaticManagement->currentIndex() == 0) && serverAutomatic.toBool() && !automaticManagement())
            management = tr("Manual (path override)");
    }
    m_automaticManagement->setItemText(0, management);

    const bool automaticSelected = (m_automaticManagement->currentIndex() == 2);
    const QString enteredSavePath = m_savePath->text().trimmed();
    const Location save = saveLocation();
    const QString savePreview = describe(save);
    m_savePath->setPlaceholderText(savePreview);
    m_savePath->setToolTip(save.path);
    m_savePath->setVisible(!automaticSelected);
    m_browsePath->setVisible(!automaticSelected);
    const bool relativeSavePath = !enteredSavePath.isEmpty() && !isAbsoluteServerPath(enteredSavePath);
    m_savePathPreview->setVisible(automaticSelected || relativeSavePath);
    m_savePathPreview->setText(relativeSavePath && !automaticSelected && isAbsoluteServerPath(save.path) ? save.path : savePreview);
    m_savePathPreview->setToolTip(save.path);
    scheduleFreeSpaceQuery(save.path);

    const auto &profile = m_connection->profile();
    const bool canOverrideDownload = profile && profile->supports(Feature::ExplicitTorrentDownloadPath);
    const bool downloadOverride = overridesDownloadPath();
    const bool editDownload = downloadOverride && m_downloadPathMode->currentData().toBool();
    const auto download = downloadLocation();
    const auto inherited = downloadOverride ? downloadLocation(false) : download;
    QString mode = unavailable;
    if (inherited)
    {
        const QString state = inherited->path.isEmpty() ? tr("Disabled") : tr("Enabled");
        mode = inherited->fromCategory ? tr("%1 (category setting)").arg(state) : state;
    }
    m_downloadPathMode->setItemText(0, mode);
    m_downloadPathGroup->setVisible(canOverrideDownload || inherited.has_value());
    m_downloadPathMode->setVisible(canOverrideDownload && !automaticSelected);
    const QString enteredDownloadPath = m_downloadPath->text().trimmed();
    const bool relativeDownloadPath = editDownload && !enteredDownloadPath.isEmpty()
        && !isAbsoluteServerPath(enteredDownloadPath);
    const bool showModeInPreview = !canOverrideDownload || automaticSelected;
    m_downloadPathPreview->setVisible(relativeDownloadPath || (!downloadOverride
        && (showModeInPreview || (download && !download->path.isEmpty()))));
    m_downloadPathPreview->setText(download && !download->path.isEmpty()
        ? (relativeDownloadPath && isAbsoluteServerPath(download->path) ? download->path : describe(*download))
        : mode);
    m_downloadPathPreview->setToolTip(download ? download->path : QString());
}

void Remote::AddTorrentDialog::scheduleFreeSpaceQuery(QString path)
{
    const auto &profile = m_connection->profile();
    if (!isVisible() || !m_sameSession || m_finished || (m_connection->state() != Connection::State::Connected)
        || !profile || !profile->endpoint(Operation::FreeSpaceAtPath) || !isAbsoluteServerPath(path))
        path.clear();
    if (path == m_freeSpacePath)
        return;

    m_freeSpaceRequestID = 0;
    m_freeSpaceTimer.stop();
    m_freeSpacePath = path;
    m_freeSpace->setVisible(!path.isEmpty());
    m_freeSpace->setToolTip(path);
    if (!path.isEmpty())
    {
        m_freeSpace->setText(tr("Checking free space…"));
        m_freeSpaceTimer.start();
    }
}

void Remote::AddTorrentDialog::showFreeSpace(const qint64 bytes)
{
    m_freeSpaceRequestID = 0;
    m_freeSpace->setText((bytes < 0) ? tr("Free space unavailable")
        : tr("%1 free").arg(Remote::numberDateLocale().formattedDataSize(bytes)));
}

void Remote::AddTorrentDialog::setURLs(const QStringList &urls)
{
    if ((m_mode == Mode::URLs) && !m_inFlight && !m_finished)
        m_ui->textUrls->setPlainText(urls.join(u'\n'));
}

void Remote::AddTorrentDialog::setSearchSource(const QString &url, const QString &plugin)
{
    m_searchSource = true;
    m_downloader = plugin;
    setURLs({url});
    m_ui->textUrls->setReadOnly(true);
    if (auto *options = findChild<QToolButton *>(u"addTorrentOptionsButton"_s))
        options->setChecked(true);
}

QString Remote::AddTorrentDialog::metadataSource() const
{
    if (m_mode == Mode::Files)
        return (m_localFiles.size() == 1) ? m_localFiles.first() : QString();
    QString source;
    for (const QString &line : m_ui->textUrls->toPlainText().split(u'\n'))
    {
        if (line.trimmed().isEmpty())
            continue;
        const QString url = Remote::normalizeTorrentSource(line.trimmed());
        if (url.isEmpty() || (!source.isEmpty() && (url != source)))
            return {};
        source = url;
    }
    return source;
}

void Remote::AddTorrentDialog::previewMetadata()
{
    m_autoPreviewTimer.stop();
    const auto &profile = m_connection->profile();
    if (!m_sameSession || m_inFlight || m_finished || m_metadataBusy || m_metadataSaveRequestID ||
        (m_connection->state() != Connection::State::Connected) || !profile ||
        !profile->supports(Feature::TorrentMetadata))
        return;
    const QString source = metadataSource();
    if (source.isEmpty())
        return;
    stopMetadataPreview();
    m_metadataSource = source;
    m_metadataBusy = true;
    setMetadataStatus(tr("Reading torrent metadata on the remote server…"));
    updateControls();
    requestMetadata();
}

void Remote::AddTorrentDialog::requestMetadata()
{
    if (!m_metadataBusy || m_metadataRequestID || !m_sameSession ||
        (m_connection->state() != Connection::State::Connected))
        return;
    if (metadataSource() != m_metadataSource)
    {
        metadataInputChanged();
        return;
    }
    m_metadataIssuing = true;
    const quint64 id = (m_mode == Mode::Files) ? m_connection->parseTorrentMetadata(m_metadataSource)
                                               : m_connection->fetchTorrentMetadata(m_metadataSource, m_downloader);
    m_metadataIssuing = false;
    if (m_metadataBusy)
        m_metadataRequestID = id;
}

void Remote::AddTorrentDialog::setMetadataStatus(const QString &message)
{
    m_metadataStatus->setText(message);
    m_metadataStatus->setVisible(!message.isEmpty());
}

void Remote::AddTorrentDialog::stopMetadataPreview(const QString &message)
{
    m_metadataTimer.stop();
    m_autoPreviewTimer.stop();
    m_useFileSelection = false;
    m_contentRenames.clear();
    m_preview = {};
    m_metadataFileItems.clear();
    m_ui->infoGroup->hide();
    m_metadataRequestID = 0;
    m_metadataSaveRequestID = 0;
    m_metadataBusy = false;
    m_metadataSource.clear();
    m_metadataHash.clear();
    m_metadataDestination.clear();
    m_cachedSource.clear();
    if (m_metadataFiles)
    {
        m_metadataFiles->clear();
        m_metadataFiles->hide();
    }
    if (m_metadataDetails)
    {
        m_metadataDetails->clear();
        m_metadataDetails->hide();
    }
    if (m_metadataStatus)
        setMetadataStatus(message);
    updateControls();
}

void Remote::AddTorrentDialog::metadataInputChanged()
{
    m_autoPreviewTimer.stop();
    if (!m_metadataSource.isEmpty() && (metadataSource() != m_metadataSource))
        stopMetadataPreview();
    if (isVisible() && m_cachedSource.isEmpty() && !metadataSource().isEmpty())
        m_autoPreviewTimer.start();
    updateControls();
}

void Remote::AddTorrentDialog::showMetadata(const TorrentMetadata &metadata)
{
    const QSignalBlocker blocker(m_metadataFiles);
    m_preview = metadata;
    m_contentRenames.clear();
    const QLocale locale = Remote::numberDateLocale();
    m_metadataDetails->setText(metadata.name);
    m_metadataDetails->setCursorPosition(0);
    m_ui->labelSizeData->setText(locale.formattedDataSize(metadata.totalSize));
    m_ui->labelDateData->setText(locale.toString(
        QDateTime::fromSecsSinceEpoch(metadata.creationDate), QLocale::ShortFormat));
    m_ui->labelDate->setVisible(metadata.creationDate > 0);
    m_ui->labelDateData->setVisible(metadata.creationDate > 0);
    m_ui->labelInfohash1Data->setText(metadata.infoHashV1);
    m_ui->labelInfohash2Data->setText(metadata.infoHashV2);
    m_ui->labelInfohash1Data->setCursorPosition(0);
    m_ui->labelInfohash2Data->setCursorPosition(0);
    m_ui->labelInfohash1->setVisible(!metadata.infoHashV1.isEmpty());
    m_ui->labelInfohash1Data->setVisible(!metadata.infoHashV1.isEmpty());
    m_ui->labelInfohash2->setVisible(!metadata.infoHashV2.isEmpty());
    m_ui->labelInfohash2Data->setVisible(!metadata.infoHashV2.isEmpty());
    m_ui->labelCommentData->setText(metadata.comment);
    m_ui->labelComment->setVisible(!metadata.comment.isEmpty());
    m_ui->labelCommentData->setVisible(!metadata.comment.isEmpty());
    m_metadataDetails->show();
    m_ui->infoGroup->show();
    m_metadataFiles->clear();
    m_metadataFileItems.clear();
    QMap<QString, QTreeWidgetItem *> folders;
    for (qsizetype index = 0; index < metadata.files.size(); ++index)
    {
        const MetadataFile &file = metadata.files.at(index);
        const QStringList parts = file.path.split(u'/');
        QTreeWidgetItem *parent = nullptr;
        QString folderPath;
        for (int part = 0; part + 1 < parts.size(); ++part)
        {
            folderPath += parts.at(part) + u'/';
            if (!folders.contains(folderPath))
            {
                auto *folder = parent ? new QTreeWidgetItem(parent, {parts.at(part)})
                                      : new QTreeWidgetItem(m_metadataFiles, {parts.at(part)});
                folder->setFlags(folder->flags() | Qt::ItemIsAutoTristate | Qt::ItemIsUserCheckable);
                folder->setCheckState(0, Qt::Checked);
                setThemedIcon(folder, u"directory"_s);
                folders.insert(folderPath, folder);
            }
            parent = folders.value(folderPath);
        }
        const QStringList labels {parts.last(), locale.formattedDataSize(file.size)};
        auto *item = parent ? new QTreeWidgetItem(parent, labels) : new QTreeWidgetItem(m_metadataFiles, labels);
        m_metadataFileItems.append(item);
        setThemedIcon(item, u"fileicon"_s);
        item->setData(0, Qt::UserRole, index);
        item->setCheckState(0, Qt::Checked);
        item->setToolTip(0, file.path);
        item->setToolTip(1, QString::number(file.size));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        auto *priority = new QComboBox(m_metadataFiles);
        priority->setAccessibleName(tr("Priority for %1").arg(file.path));
        priority->addItem(tr("Normal"), 1);
        priority->addItem(tr("High"), 6);
        priority->addItem(tr("Maximum"), 7);
        item->setSizeHint(2, priority->sizeHint());
        m_metadataFiles->setItemWidget(item, 2, priority);
    }
    // A v2 task ID may be truncated to 40 digits. Use the full v2 hash so
    // the server parses it as v2, including for hybrid torrents.
    m_metadataHash = metadata.infoHashV2.isEmpty() ? metadata.infoHashV1 : metadata.infoHashV2;
    m_cachedSource = (m_mode == Mode::Files) ? m_metadataHash : m_metadataSource;
    m_useFileSelection = true;
    m_metadataFiles->expandAll();
    filterMetadataFiles();
    m_metadataFiles->show();
    setMetadataStatus({});
}

QString Remote::AddTorrentDialog::metadataItemPath(const QTreeWidgetItem *item) const
{
    QStringList parts;
    for (; item; item = item->parent())
        parts.prepend(item->text(0));
    return parts.join(u'/');
}

void Remote::AddTorrentDialog::renameMetadataItem()
{
    if (!m_renameContent->isEnabled())
        return;
    auto *item = m_metadataFiles->currentItem();
    if (!item)
        return;
    QInputDialog dialog(this);
    dialog.setObjectName(u"previewContentRenameDialog"_s);
    dialog.setWindowTitle(tr("Rename before adding"));
    dialog.setLabelText(tr("New file or folder name:"));
    dialog.setTextValue(item->text(0));
    connect(m_connection, &Connection::sessionReset, &dialog, &QDialog::reject);
    connect(m_connection, &Connection::stateChanged, &dialog, [&dialog](const Connection::State state)
    { if (state != Connection::State::Connected) dialog.reject(); });
    if (dialog.exec() != QDialog::Accepted || !m_renameContent->isEnabled())
        return;
    const QString name = dialog.textValue();
    if (name == item->text(0))
        return;
    const QString oldPath = metadataItemPath(item);
    const ContentRename rename {oldPath, oldPath.left(oldPath.lastIndexOf(u'/') + 1) + name,
        item->childCount() > 0};
    QStringList paths;
    for (const auto *file : std::as_const(m_metadataFileItems)) paths.append(metadataItemPath(file));
    if (!PreAddRenameJob::validName(name) || !PreAddRenameJob::applyRename(paths, rename))
    {
        setMetadataStatus(tr("Choose a unique file or folder name without path separators or reserved characters."));
        return;
    }
    m_contentRenames.append(rename);
    item->setText(0, name);
    for (auto *file : std::as_const(m_metadataFileItems)) file->setToolTip(0, metadataItemPath(file));
    if (m_addState->currentIndex() == 0) m_addState->setCurrentIndex(1);
    m_contentLayout->setCurrentIndex(m_contentLayout->findData(u"Original"_s));
    m_stopCondition->setCurrentIndex(m_stopCondition->findData(u"None"_s));
    m_seedMode->setChecked(false);
    setMetadataStatus({});
    filterMetadataFiles();
    updateControls();
}

void Remote::AddTorrentDialog::resetMetadataNames()
{
    if (!m_resetContentNames->isEnabled())
        return;
    // Rebuild only the preview; retain file selections and priorities by index.
    QList<Qt::CheckState> states;
    QList<int> priorities;
    for (auto *item : std::as_const(m_metadataFileItems))
    {
        states.append(item->checkState(0));
        priorities.append(qobject_cast<QComboBox *>(m_metadataFiles->itemWidget(item, 2))->currentData().toInt());
    }
    const TorrentMetadata metadata = m_preview;
    showMetadata(metadata);
    const QSignalBlocker blocker(m_metadataFiles);
    for (int index = 0; index < m_metadataFileItems.size(); ++index)
    {
        auto *item = m_metadataFileItems.at(index);
        item->setCheckState(0, states.at(index));
        auto *priority = qobject_cast<QComboBox *>(m_metadataFiles->itemWidget(item, 2));
        priority->setCurrentIndex(priority->findData(priorities.at(index)));
    }
    updateControls();
}

void Remote::AddTorrentDialog::saveMetadata()
{
    if (!m_saveMetadata->isEnabled() || (metadataSource() != m_metadataSource))
        return;
    const QString source = m_metadataSource;
    const QString hash = m_metadataHash;
    QFileDialog destination(this, tr("Save torrent metadata to this computer"), {}, tr("Torrent files (*.torrent)"));
    destination.setAcceptMode(QFileDialog::AcceptSave);
    destination.setDefaultSuffix(u"torrent"_s);
    destination.selectFile(hash + u".torrent");
    if ((destination.exec() != QDialog::Accepted) || !m_saveMetadata->isEnabled() || (source != m_metadataSource)
        || (hash != m_metadataHash) || (metadataSource() != source))
    {
        return;
    }

    m_metadataDestination = destination.selectedFiles().value(0);
    if (m_metadataDestination.isEmpty())
        return;
    setMetadataStatus(tr("Retrieving the .torrent file from the server…"));
    m_metadataSaveRequestID = m_connection->readBinaryResource(Operation::TorrentSaveMetadata, {{u"source"_s, hash}});
    updateControls();
}

void Remote::AddTorrentDialog::addLocalFiles(const QStringList &paths)
{
    if (m_mode != Mode::Files || paths.isEmpty() || m_inFlight || m_finished)
        return;
    for (const QString &path : paths)
    {
        const QString cleaned = path.trimmed();
        if (!cleaned.isEmpty() && !m_localFiles.contains(cleaned))
            m_localFiles.append(cleaned);
    }
    updateLocalFileList();
    metadataInputChanged();
}

void Remote::AddTorrentDialog::updateLocalFileList()
{
    if (!m_fileList)
        return;
    m_fileList->clear();
    for (const QString &path : std::as_const(m_localFiles))
    {
        const QFileInfo info(path);
        auto *item = new QListWidgetItem(info.fileName().isEmpty() ? path : info.fileName(), m_fileList);
        item->setData(Qt::UserRole, path);
        item->setToolTip(path);
    }
    if (m_fileCount)
        m_fileCount->setText(tr("%1 file(s) selected").arg(m_localFiles.size()));
    m_ui->textUrls->setPlainText(m_localFiles.join(u'\n'));
}

void Remote::AddTorrentDialog::accept()
{
    // Popup editing must not activate the dialog's Ctrl+Enter shortcuts.
    if (QApplication::activePopupWidget())
        return;
    if (m_inFlight || m_finished || m_metadataBusy || m_metadataSaveRequestID || !m_sameSession ||
        (m_connection->state() != Connection::State::Connected))
        return;
    QStringList urls;
    if (m_mode == Mode::URLs)
    {
        QSet<QString> seen;
        int lineNumber = 0;
        for (const QString &line : m_ui->textUrls->toPlainText().split(u'\n'))
        {
            ++lineNumber;
            const QString input = line.trimmed();
            if (input.isEmpty())
                continue;
            const QString url = Remote::normalizeTorrentSource(input);
            if (url.isEmpty())
            {
                showMessage(tr("Line %1 is not a valid HTTP(S) link, magnet link or info-hash.").arg(lineNumber));
                m_ui->textUrls->setFocus();
                return;
            }
            if (!seen.contains(url))
            {
                seen.insert(url);
                urls.append(url);
            }
        }
        if (urls.isEmpty())
        {
            showMessage(tr("Enter at least one torrent link or info-hash."));
            m_ui->textUrls->setFocus();
            return;
        }
    }
    else if (m_localFiles.isEmpty())
    {
        showMessage(tr("Add at least one .torrent file before uploading."));
        if (m_addFiles)
            m_addFiles->setFocus();
        return;
    }
    const auto &profile = m_connection->profile();
    const auto supports = [&profile](const Feature feature) { return profile && profile->supports(feature); };
    AddTorrentOptions options;
    options.downloader = m_downloader;
    if (m_addState->isEnabled() && m_addState->currentData().isValid())
        options.stopped = m_addState->currentData().toBool();
    options.forced = m_addState->isEnabled() && supports(Feature::AddForced) && (m_addState->currentIndex() == 3);
    if (m_options->isEnabled())
    {
        // Gate individual fields by protocol support, not effective visibility:
        // the URL dialog can collapse the entire options panel.
        if (m_category->isEnabled() && supports(Feature::AddCategory))
            options.category = selectedCategory();
        if (m_tags->isEnabled() && supports(Feature::AddTorrentTags))
            options.tags = m_tags->tags();
        if (m_automaticManagement->isEnabled() && m_automaticManagement->currentIndex() > 0)
            options.automaticManagement = m_automaticManagement->currentIndex() == 2;
        if (m_rename->isEnabled() && supports(Feature::AddRename))
            options.rename = m_rename->text().trimmed();
        if (m_contentLayout->isEnabled() && supports(Feature::AddContentLayout))
            options.contentLayout = m_contentLayout->currentData().toString();
        if (m_stopCondition->isEnabled() && supports(Feature::AddStopCondition))
            options.stopCondition = m_stopCondition->currentData().toString();
        const bool v2 = profile && (profile->family() == APIFamily::V2);
        options.sequentialDownload = v2 && m_sequential->isEnabled() && m_sequential->isChecked();
        options.firstLastPiecePriority = v2 && m_firstLast->isEnabled() && m_firstLast->isChecked();
        options.seedMode = (m_mode == Mode::Files) && m_seedMode->isEnabled() && m_seedMode->isChecked()
            && profile && (supports(Feature::AddSeedMode) || profile->supportsLegacy(LegacyFeature::AddSkipChecking));
        options.addToTopOfQueue = supports(Feature::AddQueueTop) && m_queueTop->isEnabled() && m_queueTop->isChecked();
    }
    if (m_downloadPathMode->isEnabled() && m_downloadPathMode->currentData().isValid())
    {
        options.useDownloadPath = m_downloadPathMode->currentData().toBool();
        if (*options.useDownloadPath)
        {
            options.downloadPath = m_downloadPath->text().trimmed();
            if (options.downloadPath.isEmpty())
            {
                showMessage(tr("Enter a temporary download path on the server."));
                m_downloadPath->setFocus();
                return;
            }
        }
    }
    QStringList localFiles = m_localFiles;
    if (m_useFileSelection)
    {
        if (m_cachedSource.isEmpty() || (metadataSource() != m_metadataSource))
        {
            showMessage(tr("Preview one source again before adding with file selection."));
            return;
        }
        options.filePriorities.fill(0, m_metadataFileItems.size());
        for (int row = 0; row < m_metadataFileItems.size(); ++row)
        {
            const QTreeWidgetItem *item = m_metadataFileItems.at(row);
            const auto *priority =
                qobject_cast<QComboBox *>(m_metadataFiles->itemWidget(m_metadataFileItems.at(row), 2));
            const int index = item->data(0, Qt::UserRole).toInt();
            options.filePriorities[index] = (item->checkState(0) == Qt::Checked) ? priority->currentData().toInt() : 0;
        }
        if (!options.filePriorities.contains(1) && !options.filePriorities.contains(6) &&
            !options.filePriorities.contains(7))
        {
            showMessage(tr("Select at least one file to download."));
            return;
        }
        urls = {m_cachedSource};
        localFiles.clear();
    }
    m_inFlight = true;
    m_metadataTimer.stop();
    m_autoPreviewTimer.stop();
    m_metadataRequestID = 0;
    // The server may consume cached metadata even when adding fails. Never fall back or replay.
    m_cachedSource.clear();
    m_interruptedRequest = false;
    m_issuing = true;
    m_result.reset();
    m_observedIDs.clear();
    m_completionNote.clear();
    showMessage(tr("Waiting for the remote server to respond…"));
    updateControls();
    if (!m_contentRenames.isEmpty())
    {
        m_issuing = false;
        m_renameJob = new PreAddRenameJob(m_connection, this);
        auto *job = m_renameJob;
        connect(job, &PreAddRenameJob::finished, this, [this, job](bool, const QString &message)
        {
            if (job != m_renameJob)
                return;
            m_inFlight = false;
            m_finished = true;
            m_result = job->result();
            m_completionNote = message;
            m_renameJob = nullptr;
            if (m_result) showResult(); else showMessage(message);
            job->deleteLater();
            updateControls();
        });
        showMessage(tr("Adding stopped, then verifying the requested names before any start request…"));
        job->start(m_metadataHash,
            m_automaticManagement->currentIndex() == 2 ? QString() : m_savePath->text().trimmed(),
            options, m_preview, m_contentRenames);
        return;
    }
    const quint64 id = m_connection->addTorrents(
        urls, localFiles, m_automaticManagement->currentIndex() == 2 ? QString() : m_savePath->text().trimmed(),
        options);
    m_issuing = false;
    // Preflight failures may be emitted synchronously by Connection.
    if (m_inFlight)
        m_requestID = id;
}

void Remote::AddTorrentDialog::reject()
{
    if (!m_inFlight)
    {
        stopMetadataPreview();
        QDialog::reject();
    }
}

void Remote::AddTorrentDialog::closeEvent(QCloseEvent *event)
{
    if (m_inFlight)
        event->ignore();
    else
    {
        stopMetadataPreview();
        QDialog::closeEvent(event);
    }
}

void Remote::AddTorrentDialog::updateControls()
{
    const QPoint center = frameGeometry().center();
    const bool editable = !m_inFlight && !m_finished;
    const bool fileMode = (m_mode == Mode::Files);
    m_ui->textUrls->setReadOnly(!editable || fileMode || m_searchSource);
    if (m_fileList)
        m_fileList->setEnabled(editable);
    if (m_addFiles)
        m_addFiles->setEnabled(editable && m_sameSession && (m_connection->state() == Connection::State::Connected));
    if (m_removeFiles)
        m_removeFiles->setEnabled(editable && m_fileList && !m_fileList->selectedItems().isEmpty());
    m_options->setEnabled(editable);
    const auto &profile = m_connection->profile();
    const bool connected = m_sameSession && (m_connection->state() == Connection::State::Connected);
    const bool canSetAddState = profile && ((profile->family() == APIFamily::V2)
        || profile->supportsLegacy(LegacyFeature::AddPaused));
    m_addState->setEnabled(editable && connected && canSetAddState);
    m_category->setEnabled(editable && connected && profile && profile->supports(Feature::AddCategory));
    m_rename->setEnabled(editable && connected && profile && profile->supports(Feature::AddRename));
    m_tags->setEnabled(editable && connected && profile && profile->supports(Feature::AddTorrentTags));
    const bool selectionSupported = profile && profile->supports(Feature::TorrentMetadata);
    const bool showCompatibility = fileMode && connected && profile && !selectionSupported;
    if (showCompatibility)
    {
        m_ui->torrentMetadataCompatibility->setText(
            tr("File preview requires WebAPI %1 or later (server: %2).")
                .arg(APIProfile::minimumTorrentMetadataAPIVersion().toString(), m_connection->apiVersion()));
    }
    m_ui->torrentMetadataCompatibility->setVisible(showCompatibility);
    const bool selecting = m_useFileSelection;
    const bool renaming = !m_contentRenames.isEmpty();
    if (auto *model = qobject_cast<QStandardItemModel *>(m_addState->model()))
        model->item(0)->setEnabled(!renaming);
    if (renaming && m_addState->currentIndex() == 0)
        m_addState->setCurrentIndex(1);
    const bool canRename = profile && profile->supports(Feature::PreAddContentRename);
    m_renameContent->setVisible(selecting);
    m_resetContentNames->setVisible(selecting);
    m_renameContent->setEnabled(canRename && editable && connected && selecting
        && !m_cachedSource.isEmpty() && m_metadataFiles->currentItem());
    m_resetContentNames->setEnabled(editable && connected && renaming);
    m_renameNotice->setVisible(selecting);
    m_renameNotice->setText(!canRename
        ? tr("Renaming before submission requires WebAPI 2.14.0 or later. Older servers can rename supported content after adding.")
        : tr("Select a file or folder and press F2 to rename it. Renamed content uses Original layout: add stopped, verify names, then apply the selected start state. Failure leaves the result for inspection; existing tasks are not renamed."));
    m_contentLayout->setEnabled(editable && !renaming && profile && profile->supports(Feature::AddContentLayout));
    m_seedMode->setEnabled(editable && !renaming && fileMode && profile
        && (profile->supports(Feature::AddSeedMode) || profile->supportsLegacy(LegacyFeature::AddSkipChecking)));
    m_stopCondition->setEnabled(editable && m_addState->currentIndex() != 1 && profile &&
                                profile->supports(Feature::AddStopCondition) && !renaming);
    m_ui->stopConditionLabel->setEnabled(m_stopCondition->isEnabled());
    const bool automatic = m_automaticManagement->currentIndex() == 2;
    const bool canSetSavePath = profile && profile->supports(Feature::ExplicitAddSavePath);
    const bool canSetDownloadPath = profile && profile->supports(Feature::ExplicitTorrentDownloadPath);
    const bool canBrowse = connected && RemotePathDialog::isSupported(m_connection);
    m_savePath->setEnabled(canSetSavePath && !automatic);
    m_savePath->setReadOnly(!editable);
    m_browsePath->setEnabled(editable && m_savePath->isEnabled() && canBrowse);
    m_downloadPathMode->setEnabled(canSetDownloadPath && editable && connected && !automatic);
    const bool customDownloadPath = overridesDownloadPath() && m_downloadPathMode->currentData().toBool();
    m_downloadPath->setEnabled(customDownloadPath && m_downloadPathMode->isEnabled());
    m_browseDownloadPath->setEnabled(m_downloadPath->isEnabled() && canBrowse);
    m_downloadPath->setVisible(customDownloadPath);
    m_browseDownloadPath->setVisible(customDownloadPath);
    m_automaticManagement->setEnabled(editable && canSetSavePath);
    m_ui->metadataActions->setVisible(selectionSupported && !metadataSource().isEmpty());
    m_ui->layoutWidget->setVisible(selecting);
    m_ui->buttonSelectAll->setEnabled(selecting && editable);
    m_ui->buttonSelectNone->setEnabled(selecting && editable);
    m_ui->progMetaLoading->setVisible(m_metadataBusy);

    m_metadataFiles->setEnabled(editable && connected && selecting && !m_cachedSource.isEmpty());
    m_metadataFiles->setColumnHidden(2, !selecting);
    {
        // setFlags emits itemChanged, which calls updateControls again. Only
        // user changes should trigger that signal while reflecting editability.
        const QSignalBlocker blocker(m_metadataFiles);
        for (int row = 0; row < m_metadataFileItems.size(); ++row)
        {
            QTreeWidgetItem *item = m_metadataFileItems.at(row);
            item->setFlags(selecting ? (item->flags() | Qt::ItemIsUserCheckable)
                                     : (item->flags() & ~Qt::ItemIsUserCheckable));
        }
    }
    const bool metadataIdle = !m_metadataBusy && !m_metadataSaveRequestID;
    m_previewMetadata->setEnabled(editable && metadataIdle && connected && selectionSupported && !metadataSource().isEmpty());
    const bool canSaveMetadata = !fileMode && profile && profile->endpoint(Operation::TorrentSaveMetadata);
    m_saveMetadata->setVisible(canSaveMetadata);
    m_saveMetadata->setEnabled(canSaveMetadata && editable && metadataIdle && connected && !m_metadataHash.isEmpty());
    if (m_stopMetadata)
        m_stopMetadata->setEnabled(m_metadataBusy);
    bool anyFile = false;
    for (int row = 0; row < m_metadataFileItems.size(); ++row)
        anyFile |= (m_metadataFileItems.at(row)->checkState(0) == Qt::Checked);
    m_ui->buttonBox->button(QDialogButtonBox::Ok)
        ->setEnabled(editable && metadataIdle && ((m_mode == Mode::URLs) || !m_localFiles.isEmpty()) && connected &&
                     (!selecting || (selectionSupported && !m_cachedSource.isEmpty() && anyFile)));
    m_ui->buttonBox->button(QDialogButtonBox::Cancel)->setEnabled(!m_inFlight);
    m_ui->buttonBox->button(QDialogButtonBox::Cancel)->setText(m_finished ? tr("Close") : tr("Cancel"));
    updateLocationPreview();
    updateDialogSize(center);
}

void Remote::AddTorrentDialog::updateDialogSize(const QPoint &center)
{
    QSize preferred(460, 640);
    if (m_mode == Mode::URLs)
    {
        if (m_ui->splitter->isHidden())
            preferred = m_urlEntrySize;
        else
            preferred = m_useFileSelection ? QSize(900, 720) : QSize(501, 610);
    }
    else if (m_useFileSelection)
        preferred = QSize(900, 680);

    if (preferred == m_preferredDialogSize)
        return;
    m_preferredDialogSize = preferred;

    if (m_placed && isVisible())
    {
        m_ui->AddNewTorrentDialogLayout->activate();
        placeDialog(this, preferred, center, screen());
        if (m_ui->layoutWidget->isVisible())
        {
            const int availableWidth = m_ui->splitter->width() - m_ui->splitter->handleWidth();
            const int scrollBarWidth = m_ui->scrollArea_2->verticalScrollBar()->sizeHint().width();
            const int optionsWidth = (std::max)(availableWidth * 2 / 5,
                m_ui->torrentoptionsFrame->minimumSizeHint().width() + scrollBarWidth);
            m_ui->splitter->setSizes({optionsWidth, (std::max)(1, availableWidth - optionsWidth)});
        }
    }
}

void Remote::AddTorrentDialog::showMessage(const QString &message)
{
    m_resultLabel->setText(message);
    m_resultLabel->show();
}

void Remote::AddTorrentDialog::showResult()
{
    if (!m_result)
        return;
    QStringList lines;
    if (!m_completionNote.isEmpty()) lines.append(m_completionNote);
    if (m_result->disposition == AddTorrentResult::Disposition::Unconfirmed)
    {
        lines.append(tr("The server response does not confirm the result. HTTP downloads may already be running. "
                        "Check the remote task list before adding these inputs again."));
    }
    else if (m_result->successCount && m_result->failureCount && m_result->pendingCount)
    {
        lines.append(tr("Server results — successful: %1; failed: %2; pending: %3.")
                         .arg(*m_result->successCount)
                         .arg(*m_result->failureCount)
                         .arg(*m_result->pendingCount));
        if (*m_result->pendingCount > 0)
            lines.append(tr("The server is still fetching or processing some inputs."));
        if (*m_result->failureCount > 0)
            lines.append(
                tr("Some inputs failed. The inputs have been kept; check the task list before adding any again."));
    }
    else
    {
        lines.append(tr("The server accepted the request. This response does not confirm that every input was added."));
    }
    if (!m_result->addedTorrentIDs.isEmpty() && m_sameSession)
    {
        lines.append(tr("Observed in a subsequent server synchronization: %1 of %2 returned task IDs.")
                         .arg(m_observedIDs.size())
                         .arg(m_result->addedTorrentIDs.size()));
    }
    else if (!m_sameSession)
    {
        lines.append(tr("The server session changed. Further task confirmation is unavailable for this request."));
    }

    m_locate->setVisible(!m_observedIDs.isEmpty() && m_sameSession);
    m_locate->setEnabled(m_connection->state() == Connection::State::Connected && m_sameSession);
    showMessage(lines.join(u'\n'));
}

void Remote::AddTorrentDialog::connectionInterrupted()
{
    if (!m_inFlight)
        return;
    m_requestID = 0;
    m_inFlight = false;
    m_interruptedRequest = true;
    showMessage(tr("The connection was interrupted. The result is unknown and the inputs have been kept. "
                   "Check the remote task list before submitting again. No automatic retry was made."));
}

void Remote::AddTorrentDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!m_placed)
    {
        const auto *owner = parentWidget() ? parentWidget()->window() : nullptr;
        const auto *targetScreen = owner ? owner->screen() : screen();
        const QPoint center = owner ? owner->frameGeometry().center() : targetScreen->availableGeometry().center();
        m_ui->AddNewTorrentDialogLayout->activate();
        placeDialog(this, m_preferredDialogSize, center, targetScreen);
        m_placed = true;
    }
    loadServerDefaults();
    updateLocationPreview();
    if (!metadataSource().isEmpty() && m_cachedSource.isEmpty())
        m_autoPreviewTimer.start();
}

void Remote::AddTorrentDialog::filterMetadataFiles()
{
    const QString filter = m_ui->fileFilter->text();
    const auto filterItem = [&filter](auto &&self, QTreeWidgetItem *item) -> bool
    {
        bool visible = item->toolTip(0).contains(filter, Qt::CaseInsensitive);
        for (int child = 0; child < item->childCount(); ++child)
            visible |= self(self, item->child(child));
        item->setHidden(!visible);
        return visible;
    };
    for (int row = 0; row < m_metadataFiles->topLevelItemCount(); ++row)
        filterItem(filterItem, m_metadataFiles->topLevelItem(row));
}
