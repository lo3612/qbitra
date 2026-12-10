// SPDX-FileCopyrightText: Copyright (C) 2022-2025 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream authorship retained from src/gui/properties/propertieswidget.cpp:
// Copyright (C) 2022-2025  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
// Changes copyright (C) 2026 lo3612 (Qbitra remote client rewrite)
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// Uses the official PropertiesWidget form and PropTabBar interaction.

#include "propertieswidget.h"
#include <QInputDialog>

#include <array>
#include <algorithm>
#include <utility>

#include <QBitArray>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QShortcut>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStringList>
#include <QTimer>
#include <QTreeView>

#include "connection.h"
#include "contentwidget.h"
#include "gui/filterpatternformatmenu.h"
#include "localization.h"
#include "peerlistmodel.h"
#include "peerlistwidget.h"
#include "peersadditiondialog.h"
#include "trackersadditiondialog.h"
#include "gui/lineedit.h"
#include "gui/properties/downloadedpiecesbar.h"
#include "gui/properties/pieceavailabilitybar.h"
#include "gui/properties/piecesbarinfo.h"
#include "gui/properties/proptabbar.h"
#include "gui/properties/speedplotview.h"
#include "gui/properties/speedwidget.h"
#include "gui/trackerlist/trackerlistcolumns.h"
#include "speedhistory.h"
#include "transferlistmodel.h"
#include "uitememanager.h"
#include "ui_propertieswidget.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    int systemTrackerRank(QString url)
    {
        url.remove(u'*');
        url.remove(u' ');
        url = url.toLower();
        if (url == u"[dht]") return 0;
        if (url == u"[pex]") return 1;
        if (url == u"[lsd]") return 2;
        return 3;
    }

    class TrackerSortProxy final : public QSortFilterProxyModel
    {
    public:
        explicit TrackerSortProxy(QObject *parent)
            : QSortFilterProxyModel(parent)
        {
            setSortRole(Qt::UserRole);
            setSortCaseSensitivity(Qt::CaseInsensitive);
        }

    protected:
        bool lessThan(const QModelIndex &left, const QModelIndex &right) const override
        {
            const int leftRank = systemTrackerRank(left.siblingAtColumn(0).data().toString());
            const int rightRank = systemTrackerRank(right.siblingAtColumn(0).data().toString());
            // Keep the official DHT/PeX/LSD order above real trackers for either sort order.
            if (leftRank != rightRank)
                return sortOrder() == Qt::AscendingOrder ? leftRank < rightRank : leftRank > rightRank;
            return QSortFilterProxyModel::lessThan(left, right);
        }
    };
}

Remote::PropertiesWidget::PropertiesWidget(Connection *connection, QWidget *parent)
    : QWidget(parent)
    , m_ui {std::make_unique<Ui::PropertiesWidget>()}
    , m_connection {connection}
    , m_tabBar {new PropTabBar}
    , m_trackers {new QTreeView(this)}
    , m_trackerModel {new QStandardItemModel(this)}
    , m_peers {new PeerListWidget(this)}
    , m_downloadedPieces {new DownloadedPiecesBar(this)}
    , m_piecesAvailability {new PieceAvailabilityBar(this)}
    , m_contentFilter {new LineEdit(this)}
    , m_speed {new SpeedWidget(this)}
    , m_speedHistory {new SpeedHistory(connection, this)}
{
    m_ui->setupUi(this);
    setObjectName(u"remotePropertiesWidget"_s);
#ifndef Q_OS_MACOS
    setAutoFillBackground(true);
#endif
    m_tabBar->setContentsMargins(0, 5, 0, 5);
    m_ui->verticalLayout->addLayout(m_tabBar);
    connect(m_tabBar, &PropTabBar::visibilityToggled, this, &PropertiesWidget::updateVisibility);
    connect(m_tabBar, &PropTabBar::tabChanged, this, [this](const int index)
    {
        m_requestID = 0; // Replies from a previous page must not update the new page.
        m_lastTab = index;
        m_ui->stackedProperties->setCurrentIndex(index);
        if (index == PropTabBar::SpeedTab)
            m_speed->plot()->setCurrentTime(m_speedHistory->nowMs());
        refresh();
    });
    m_speed->setObjectName(u"remoteSpeedWidget"_s);
    m_ui->speedLayout->addWidget(m_speed);
    // Global history is independent of selection, tab visibility and detail requests.
    connect(m_speedHistory, &SpeedHistory::sampleAdded, this, [this](const SpeedHistory::Sample &sample)
    {
        SpeedPlotView::TimestampedSample point;
        point.timestamp = sample.timestamp;
        point.breakBefore = sample.breakBefore;
        if (sample.payloadUpload)
        {
            point.data[SpeedPlotView::PAYLOAD_UP] = *sample.payloadUpload;
            point.valid[SpeedPlotView::PAYLOAD_UP] = true;
        }
        if (sample.payloadDownload)
        {
            point.data[SpeedPlotView::PAYLOAD_DOWN] = *sample.payloadDownload;
            point.valid[SpeedPlotView::PAYLOAD_DOWN] = true;
        }
        m_speed->plot()->appendSample(point, m_speedHistory->samples().front().timestamp, m_speedHistory->nowMs());
    });
    connect(m_speedHistory, &SpeedHistory::cleared, this, [this]
    {
        m_speed->plot()->setSamples({}, m_speedHistory->nowMs());
    });
    auto *speedClock = new QTimer(this);
    speedClock->setInterval(1000);
    connect(speedClock, &QTimer::timeout, this, [this]
    {
        m_speed->plot()->setCurrentTime(m_speedHistory->nowMs());
    });
    speedClock->start();
    m_ui->vBoxLayoutPeerPage->addWidget(m_peers);
    connect(m_peers, &PeerListWidget::addPeersRequested, this, &PropertiesWidget::addPeers);
    connect(m_peers, &PeerListWidget::banPeersRequested, this, &PropertiesWidget::banSelectedPeers);
    connect(m_peers->selectionModel(), &QItemSelectionModel::selectionChanged, this, &PropertiesWidget::updatePeerActions);
    m_contentFilter->setPlaceholderText(tr("Filter files..."));
    m_contentFilter->setFixedWidth(300);
    m_contentFilter->setObjectName(u"remoteContentFilter"_s);
    m_ui->contentFilterLayout->insertWidget(3, m_contentFilter);
    m_ui->filesList->bindConnection(connection);
    const auto filterFiles = [this]
    {
        m_ui->filesList->setFilterPattern(m_contentFilter->text(), static_cast<FilterPatternFormat>(m_filterFormat));
    };
    connect(m_contentFilter, &LineEdit::textUpdated, this, filterFiles);
    m_contentFilter->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_contentFilter, &QWidget::customContextMenuRequested, this, [this, filterFiles](const QPoint &point)
    {
        auto *menu = m_contentFilter->createStandardContextMenu();
        auto *formats = new FilterPatternFormatMenu(static_cast<FilterPatternFormat>(m_filterFormat), menu);
        connect(formats, &FilterPatternFormatMenu::patternFormatChanged, menu, [this, filterFiles](const FilterPatternFormat format)
        {
            m_filterFormat = static_cast<int>(format);
            filterFiles();
        });
        menu->addSeparator();
        menu->addMenu(formats);
        menu->exec(m_contentFilter->mapToGlobal(point));
        delete menu;
    });
    connect(m_ui->selectAllButton, &QPushButton::clicked, m_ui->filesList, &ContentWidget::checkAll);
    connect(m_ui->selectNoneButton, &QPushButton::clicked, m_ui->filesList, &ContentWidget::checkNone);
    connect(m_ui->filesList, &ContentWidget::writeAvailabilityChanged, this, [this](const bool writable)
    {
        m_ui->selectAllButton->setEnabled(writable);
        m_ui->selectNoneButton->setEnabled(writable);
    });
    m_ui->selectAllButton->setEnabled(false);
    m_ui->selectNoneButton->setEnabled(false);
    connect(m_ui->filesList, &ContentWidget::errorOccurred, this, &PropertiesWidget::errorOccurred);
    connect(m_ui->filesList, &ContentWidget::refreshRequested, this, [this]
    {
        m_piecesFilesRequested = false;
        m_piecesFilesRequestObsolete = (m_piecesFilesRequestID != 0);
        m_piecesFiles = {};
        updatePiecesBar();
        m_requestID = 0;
        refresh();
    });
    setThemedIcon(m_ui->trackerUpButton, u"go-up"_s);
    m_ui->trackerUpButton->setIconSize({16, 16});
    setThemedIcon(m_ui->trackerDownButton, u"go-down"_s);
    m_ui->trackerDownButton->setIconSize({16, 16});
    connect(m_ui->trackerUpButton, &QPushButton::clicked, this, [this] { moveSelectedTrackerTiers(-1); });
    connect(m_ui->trackerDownButton, &QPushButton::clicked, this, [this] { moveSelectedTrackerTiers(1); });
    // Downloaded pieces bar: same widget, geometry and placement as the official GUI.
    constexpr int barHeight = 18;
    m_ui->tempProgressBarArea->setVisible(false);
    m_ui->groupBarLayout->addWidget(m_downloadedPieces, 0, 1);
    m_downloadedPieces->setObjectName(u"remoteDownloadedPiecesBar"_s);
    m_downloadedPieces->setFixedHeight(barHeight);
    m_downloadedPieces->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // Pieces availability bar: same widget, geometry and placement as the official GUI.
    m_ui->tempAvailabilityBarArea->setVisible(false);
    m_ui->groupBarLayout->addWidget(m_piecesAvailability, 1, 1);
    m_piecesAvailability->setObjectName(u"remotePiecesAvailabilityBar"_s);
    m_piecesAvailability->setFixedHeight(barHeight);
    m_piecesAvailability->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_piecesAvailability->setVisible(false);
    const QString availabilityNote = tr("Per-piece availability needs qBittorrent 5.2.0 "
        "(WebAPI 2.15.1) or later. Older servers only report the average availability.");
    m_ui->labelPiecesAvailability->setToolTip(availabilityNote);
    m_ui->labelAverageAvailabilityVal->setToolTip(availabilityNote);
    m_ui->labelSavePathVal->setToolTip(tr("This path belongs to the remote server."));
    m_ui->labelCommentVal->setTextFormat(Qt::PlainText);
    m_trackers->setObjectName(u"remoteTrackerList"_s);
    m_trackerModel->setColumnCount(TrackerListColumns::COL_COUNT);
    const std::array<const char *, TrackerListColumns::COL_COUNT> names {
        "URL/Announce Endpoint", "Tier", "BT Protocol", "Status", "Peers", "Seeds", "Leeches",
        "Times Downloaded", "Message", "Next Announce", "Min Announce"
    };
    for (int column = 0; column < static_cast<int>(names.size()); ++column)
        m_trackerModel->setHeaderData(column, Qt::Horizontal, QCoreApplication::translate("TrackerListModel", names.at(column)));
    m_trackerModel->setSortRole(Qt::UserRole);
    auto *trackerProxy = new TrackerSortProxy(this);
    trackerProxy->setSourceModel(m_trackerModel);
    m_trackers->setModel(trackerProxy);
    m_trackers->setAllColumnsShowFocus(true);
    m_trackers->setUniformRowHeights(true);
    m_trackers->setExpandsOnDoubleClick(false);
    m_trackers->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_trackers->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_trackers->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_trackers->setSortingEnabled(true);
    m_trackers->sortByColumn(TrackerListColumns::COL_URL, Qt::AscendingOrder);
    m_trackers->header()->setFirstSectionMovable(true);
    m_trackers->header()->setSectionsMovable(true);
    m_trackers->header()->setStretchLastSection(false);
    m_trackers->setColumnWidth(TrackerListColumns::COL_URL, 250);
    m_ui->hBoxLayoutTrackers->insertWidget(0, m_trackers);
    m_trackers->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_trackers, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        QMenu menu(this);
        const quint64 generation = m_trackerContextGeneration;
        const bool writable = trackerContextAvailable() && !m_trackerDialogOpen
            && !m_trackerCommandID && m_tierEdits.isEmpty();
        const bool editing = writable && trackerWriteAllowed(Feature::EditTracker);
        const bool removing = writable && trackerWriteAllowed(Feature::RemoveTrackers);
        const QStringList urls = selectedTrackerURLs();
        auto *add = menu.addAction(tr("Add trackers..."));
        setThemedIcon(add, u"list-add"_s);
        add->setEnabled(writable);
        auto *edit = menu.addAction(tr("Edit tracker URL..."));
        setThemedIcon(edit, u"edit-rename"_s);
        edit->setEnabled(editing && !urls.isEmpty());
        auto *remove = menu.addAction(tr("Remove tracker"));
        setThemedIcon(remove, u"edit-clear"_s);
        remove->setEnabled(removing && !urls.isEmpty());
        auto *copy = menu.addAction(tr("Copy tracker URL"));
        setThemedIcon(copy, u"edit-copy"_s);
        copy->setEnabled(!urls.isEmpty());
        auto *announceAll = menu.addAction(tr("Force reannounce to all trackers"));
        announceAll->setEnabled(writable && m_connection->profile()->endpoint(Operation::Reannounce).has_value());
        auto *announceSelected = menu.addAction(tr("Force reannounce to selected trackers"));
        announceSelected->setEnabled(announceAll->isEnabled() && !urls.isEmpty()
            && m_connection->profile()->apiVersion() >= QVersionNumber(2, 16, 2));
        const QAction *chosen = menu.exec(m_trackers->viewport()->mapToGlobal(point));
        if ((generation != m_trackerContextGeneration) || (selectedTrackerURLs() != urls))
            return;
        if (chosen == add) addTrackers();
        else if (chosen == edit) editSelectedTracker();
        else if (chosen == remove) removeSelectedTrackers();
        else if (chosen == copy) copyTrackerURLs();
        else if (chosen == announceAll) reannounceTrackers(false);
        else if (chosen == announceSelected) reannounceTrackers(true);
    });
    // The official tracker list opens the URL editor on double click as well.
    connect(m_trackers, &QAbstractItemView::doubleClicked, this, &PropertiesWidget::editSelectedTracker);
    connect(m_trackers->selectionModel(), &QItemSelectionModel::selectionChanged, this, &PropertiesWidget::updateTrackerActions);
    auto *copyTrackers = new QShortcut(QKeySequence::Copy, m_trackers);
    copyTrackers->setContext(Qt::WidgetShortcut);
    connect(copyTrackers, &QShortcut::activated, this, &PropertiesWidget::copyTrackerURLs);
    auto *copySeeds = new QShortcut(QKeySequence::Copy, m_ui->listWebSeeds);
    copySeeds->setContext(Qt::WidgetShortcut);
    connect(copySeeds, &QShortcut::activated, this, &PropertiesWidget::copyWebSeedURLs);
    connect(m_ui->listWebSeeds, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        QMenu menu(this);
        auto *copy = menu.addAction(tr("Copy web seed URL"), this, &PropertiesWidget::copyWebSeedURLs);
        copy->setEnabled(!m_ui->listWebSeeds->selectedItems().isEmpty());
        const auto &profile = m_connection->profile();
        const bool writable = trackerContextAvailable() && !m_trackerCommandID && !m_trackerDialogOpen
            && profile && profile->endpoint(Operation::AddWebSeeds);
        auto *add = menu.addAction(tr("Add HTTP sources…"), this, [this] { editWebSeeds(Operation::AddWebSeeds); });
        add->setEnabled(writable);
        auto *edit = menu.addAction(tr("Edit HTTP source…"), this, [this] { editWebSeeds(Operation::EditWebSeed); });
        edit->setEnabled(writable && m_ui->listWebSeeds->selectedItems().size() == 1);
        auto *remove = menu.addAction(tr("Remove HTTP sources"), this, [this] { editWebSeeds(Operation::RemoveWebSeeds); });
        remove->setEnabled(writable && !m_ui->listWebSeeds->selectedItems().isEmpty());
        menu.exec(m_ui->listWebSeeds->viewport()->mapToGlobal(point));
    });
    connect(connection, &Connection::torrentDetailsReceived, this, [this](const quint64 id, const QJsonValue &value)
    {
        if (m_pieceRequestID && (id == m_pieceRequestID))
        {
            m_pieceRequestID = 0;
            m_pieceStates = value.toArray();
            updatePiecesBar();
            return;
        }
        if (m_piecesFilesRequestID && (id == m_piecesFilesRequestID))
        {
            m_piecesFilesRequestID = 0;
            if (m_piecesFilesRequestObsolete)
            {
                m_piecesFilesRequestObsolete = false;
                return;
            }
            m_piecesFiles = value.toArray();
            // Metadata can arrive later. Retry an empty layout only after another properties snapshot.
            m_piecesFilesRequested = !m_piecesFiles.isEmpty();
            updatePiecesBar();
            return;
        }
        if (m_availabilityRequestID && (id == m_availabilityRequestID))
        {
            m_availabilityRequestID = 0;
            updateAvailabilityBar(value.toArray());
            return;
        }
        if (id != m_requestID)
            return;
        m_requestID = 0;
        setToolTip({});
        if (m_resource == Operation::TorrentProperties)
        {
            m_properties = value.toObject(); // Properties replies are full snapshots, not sync deltas.
            displayGeneral();
            requestPieces();
        }
        else if (m_resource == Operation::TorrentTrackers)
            displayTrackers(value.toArray());
        else if (m_resource == Operation::TorrentPeers)
        {
            if (!m_peers->peerModel()->apply(value.toObject()))
            {
                const QString message = tr("Cannot read peers: the server returned invalid synchronization data.");
                setToolTip(message);
                emit errorOccurred(message);
                return;
            }
            m_peers->updateCountryVisibility();
        }
        else if (m_resource == Operation::TorrentFiles)
        {
            if (!m_ui->filesList->applySnapshot(value.toArray()))
            {
                emit errorOccurred(tr("Cannot read content: the server returned invalid file IDs or names."));
                return;
            }
            // Content readback includes renamed paths and supersedes any earlier layout request.
            m_piecesFilesRequestObsolete = (m_piecesFilesRequestID != 0);
            m_piecesFiles = value.toArray();
            m_piecesFilesRequested = !m_piecesFiles.isEmpty();
            updatePiecesBar();
        }
        else
        {
            const auto selected = m_ui->listWebSeeds->selectedItems();
            QStringList selectedURLs;
            for (const auto *item : selected)
                selectedURLs.append(item->text());
            m_ui->listWebSeeds->clear();
            for (const QJsonValue &entry : value.toArray())
            {
                const QJsonValue url = entry.toObject().value(u"url"_s);
                if (url.isString())
                {
                    auto *item = new QListWidgetItem(url.toString(), m_ui->listWebSeeds);
                    item->setSelected(selectedURLs.contains(item->text()));
                }
            }
        }
        updatePeerActions();
        emit detailsUpdated();
    });
    connect(connection, &Connection::torrentDetailsFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (m_pieceRequestID && (id == m_pieceRequestID))
        {
            // The piece map is supplementary: a failure must not disable the details page.
            m_pieceRequestID = 0;
            m_pieceStates = {};
            updatePiecesBar();
            return;
        }
        if (m_piecesFilesRequestID && (id == m_piecesFilesRequestID))
        {
            m_piecesFilesRequestID = 0;
            if (m_piecesFilesRequestObsolete)
            {
                m_piecesFilesRequestObsolete = false;
                return;
            }
            m_piecesFilesRequested = false; // Allow the layout request to be retried.
            m_piecesFiles = {};
            updatePiecesBar();
            return;
        }
        if (m_availabilityRequestID && (id == m_availabilityRequestID))
        {
            // Availability is supplementary: keep the details page and the average value usable.
            m_availabilityRequestID = 0;
            updateAvailabilityBar(QJsonArray {});
            return;
        }
        if (id != m_requestID)
            return;
        m_requestID = 0;
        setToolTip(message);
        emit errorOccurred(message);
    });
    connect(connection, &Connection::synchronized, this, &PropertiesWidget::refresh);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        m_pieceRequestID = 0;
        m_piecesFilesRequestID = 0;
        m_availabilityRequestID = 0;
        m_requestID = 0;
        if (state == Connection::State::Connected)
            refresh();
        else
        {
            invalidateTrackerContext();
            m_piecesFilesRequested = false;
            ++m_peerContextGeneration;
            m_peerCommandID = 0;
            m_peers->peerModel()->clear(); // A new session needs its own initial peer snapshot and rid.
            setToolTip(tr("WebAPI connection unavailable. Details may be cached."));
        }
        updateTrackerActions();
        updatePeerActions();
    });
    connect(connection, &Connection::sessionReset, this, [this]
    {
        invalidateTrackerContext();
        ++m_peerContextGeneration;
        m_peerCommandID = 0;
        updatePeerActions();
    });
    connect(connection, &Connection::peerAddFinished, this, [this](const quint64 id, const int added, const int failed)
    {
        if (!m_peerCommandID || (id != m_peerCommandID))
            return;
        m_peerCommandID = 0;
        updatePeerActions();
        if (m_peerCommandGeneration == m_peerContextGeneration)
        {
            emit messageReceived(tr("The server accepted %1 peer(s); %2 could not be added. Peer connections appear after synchronization.")
                .arg(added).arg(failed));
        }
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_peerCommandID || (id != m_peerCommandID))
            return;
        m_peerCommandID = 0;
        updatePeerActions();
        if (m_peerCommandGeneration == m_peerContextGeneration)
            emit messageReceived(tr("The server accepted the ban request. Peer state updates after synchronization."));
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_peerCommandID || (id != m_peerCommandID))
            return;
        m_peerCommandID = 0;
        updatePeerActions();
        if (m_peerCommandGeneration == m_peerContextGeneration)
            emit errorOccurred(message);
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_trackerCommandID || (id != m_trackerCommandID)
            || (m_trackerCommandGeneration != m_trackerContextGeneration))
            return;
        m_trackerCommandID = 0;
        // Keep the remaining tier moves ordered: the server rewrites the whole tracker list per call.
        if (!m_tierEdits.isEmpty())
        {
            sendNextTierEdit();
            return;
        }
        updateTrackerActions();
        m_requestID = 0;
        refresh();
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_trackerCommandID || (id != m_trackerCommandID)
            || (m_trackerCommandGeneration != m_trackerContextGeneration))
            return;
        m_trackerCommandID = 0;
        m_tierEdits.clear(); // Never replay a partly applied batch.
        updateTrackerActions();
        setToolTip(message);
        emit errorOccurred(message);
    });
    connect(connection->store(), &SyncStore::changed, this, [this]
    {
        if (!m_torrentID.isEmpty() && !m_connection->store()->torrents().contains(m_torrentID))
            setTorrentID({});
        updatePeerActions();
    });
    m_tabBar->setCurrentIndex(PropTabBar::MainTab);
    clear(false);
    updateTrackerActions();
    updatePeerActions();
}

Remote::PropertiesWidget::~PropertiesWidget() = default;

PropTabBar *Remote::PropertiesWidget::tabBar() const
{
    return m_tabBar;
}

bool Remote::PropertiesWidget::focusContentFilter()
{
    if (!m_contentFilter->isVisible())
        return false;
    m_contentFilter->setFocus();
    m_contentFilter->selectAll();
    return true;
}

void Remote::PropertiesWidget::clear(const bool selected)
{
    m_properties = {};
    for (QLabel *label : findChildren<QLabel *>())
    {
        if (label->objectName().endsWith(u"Val"))
            label->setText(selected ? tr("N/A") : QString());
    }
    m_trackerModel->removeRows(0, m_trackerModel->rowCount());
    m_peers->peerModel()->clear();
    m_ui->listWebSeeds->clear();
    clearPieces();
    m_piecesAvailability->setVisible(false); // Re-shown by the next complete properties snapshot.
}

void Remote::PropertiesWidget::clearPieces()
{
    m_pieceRequestID = 0;
    m_piecesFilesRequestID = 0;
    m_availabilityRequestID = 0;
    m_pieceStates = {};
    m_piecesFiles = {};
    m_pieceAvailability = {};
    m_piecesFilesRequested = false;
    m_piecesFilesRequestObsolete = false;
    m_availabilityWanted = false;
    m_downloadedPieces->clear();
    m_piecesAvailability->clear();
}

bool Remote::PropertiesWidget::supportsPieceAvailability() const
{
    const std::optional<APIProfile> &profile = m_connection->profile();
    return profile && profile->endpoint(Operation::TorrentPieceAvailability).has_value();
}

void Remote::PropertiesWidget::requestPieces()
{
    if (m_torrentID.isEmpty() || (m_connection->state() != Connection::State::Connected))
        return;

    if (!m_pieceRequestID)
        m_pieceRequestID = m_connection->readTorrentDetails(Operation::TorrentPieceStates, m_torrentID, 0);

    // Cache a nonempty layout. Empty metadata is retried at the normal properties refresh cadence,
    // with at most one layout request outstanding; Content readback updates renamed paths.
    if (!m_piecesFilesRequested && !m_piecesFilesRequestID)
    {
        m_piecesFilesRequestObsolete = false;
        m_piecesFilesRequested = true;
        m_piecesFilesRequestID = m_connection->readTorrentDetails(Operation::TorrentFiles, m_torrentID, 0);
    }

    // Per-piece availability exists only on servers with the 2.15.1 route and is refreshed with
    // the properties snapshot, like the official client's fetch on every properties update.
    if (m_availabilityWanted && !m_availabilityRequestID && supportsPieceAvailability())
        m_availabilityRequestID = m_connection->readTorrentDetails(Operation::TorrentPieceAvailability, m_torrentID, 0);
}

void Remote::PropertiesWidget::updateAvailabilityBar(const QJsonArray &availability)
{
    const int pieceCount = m_properties.value(u"pieces_num"_s).toInteger(-1);
    QList<int> counts;
    if ((pieceCount > 0) && (availability.size() == pieceCount))
    {
        counts.reserve(availability.size());
        for (const QJsonValue &entry : availability)
        {
            const int copies = entry.toInteger(-1);
            if (copies < 0)
            {
                counts.clear(); // Malformed counts are dropped instead of drawing a false map.
                break;
            }
            counts.append(copies);
        }
    }
    m_pieceAvailability = counts;
    m_piecesAvailability->setAvailability(m_pieceAvailability);
}

void Remote::PropertiesWidget::updatePiecesBar()
{
    const qint64 totalSize = m_properties.value(u"total_size"_s).toInteger(-1);
    const qint64 pieceLength = m_properties.value(u"piece_size"_s).toInteger(-1);
    const int pieceCount = m_properties.value(u"pieces_num"_s).toInteger(-1);
    if ((totalSize <= 0) || (pieceLength <= 0) || (pieceCount <= 0)
        || (m_pieceStates.size() != pieceCount))
    {
        m_downloadedPieces->clear(); // No usable geometry or piece states yet.
        return;
    }

    PiecesBarInfo info;
    info.setGeometry(totalSize, pieceLength, pieceCount);
    QList<PiecesBarInfo::File> files;
    files.reserve(m_piecesFiles.size());
    for (const QJsonValue &entry : std::as_const(m_piecesFiles))
    {
        const QJsonObject file = entry.toObject();
        const QJsonArray range = file.value(u"piece_range"_s).toArray();
        const QString path = file.value(u"name"_s).toString();
        if ((range.size() != 2) || path.isEmpty())
            continue;
        const qint64 firstPiece = range.at(0).toInteger(-1);
        const qint64 lastPiece = range.at(1).toInteger(-1);
        // Missing, non-integral and negative ranges do not associate a file with
        // any piece. Do not let the shared metadata class clamp them to piece 0.
        if ((firstPiece < 0) || (lastPiece < firstPiece) || (lastPiece >= pieceCount))
            continue;
        PiecesBarInfo::File layout;
        layout.path = path;
        layout.size = file.value(u"size"_s).toInteger();
        layout.sizeText = TransferListModel::friendlyUnit(layout.size);
        layout.pieces = {static_cast<int>(firstPiece), static_cast<int>(lastPiece)};
        files.append(std::move(layout));
    }
    std::sort(files.begin(), files.end(), [](const PiecesBarInfo::File &left, const PiecesBarInfo::File &right)
    {
        return left.pieces.first < right.pieces.first;
    });
    info.setFiles(std::move(files));
    m_downloadedPieces->setInfo(info);

    QBitArray pieces {pieceCount};
    QBitArray downloadedPieces {pieceCount};
    for (int index = 0; index < pieceCount; ++index)
    {
        // The WebAPI piece states are 0 = missing, 1 = downloading, 2 = downloaded.
        const int state = m_pieceStates.at(index).toInt();
        if (state == 2) pieces.setBit(index);
        if (state == 1) downloadedPieces.setBit(index);
    }
    m_downloadedPieces->setProgress(pieces, downloadedPieces);
}

void Remote::PropertiesWidget::refreshFormattedValues()
{
    if (!m_torrentID.isEmpty())
        displayGeneral();
    m_ui->filesList->refreshFormattedValues();
}

void Remote::PropertiesWidget::setTorrentID(const QString &id)
{
    if (m_torrentID == id)
        return;
    invalidateTrackerContext();
    ++m_peerContextGeneration;
    m_requestID = 0;
    m_torrentID = id;
    m_ui->filesList->setTorrentID(id);
    m_contentFilter->clear();
    clear(!id.isEmpty());
    if (!id.isEmpty())
        displayGeneral();
    updateTrackerActions();
    updatePeerActions();
    refresh();
}

bool Remote::PropertiesWidget::peerWriteAllowed(const Remote::Operation operation) const
{
    const auto &profile = m_connection->profile();
    if ((m_connection->state() != Connection::State::Connected) || !profile
        || !profile->supports(Feature::PeerEditing) || m_torrentID.isEmpty()
        || !m_connection->store()->torrents().contains(m_torrentID))
    {
        return false;
    }
    if (operation == Operation::BanPeers)
        return true;
    const QJsonObject torrent = m_connection->store()->torrents().value(m_torrentID);
    const QString state = torrent.value(u"state"_s).toString();
    return !state.startsWith(u"checking") && !state.startsWith(u"queued")
        && !torrent.value(u"private"_s).toBool() && !torrent.value(u"is_private"_s).toBool()
        && !m_properties.value(u"private"_s).toBool() && !m_properties.value(u"is_private"_s).toBool();
}

void Remote::PropertiesWidget::updatePeerActions()
{
    const bool idle = !m_peerDialogOpen && !m_peerCommandID;
    const bool add = idle && peerWriteAllowed(Operation::AddPeers);
    const bool ban = idle && peerWriteAllowed(Operation::BanPeers) && !m_peers->selectedPeerEndpoints().isEmpty();
    QString addNote;
    QString banNote;
    if (!idle)
        addNote = banNote = tr("Wait for the current peer operation to finish.");
    else if (!peerWriteAllowed(Operation::BanPeers))
        addNote = banNote = tr("Select a torrent on a connected server with WebAPI 2.3.0 or newer.");
    else
    {
        if (!add)
            addNote = tr("Cannot add peers to a private, checking or queued torrent.");
        if (!ban)
            banNote = tr("Select peers with valid IP:port addresses.");
    }
    m_peers->setAddPeersEnabled(add, addNote);
    m_peers->setBanPeersEnabled(ban, banNote);
}

void Remote::PropertiesWidget::addPeers()
{
    if (m_peerDialogOpen || m_peerCommandID || !peerWriteAllowed(Operation::AddPeers))
        return;
    const QString torrentID = m_torrentID;
    const quint64 generation = m_peerContextGeneration;
    m_peerDialogOpen = true;
    updatePeerActions();
    PeersAdditionDialog dialog(this);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    m_peerDialogOpen = false;
    updatePeerActions();
    if (!accepted)
        return;
    if ((generation != m_peerContextGeneration) || (torrentID != m_torrentID) || !peerWriteAllowed(Operation::AddPeers))
    {
        emit errorOccurred(tr("The torrent or connection changed. Open the peer dialog again."));
        return;
    }
    m_peerCommandGeneration = generation;
    m_peerCommandID = m_connection->addPeers(torrentID, dialog.peers());
    updatePeerActions();
}

void Remote::PropertiesWidget::banSelectedPeers()
{
    if (m_peerDialogOpen || m_peerCommandID || !peerWriteAllowed(Operation::BanPeers))
        return;
    const QStringList peers = m_peers->selectedPeerEndpoints();
    if (peers.isEmpty())
        return;
    const QString torrentID = m_torrentID;
    const quint64 generation = m_peerContextGeneration;
    m_peerDialogOpen = true;
    updatePeerActions();
    QMessageBox confirmation(QMessageBox::Question, tr("Ban peer permanently"),
        tr("Permanently ban these IP addresses on the remote server? This affects all torrents, not only the selected torrent.\n\n%1")
            .arg(peers.join(u'\n')), QMessageBox::Yes | QMessageBox::Cancel, this);
    confirmation.setObjectName(u"remoteBanPeersConfirmation"_s);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::Cancel);
    const bool accepted = confirmation.exec() == QMessageBox::Yes;
    m_peerDialogOpen = false;
    updatePeerActions();
    if (!accepted)
        return;
    if ((generation != m_peerContextGeneration) || (torrentID != m_torrentID) || !peerWriteAllowed(Operation::BanPeers)
        || (peers != m_peers->selectedPeerEndpoints()))
    {
        emit errorOccurred(tr("The peer selection or connection changed. Confirm the ban again."));
        return;
    }
    m_peerCommandGeneration = generation;
    m_peerCommandID = m_connection->banPeers(peers);
    updatePeerActions();
}

void Remote::PropertiesWidget::refresh()
{
    if (m_requestID || m_torrentID.isEmpty() || !m_expanded || !isVisible()
        || (m_connection->state() != Connection::State::Connected))
    {
        return;
    }
    switch (m_tabBar->currentIndex())
    {
    case PropTabBar::MainTab: m_resource = Operation::TorrentProperties; break;
    case PropTabBar::TrackersTab: m_resource = Operation::TorrentTrackers; break;
    case PropTabBar::PeersTab: m_resource = Operation::TorrentPeers; break;
    case PropTabBar::URLSeedsTab: m_resource = Operation::TorrentWebSeeds; break;
    case PropTabBar::FilesTab: m_resource = Operation::TorrentFiles; break;
    default: return;
    }
    setToolTip(tr("Reading details from the remote server…"));
    m_requestID = m_connection->readTorrentDetails(m_resource, m_torrentID, m_peers->peerModel()->responseID());
}

void Remote::PropertiesWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, &PropertiesWidget::refresh);
}

void Remote::PropertiesWidget::setExpanded(const bool expanded)
{
    if (expanded != m_expanded)
        m_tabBar->setCurrentIndex(expanded ? m_lastTab : -1);
}

void Remote::PropertiesWidget::updateVisibility(const bool expanded)
{
    if (m_expanded == expanded)
        return;
    auto *splitter = qobject_cast<QSplitter *>(parentWidget());
    m_expanded = expanded;
    m_requestID = 0;
    m_ui->stackedProperties->setVisible(expanded);
    if (!splitter || (splitter->count() < 2))
        return;
    if (!expanded)
    {
        const int tabHeight = std::max(m_tabBar->geometry().height(), m_tabBar->sizeHint().height());
        m_slideSizes = splitter->sizes();
        m_handleWidth = splitter->handleWidth();
        splitter->handle(1)->hide();
        splitter->handle(1)->setEnabled(false);
        splitter->setHandleWidth(0);
        splitter->setSizes({splitter->height() - tabHeight, tabHeight});
        setMaximumHeight(tabHeight);
    }
    else
    {
        setMaximumHeight(QWIDGETSIZE_MAX);
        if (m_handleWidth >= 0)
            splitter->setHandleWidth(m_handleWidth);
        splitter->handle(1)->setEnabled(true);
        splitter->handle(1)->show();
        splitter->setSizes(m_slideSizes);
    }
}

void Remote::PropertiesWidget::saveSettings(QSettings &settings) const
{
    settings.setValue(u"GUI/PropertiesTab"_s, m_lastTab);
    settings.setValue(u"GUI/PropertiesExpanded"_s, m_expanded);
    m_peers->saveSettings(settings);
    m_ui->filesList->saveSettings(settings);
    m_speed->saveSettings(settings);
    settings.setValue(u"GUI/ContentFilterFormat"_s, m_filterFormat);
    const auto *splitter = qobject_cast<QSplitter *>(parentWidget());
    settings.setValue(u"GUI/PropertiesExpandedSizes"_s,
        QVariant::fromValue(m_expanded && splitter ? splitter->sizes() : m_slideSizes));
}

void Remote::PropertiesWidget::restoreSettings(const QSettings &settings)
{
    m_peers->restoreSettings(settings);
    m_ui->filesList->restoreSettings(settings);
    m_speed->restoreSettings(settings);
    m_filterFormat = std::clamp(settings.value(u"GUI/ContentFilterFormat"_s, 1).toInt(), 0, 2);
    int index = settings.value(u"GUI/PropertiesTab"_s, 0).toInt();
    if ((index != PropTabBar::MainTab) && (index != PropTabBar::TrackersTab)
        && (index != PropTabBar::PeersTab) && (index != PropTabBar::URLSeedsTab)
        && (index != PropTabBar::FilesTab) && (index != PropTabBar::SpeedTab))
        index = PropTabBar::MainTab;
    if (m_tabBar->currentIndex() != index)
        m_tabBar->setCurrentIndex(index);
    m_slideSizes = settings.value(u"GUI/PropertiesExpandedSizes"_s).value<QList<int>>();
    if (auto *splitter = qobject_cast<QSplitter *>(parentWidget()); splitter && (m_slideSizes.size() == 2))
        splitter->setSizes(m_slideSizes);
    setExpanded(settings.value(u"GUI/PropertiesExpanded"_s, true).toBool());
}

void Remote::PropertiesWidget::showPiecesAvailability(const bool show)
{
    // Mirrors the official visibility rules, but the per-piece bar also needs the server route.
    m_availabilityWanted = show && supportsPieceAvailability();
    m_ui->labelPiecesAvailability->setVisible(show);
    m_ui->labelAverageAvailabilityVal->setVisible(show);
    m_piecesAvailability->setVisible(m_availabilityWanted);
    m_ui->lineBelowBars->setVisible(show || m_downloadedPieces->isVisible());
}

void Remote::PropertiesWidget::displayGeneral()
{
    QJsonObject data = m_properties;
    const QJsonObject torrent = m_connection->store()->torrents().value(m_torrentID);
    for (const QString &field : {u"infohash_v1"_s, u"infohash_v2"_s, u"progress"_s, u"availability"_s, u"save_path"_s})
    {
        if (!data.contains(field) && torrent.contains(field))
            data.insert(field, torrent.value(field));
    }
    const auto text = [&data](const QString &field) -> QString
    {
        const QJsonValue value = data.value(field);
        return value.isString() ? value.toString() : PropertiesWidget::tr("N/A");
    };
    const auto number = [&data](const QString &field, const bool infinity = false, const int precision = 0) -> QString
    {
        const QJsonValue value = data.value(field);
        if (!value.isDouble()) return PropertiesWidget::tr("N/A");
        if (infinity && (value.toDouble() == -1)) return u"∞"_s;
        return (value.toDouble() < 0) ? PropertiesWidget::tr("N/A") : Remote::numberDateLocale().toString(value.toDouble(), 'f', precision);
    };
    const auto unit = [&data](const QString &field, const bool speed = false, const bool limit = false) -> QString
    {
        const QJsonValue value = data.value(field);
        if (!value.isDouble()) return PropertiesWidget::tr("N/A");
        if (limit && ((value.toDouble() == -1) || (value.toDouble() == 0))) return u"∞"_s;
        return TransferListModel::friendlyUnit(value.toDouble(), speed);
    };
    const auto duration = [&data](const QString &field, const qint64 maximum = -1) -> QString
    {
        const QJsonValue value = data.value(field);
        return value.isDouble() ? TransferListModel::duration(value.toInteger(-1), maximum) : PropertiesWidget::tr("N/A");
    };
    const auto date = [&data](const QString &field, const QString &zero = {}) -> QString
    {
        const QJsonValue value = data.value(field);
        if (!value.isDouble() || (value.toDouble() < 0)) return PropertiesWidget::tr("N/A");
        if (value.toDouble() == 0) return zero;
        return Remote::numberDateLocale().toString(QDateTime::fromSecsSinceEpoch(value.toInteger()), QLocale::ShortFormat);
    };
    m_ui->labelSavePathVal->setText(text(u"save_path"_s));
    m_ui->labelInfohash1Val->setText(text(u"infohash_v1"_s).isEmpty() ? tr("N/A") : text(u"infohash_v1"_s));
    m_ui->labelInfohash2Val->setText(text(u"infohash_v2"_s).isEmpty() ? tr("N/A") : text(u"infohash_v2"_s));
    m_ui->labelCreatedByVal->setText(text(u"created_by"_s));
    m_ui->labelCommentVal->setText(text(u"comment"_s));
    m_ui->labelCreatedOnVal->setText(date(u"creation_date"_s));
    m_ui->labelAddedOnVal->setText(date(u"addition_date"_s));
    m_ui->labelCompletedOnVal->setText(date(u"completion_date"_s));
    m_ui->labelLastSeenCompleteVal->setText(date(u"last_seen"_s, tr("Never")));
    QJsonValue privateFlag = data.value(u"private"_s);
    if (!data.contains(u"private"_s))
        privateFlag = data.contains(u"is_private"_s) ? data.value(u"is_private"_s) : data.value(u"isPrivate"_s);
    if (data.contains(u"has_metadata"_s) && !data.value(u"has_metadata"_s).toBool())
        privateFlag = QJsonValue();
    m_ui->labelPrivateVal->setText(privateFlag.isBool() ? (privateFlag.toBool() ? tr("Yes") : tr("No")) : tr("N/A"));
    m_ui->labelTotalSizeVal->setText(unit(u"total_size"_s));
    m_ui->labelTotalPiecesVal->setText(tr("%1 x %2 (have %3)").arg(number(u"pieces_num"_s), unit(u"piece_size"_s), number(u"pieces_have"_s)));
    m_ui->labelProgressVal->setText(data.value(u"progress"_s).isDouble()
        ? Remote::numberDateLocale().toString(data.value(u"progress"_s).toDouble() * 100, 'f', 1) + u'%' : tr("N/A"));
    m_ui->labelAverageAvailabilityVal->setText(number(u"availability"_s, false, 3));
    const QString state = TransferListModel::normalizedState(torrent);
    const bool showAvailability = !state.startsWith(u"stopped") && !state.startsWith(u"queued")
        && !state.startsWith(u"checking") && (torrent.value(u"progress"_s).toDouble() < 1)
        && (!data.contains(u"has_metadata"_s) || data.value(u"has_metadata"_s).toBool());
    showPiecesAvailability(showAvailability);
    m_ui->labelWastedVal->setText(unit(u"total_wasted"_s));
    m_ui->labelDlTotalVal->setText(tr("%1 (%2 this session)").arg(unit(u"total_downloaded"_s), unit(u"total_downloaded_session"_s)));
    m_ui->labelUpTotalVal->setText(tr("%1 (%2 this session)").arg(unit(u"total_uploaded"_s), unit(u"total_uploaded_session"_s)));
    m_ui->labelDlSpeedVal->setText(tr("%1 (%2 avg.)").arg(unit(u"dl_speed"_s, true), unit(u"dl_speed_avg"_s, true)));
    m_ui->labelUpSpeedVal->setText(tr("%1 (%2 avg.)").arg(unit(u"up_speed"_s, true), unit(u"up_speed_avg"_s, true)));
    m_ui->labelDlLimitVal->setText(unit(u"dl_limit"_s, true, true));
    m_ui->labelUpLimitVal->setText(unit(u"up_limit"_s, true, true));
    m_ui->labelElapsedVal->setText(data.value(u"seeding_time"_s).toDouble() > 0
        ? tr("%1 (seeded for %2)").arg(duration(u"time_elapsed"_s), duration(u"seeding_time"_s)) : duration(u"time_elapsed"_s));
    m_ui->labelETAVal->setText(duration(u"eta"_s, 8640000));
    m_ui->labelConnectionsVal->setText(tr("%1 (%2 max)").arg(number(u"nb_connections"_s), number(u"nb_connections_limit"_s, true)));
    m_ui->labelSeedsVal->setText(tr("%1 (%2 total)").arg(number(u"seeds"_s), number(u"seeds_total"_s)));
    m_ui->labelPeersVal->setText(tr("%1 (%2 total)").arg(number(u"peers"_s), number(u"peers_total"_s)));
    m_ui->labelShareRatioVal->setText(number(u"share_ratio"_s, true, 2));
    m_ui->labelPopularityVal->setText(number(u"popularity"_s, true, 2));
    m_ui->labelReannounceInVal->setText(duration(u"reannounce"_s));
}

void Remote::PropertiesWidget::displayTrackers(const QJsonArray &trackers)
{
    QStringList selected;
    for (const QModelIndex &index : m_trackers->selectionModel()->selectedRows())
        selected.append(index.siblingAtColumn(TrackerListColumns::COL_URL).data().toString());
    m_trackerModel->removeRows(0, m_trackerModel->rowCount());
    for (const QJsonValue &entry : trackers)
    {
        const QJsonObject tracker = entry.toObject();
        if (!tracker.value(u"url"_s).isString()) continue;
        QList<QStandardItem *> row;
        const std::array<const char *, TrackerListColumns::COL_COUNT> fields {
            "url", "tier", "", "status", "num_peers", "num_seeds", "num_leeches", "num_downloaded", "msg", "", ""
        };
        for (int column = 0; column < static_cast<int>(fields.size()); ++column)
        {
            const QJsonValue value = tracker.value(QLatin1StringView(fields.at(column)));
            QString text = tr("N/A");
            if (value.isString()) text = value.toString();
            else if (value.isDouble() && (value.toDouble() >= 0)) text = QString::number(value.toInteger());
            if ((column == TrackerListColumns::COL_STATUS) && tracker.value(u"updating"_s).toBool())
                text = tr("Updating...");
            else if ((column == TrackerListColumns::COL_STATUS) && value.isDouble())
            {
                // 0-4 exist in every supported release; 5 and 6 arrive with WebAPI 2.13.0.
                const std::array<const char *, 7> statuses {"Disabled", "Not contacted yet", "Working", "Updating...",
                    "Not working", "Tracker error", "Unreachable"};
                if ((value.toInt() >= 0) && (value.toInt() < static_cast<int>(statuses.size())))
                    text = tr(statuses.at(value.toInt()));
            }
            auto *item = new QStandardItem(text);
            item->setEditable(false);
            item->setData(value.isDouble() ? QVariant(value.toDouble()) : QVariant(text), Qt::UserRole);
            if ((column == TrackerListColumns::COL_TIER)
                || ((column >= TrackerListColumns::COL_PEERS) && (column <= TrackerListColumns::COL_TIMES_DOWNLOADED)))
                item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            row.append(item);
        }
        m_trackerModel->appendRow(row);
    }
    const auto *model = m_trackers->model();
    for (int row = 0; row < model->rowCount(); ++row)
    {
        if (selected.contains(model->index(row, TrackerListColumns::COL_URL).data().toString()))
            m_trackers->selectionModel()->select(model->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    updateTrackerActions();
}

void Remote::PropertiesWidget::copyTrackerURLs() const
{
    const QStringList urls = selectedTrackerURLs();
    if (!urls.isEmpty()) QApplication::clipboard()->setText(urls.join(u'\n'));
}

QStringList Remote::PropertiesWidget::selectedTrackerURLs() const
{
    QStringList urls;
    for (const QModelIndex &index : m_trackers->selectionModel()->selectedRows())
    {
        const QString url = index.siblingAtColumn(TrackerListColumns::COL_URL).data().toString();
        // DHT, PeX and LSD rows are server-side systems, not editable announce URLs.
        if ((systemTrackerRank(url) == 3) && !urls.contains(url))
            urls.append(url);
    }
    return urls;
}

bool Remote::PropertiesWidget::trackerContextAvailable() const
{
    return (m_connection->state() == Connection::State::Connected) && m_connection->profile()
        && !m_torrentID.isEmpty() && m_connection->store()->torrents().contains(m_torrentID);
}

bool Remote::PropertiesWidget::trackerWriteAllowed(const Remote::Feature feature) const
{
    const std::optional<APIProfile> &profile = m_connection->profile();
    return trackerContextAvailable() && profile->supports(feature);
}

void Remote::PropertiesWidget::invalidateTrackerContext()
{
    ++m_trackerContextGeneration;
    m_trackerCommandID = 0;
    m_tierEdits.clear();
    updateTrackerActions();
}

void Remote::PropertiesWidget::updateTrackerActions()
{
    const bool connected = trackerContextAvailable();
    const bool idle = !m_trackerDialogOpen && !m_trackerCommandID && m_tierEdits.isEmpty();
    const bool writable = connected && idle;
    const bool canMove = writable && trackerWriteAllowed(Feature::TrackerTiers) && !selectedTrackerURLs().isEmpty();
    m_ui->trackerUpButton->setEnabled(canMove);
    m_ui->trackerDownButton->setEnabled(canMove);
    if (canMove)
    {
        const QString tip = tr("Move the selected trackers to the previous or next tier.");
        m_ui->trackerUpButton->setToolTip(tip);
        m_ui->trackerDownButton->setToolTip(tip);
    }
    else
    {
        const QString tip = !connected ? tr("Select a task on a connected server to edit its trackers.")
            : !idle ? tr("Waiting for the server to confirm the previous tracker change.")
            : !trackerWriteAllowed(Feature::TrackerTiers)
                ? tr("Changing tracker tiers needs qBittorrent with WebAPI 2.13.0 or later; "
                     "the URL can still be edited.")
                : tr("Select a tracker row to move it to another tier.");
        m_ui->trackerUpButton->setToolTip(tip);
        m_ui->trackerDownButton->setToolTip(tip);
    }
}

void Remote::PropertiesWidget::addTrackers()
{
    if (!trackerContextAvailable() || m_trackerDialogOpen || m_trackerCommandID || !m_tierEdits.isEmpty())
        return;
    const QString torrentID = m_torrentID;
    const quint64 generation = m_trackerContextGeneration;
    TrackersAdditionDialog dialog(this);
    m_trackerDialogOpen = true;
    updateTrackerActions();
    const int result = dialog.exec();
    m_trackerDialogOpen = false;
    updateTrackerActions();
    if ((result != QDialog::Accepted) || (generation != m_trackerContextGeneration)
        || (torrentID != m_torrentID) || !trackerContextAvailable())
        return;
    const QString text = dialog.trackersText();
    if (text.trimmed().isEmpty())
        return;
    // The official dialog appends new trackers after the last existing tier, and blank lines in the
    // input separate tiers within the new block. The WebAPI parses the same blank-line syntax.
    int baseTier = 0;
    for (int row = 0; row < m_trackers->model()->rowCount(); ++row)
    {
        const QModelIndex index = m_trackers->model()->index(row, TrackerListColumns::COL_URL);
        if (systemTrackerRank(index.data().toString()) != 3)
            continue;
        baseTier = std::max(baseTier, m_trackers->model()->index(row, TrackerListColumns::COL_TIER).data(Qt::UserRole).toInt() + 1);
    }
    QStringList lines;
    lines.reserve(baseTier + 1);
    for (int tier = 0; tier < baseTier; ++tier)
        lines.append(QString());
    lines.append(text);
    m_trackerCommandGeneration = generation;
    m_trackerCommandID = m_connection->submit(Operation::AddTrackers,
        {{u"hash"_s, torrentID}, {u"urls"_s, lines.join(u'\n')}});
    updateTrackerActions();
}

void Remote::PropertiesWidget::editSelectedTracker()
{
    const QStringList urls = selectedTrackerURLs();
    if (urls.isEmpty() || m_trackerDialogOpen || m_trackerCommandID || !m_tierEdits.isEmpty()
        || !trackerWriteAllowed(Feature::EditTracker))
        return;
    // The official tracker list edits the tracker selected last during a multi-selection.
    const QString currentURL = urls.last();
    const QString torrentID = m_torrentID;
    const quint64 generation = m_trackerContextGeneration;
    QInputDialog dialog(this);
    dialog.setWindowTitle(tr("Tracker editing"));
    dialog.setLabelText(tr("Tracker URL:"));
    dialog.setTextValue(currentURL);
    m_trackerDialogOpen = true;
    updateTrackerActions();
    const int result = dialog.exec();
    m_trackerDialogOpen = false;
    updateTrackerActions();
    if ((result != QDialog::Accepted) || (generation != m_trackerContextGeneration)
        || (torrentID != m_torrentID) || !trackerWriteAllowed(Feature::EditTracker))
    {
        return;
    }
    const QString text = dialog.textValue().trimmed();
    if (text == currentURL)
        return;
    bool originalExists = false;
    for (int row = 0; row < m_trackers->model()->rowCount(); ++row)
    {
        if (m_trackers->model()->index(row, TrackerListColumns::COL_URL).data().toString() == currentURL)
        {
            originalExists = true;
            break;
        }
    }
    if (!originalExists)
        return;
    if (!QUrl(text).isValid())
    {
        QMessageBox::warning(this, tr("Tracker editing failed"), tr("The tracker URL entered is invalid."));
        return;
    }
    for (int row = 0; row < m_trackers->model()->rowCount(); ++row)
    {
        if (m_trackers->model()->index(row, TrackerListColumns::COL_URL).data().toString() == text)
        {
            QMessageBox::warning(this, tr("Tracker editing failed"), tr("The tracker URL already exists."));
            return;
        }
    }
    // WebAPI 2.13.0 renamed "origUrl" to "url". The server ignores the other key.
    m_trackerCommandGeneration = generation;
    m_trackerCommandID = m_connection->submit(Operation::EditTracker,
        {{u"hash"_s, torrentID}, {u"url"_s, currentURL}, {u"origUrl"_s, currentURL}, {u"newUrl"_s, text}});
    updateTrackerActions();
}

void Remote::PropertiesWidget::removeSelectedTrackers()
{
    const QStringList urls = selectedTrackerURLs();
    if (urls.isEmpty() || m_trackerDialogOpen || m_trackerCommandID || !m_tierEdits.isEmpty()
        || !trackerWriteAllowed(Feature::RemoveTrackers))
        return;
    QStringList encoded;
    encoded.reserve(urls.size());
    // 5.0.4+ percent-decodes every entry after form decoding, so each URL must be encoded once here.
    // Older servers match the URL as form-decoded, so they must receive it unchanged.
    const bool encodeEach = trackerWriteAllowed(Feature::TrackerRemoveEncodedURLs);
    for (const QString &url : urls)
        encoded.append(encodeEach ? QString::fromLatin1(QUrl::toPercentEncoding(url)) : url);
    m_trackerCommandGeneration = m_trackerContextGeneration;
    m_trackerCommandID = m_connection->submit(Operation::RemoveTrackers,
        {{u"hash"_s, m_torrentID}, {u"urls"_s, encoded.join(u'|')}});
    updateTrackerActions();
}

void Remote::PropertiesWidget::moveSelectedTrackerTiers(const int delta)
{
    if (m_trackerDialogOpen || m_trackerCommandID || !m_tierEdits.isEmpty() || !trackerWriteAllowed(Feature::TrackerTiers))
        return;
    for (int row = 0; row < m_trackers->model()->rowCount(); ++row)
    {
        const QModelIndex urlIndex = m_trackers->model()->index(row, TrackerListColumns::COL_URL);
        const QString url = urlIndex.data().toString();
        if ((systemTrackerRank(url) != 3) || !m_trackers->selectionModel()->isRowSelected(row, QModelIndex()))
            continue;
        const int tier = m_trackers->model()->index(row, TrackerListColumns::COL_TIER).data(Qt::UserRole).toInt();
        // The WebAPI accepts tiers 0..255; a move that would leave the range is not a change.
        const int target = std::clamp(tier + delta, 0, 255);
        if (target != tier)
            m_tierEdits.append({url, target});
    }
    if (m_tierEdits.isEmpty())
        return;
    m_trackerCommandGeneration = m_trackerContextGeneration;
    sendNextTierEdit();
}

void Remote::PropertiesWidget::sendNextTierEdit()
{
    if ((m_trackerCommandGeneration != m_trackerContextGeneration)
        || !trackerWriteAllowed(Feature::TrackerTiers) || m_tierEdits.isEmpty())
    {
        m_tierEdits.clear();
        updateTrackerActions();
        return;
    }
    const auto [url, tier] = m_tierEdits.takeFirst();
    m_trackerCommandID = m_connection->submit(Operation::EditTracker,
        {{u"hash"_s, m_torrentID}, {u"url"_s, url}, {u"origUrl"_s, url}, {u"tier"_s, QString::number(tier)}});
    updateTrackerActions();
}

void Remote::PropertiesWidget::copyWebSeedURLs() const
{
    QStringList urls;
    for (const auto *item : m_ui->listWebSeeds->selectedItems())
        urls.append(item->text());
    if (!urls.isEmpty()) QApplication::clipboard()->setText(urls.join(u'\n'));
}

void Remote::PropertiesWidget::reannounceTrackers(const bool selectedOnly)
{
    if (!trackerContextAvailable() || m_trackerCommandID || m_trackerDialogOpen
        || !m_connection->profile()->endpoint(Operation::Reannounce)) return;
    QMap<QString, QString> parameters {{u"hashes"_s, m_torrentID}};
    if (selectedOnly)
    {
        if (m_connection->profile()->apiVersion() < QVersionNumber(2, 16, 2)) return;
        QStringList urls;
        for (const auto &url : selectedTrackerURLs()) urls.append(QString::fromLatin1(QUrl::toPercentEncoding(url)));
        if (urls.isEmpty()) return;
        parameters.insert(u"urls"_s, urls.join(u'|'));
    }
    m_trackerCommandGeneration = m_trackerContextGeneration;
    m_trackerCommandID = m_connection->submit(Operation::Reannounce, parameters);
    updateTrackerActions();
}

void Remote::PropertiesWidget::editWebSeeds(const Operation operation)
{
    if (!trackerContextAvailable() || m_trackerCommandID || m_trackerDialogOpen
        || !m_connection->profile()->endpoint(operation)) return;
    const quint64 generation = m_trackerContextGeneration;
    const QString torrent = m_torrentID;
    QStringList urls;
    for (const auto *item : m_ui->listWebSeeds->selectedItems()) urls.append(item->text());
    if (operation == Operation::EditWebSeed && urls.size() != 1) return;
    if (operation == Operation::RemoveWebSeeds && urls.isEmpty()) return;
    QMap<QString, QString> parameters {{u"hash"_s, torrent}};
    if (operation == Operation::RemoveWebSeeds) parameters.insert(u"urls"_s, urls.join(u'|'));
    else
    {
        bool accepted = false;
        m_trackerDialogOpen = true;
        const QString input = operation == Operation::EditWebSeed
            ? QInputDialog::getText(this, tr("Edit HTTP source"), tr("URL:"), QLineEdit::Normal, urls.first(), &accepted)
            : QInputDialog::getMultiLineText(this, tr("Add HTTP sources"), tr("One HTTP or HTTPS URL per line:"), {}, &accepted);
        m_trackerDialogOpen = false;
        if (!accepted) return;
        QStringList newURLs;
        for (const auto &line : input.split(u'\n', Qt::SkipEmptyParts))
        {
            const QString text = line.trimmed();
            const QUrl url(text, QUrl::StrictMode);
            if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || text.contains(u'|')
                || (url.scheme() != u"http" && url.scheme() != u"https"))
            { emit errorOccurred(tr("Enter valid HTTP or HTTPS source URLs.")); return; }
            if (!newURLs.contains(text)) newURLs.append(text);
        }
        if (newURLs.isEmpty()) return;
        if (operation == Operation::EditWebSeed)
        { parameters.insert(u"origUrl"_s, urls.first()); parameters.insert(u"newUrl"_s, newURLs.first()); }
        else parameters.insert(u"urls"_s, newURLs.join(u'|'));
    }
    if (generation != m_trackerContextGeneration || torrent != m_torrentID || !trackerContextAvailable()) return;
    m_trackerCommandGeneration = generation;
    m_trackerCommandID = m_connection->submit(operation, parameters);
    updateTrackerActions();
}
