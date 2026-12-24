// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: Copyright (C) 2022-2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream authorship retained from src/gui/mainwindow.cpp:
// Copyright (C) 2022-2026  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
// Changes copyright (C) 2026 lo3612 (Qbitra remote client rewrite)
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "mainwindow.h"
#include "connectionbar.h"

#include <array>
#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QSystemTrayIcon>
#include <QPasswordDigestor>
#include <QPushButton>
#include <QRandomGenerator>
#include <QCheckBox>
#include <QComboBox>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDialogButtonBox>
#include "contentwidget.h"
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QDesktopServices>
#include <QEvent>
#include <QJsonArray>
#include <QInputDialog>
#include <QHeaderView>
#include <QIcon>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolBar>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>

#include "gui/hidabletabwidget.h"
#include "gui/lineedit.h"
#include "gui/transferlistdelegate.h"
#include "gui/transferlistfilterswidgetitem.h"
#include "aboutdialog.h"
#include "addtorrentdialog.h"
#include "appearance.h"
#include "branding.h"
#include "executionlogwidget.h"
#include "labeldialog.h"
#include "localization.h"
#include "rsswidget.h"
#include "searchwidget.h"
#include "sensitiveinfo.h"
#include "servercookiesdialog.h"
#include "servercapabilitiesdialog.h"
#include "statsdialog.h"
#include "torrentcreatordialog.h"
#include "torrentexportdialog.h"
#include "torrentsharelimitsdialog.h"
#include "transferlistmodel.h"
#include "transferlistproxy.h"
#include "uitememanager.h"
#include "speedlimitdialog.h"
#include "statusbar.h"
#include "propertieswidget.h"
#include "remotepathdialog.h"
#include "optionsdialog.h"
#include "ui_mainwindow.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool isLocalTorrent(const QString &source)
    {
        return source.endsWith(u".torrent", Qt::CaseInsensitive) && QFileInfo(source).isFile();
    }

    QStringList torrentSources(const QMimeData *data)
    {
        if (!data)
            return {};
        QStringList sources;
        for (const QUrl &url : data->urls())
            sources.append(url.isLocalFile() ? url.toLocalFile() : url.toString(QUrl::FullyEncoded));
        if (sources.isEmpty() && data->hasText())
            sources = data->text().split(u'\n', Qt::SkipEmptyParts);

        QStringList usable;
        for (const QString &entry : sources)
        {
            const QString source = entry.trimmed();
            const QUrl url(source, QUrl::StrictMode);
            if (isLocalTorrent(source))
                usable.append(QFileInfo(source).absoluteFilePath());
            else if (url.isValid() && ((url.scheme() == u"magnet")
                || (((url.scheme() == u"http") || (url.scheme() == u"https")) && !url.host().isEmpty())))
                usable.append(source);
        }
        usable.removeDuplicates();
        return usable;
    }

    const std::array<const char *, 14> STATUS_NAMES {
        "All", "Downloading", "Seeding", "Completed", "Running", "Stopped", "Active", "Inactive",
        "Stalled", "Stalled Uploading", "Stalled Downloading", "Checking", "Moving", "Errored"
    };
    const std::array<const char *, 14> STATUS_ICONS {
        "filter-all", "downloading", "upload", "checked-completed", "torrent-start", "stopped",
        "filter-active", "filter-inactive", "filter-stalled", "stalledUP", "stalledDL", "force-recheck",
        "set-location", "error"
    };

    QIcon icon(const QString &name)
    {
        return Remote::themedIcon(name);
    }

    QListWidget *filterList(QWidget *parent, const QString &name)
    {
        auto *list = new QListWidget(parent);
        list->setObjectName(name);
        list->setFrameShape(QFrame::NoFrame);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setUniformItemSizes(true);
        list->setSpacing(0);
        list->setIconSize({16, 16});
        list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return list;
    }

    void resizeFilter(QListWidget *list)
    {
        const int height = list->count() ? list->sizeHintForRow(0) : list->fontMetrics().height() + 4;
        int visible = 0;
        for (int row = 0; row < list->count(); ++row)
            visible += !list->item(row)->isHidden();
        list->setFixedHeight(height * visible + height / 2);
    }

    void resizeCategoryFilter(QTreeWidget *tree)
    {
        int rows = 0;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
        {
            bool visible = true;
            for (auto *parent = (*it)->parent(); parent; parent = parent->parent())
                visible = visible && parent->isExpanded();
            rows += visible;
        }
        const int height = (std::max)(0, tree->sizeHintForRow(0));
        tree->setFixedHeight(height * rows + height / 2);
    }
}

Remote::MainWindow::MainWindow(Connection *connection, QWidget *parent, QSettings *settings)
    : QMainWindow(parent)
    , m_ui {std::make_unique<Ui::MainWindow>()}
    , m_connection {connection}
    , m_model {new TransferListModel(connection->store(), this)}
    , m_proxy {new TransferListProxy(this)}
    , m_view {new QTreeView(this)}
    , m_settings {settings}
{
    if (settings)
        initializeAppearance(settings);
    else
        setColorScheme(colorScheme());
    m_ui->setupUi(this);
    setWindowIcon(applicationIcon());
    setObjectName(u"remoteMainWindow"_s);
    createTransferView();
    createStatusBar();
    m_connectionBar = new ConnectionBar(connection, settings, m_statusBar);
    auto *connectionArea = new QWidget(m_statusBar);
    auto *connectionLayout = new QHBoxLayout(connectionArea);
    connectionLayout->setContentsMargins(0, 0, 0, 0);
    connectionLayout->addWidget(m_connectionBar);
    auto *temporaryMessage = new QLabel(connectionArea);
    temporaryMessage->setTextFormat(Qt::PlainText);
    temporaryMessage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    temporaryMessage->setMinimumWidth(0);
    connectionLayout->addWidget(temporaryMessage, 1);
    m_statusBar->insertPermanentWidget(0, connectionArea, 1);
    m_statusBar->setConnectionArea(connectionArea);
    connect(m_statusBar, &QStatusBar::messageChanged, temporaryMessage, &QLabel::setText);
    connect(m_connectionBar, &ConnectionBar::manageRequested, this, &MainWindow::connectionRequested);
    connect(m_connectionBar, &ConnectionBar::profileRequested, this, &MainWindow::connectionProfileRequested);
    connect(m_connectionBar, &ConnectionBar::settingsChanged, this, &MainWindow::applyConnectionBarSettings);
    connect(m_connectionBar, &ConnectionBar::settingsRequested, this, [this]
    {
        showOptions();
        m_optionsDialog->showConnectionBarSettings();
    });
    m_uiLocked = settings && settings->value(u"Locking/locked"_s, false).toBool();
    if (settings)
        m_lockPassword = settings->value(u"Locking/password_PBKDF2"_s).toByteArray();
    bindActions();
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::updateActions);
    connect(m_model, &TransferListModel::synchronizationStarted, this, [this]
    {
        m_syncSelection = selectedIDs();
        m_syncCurrent = m_view->currentIndex().data(TransferListModel::TorrentIDRole).toString();
    });
    connect(m_model, &TransferListModel::synchronizationFinished, this, [this](const bool filtersChanged)
    {
        const auto *store = m_connection->store();
        if (filtersChanged || (m_filterCategories != store->categories()) || (m_filterTags != store->tags())
            || (m_filterTrackers != store->trackers()) || (m_filterHasTrackerMap != store->hasTrackerMap()))
            updateFilters();
        QItemSelection selection;
        for (const QString &id : std::as_const(m_syncSelection))
        {
            const auto index = m_proxy->mapFromSource(m_model->indexForID(id));
            if (index.isValid())
                selection.select(index, index);
        }
        m_view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        const auto current = m_proxy->mapFromSource(m_model->indexForID(m_syncCurrent));
        if (current.isValid())
            m_view->selectionModel()->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
        m_syncSelection.clear();
        m_syncCurrent.clear();
        updateStatus();
        updateActions();
    });
    connect(connection, &Connection::dataReadyChanged, this, [this](const bool ready)
    {
        if (!ready)
        {
            ++m_connectionGeneration;
            m_pending.clear();
            m_queuedTorrentURLs.clear();
        }
        updateActions();
        updateStatus();
    });
    connect(connection, &Connection::runtimeStateChanged, this, [this] { updateActions(); updateStatus(); });
    connect(connection, &Connection::synchronized, this, [this]
    {
        if (!m_queuedExternalTorrents.isEmpty())
            QTimer::singleShot(0, this, &MainWindow::openQueuedTorrents);
    });
    connect(connection, &Connection::sessionReset, this, [this]
    {
        ++m_connectionGeneration;
        m_queuedTorrentURLs.clear();
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (m_pending.remove(id))
            statusBar()->showMessage(tr("The server accepted the command. Task state updates when the server synchronizes."), 5000);
        updateActions();
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (m_issuingCommand)
            m_submissionRejected = true;
        if (m_pending.remove(id) || m_issuingCommand)
            statusBar()->showMessage(redactSensitiveInfo(message));
        updateActions();
    });
    connect(connection, &Connection::errorOccurred, this, [this](Connection::Failure, const QString &message)
    {
        if (m_connection->currentNotification())
            statusBar()->showMessage(redactSensitiveInfo(message));
    });
    connect(UIThemeManager::instance(), &UIThemeManager::themeChanged, this, [this]
    {
        updateFilters();
    });
    updateFilters();
    updateStatus();
    updateActions();
    restoreSettings();
}

Remote::MainWindow::~MainWindow()
{
    if (m_addTorrentDialog)
        disconnect(m_addTorrentDialog, nullptr, this, nullptr);
    saveSettings();
}

Remote::TransferListModel *Remote::MainWindow::taskModel() const
{
    return m_model;
}

Remote::TransferListProxy *Remote::MainWindow::taskProxy() const
{
    return m_proxy;
}

QTreeView *Remote::MainWindow::taskView() const
{
    return m_view;
}

QMenu *Remote::MainWindow::createTrayMenu()
{
    auto *menu = new QMenu(this);
    menu->setObjectName(u"remoteTrayMenu"_s);
    auto *toggle = menu->addAction(applicationIcon(), tr("Show"));
    toggle->setObjectName(u"trayToggleVisibilityAction"_s);
    connect(toggle, &QAction::triggered, this, &MainWindow::trayVisibilityRequested);
    menu->addSeparator();
    // Follow upstream's groups and route remote operations through the existing actions.
    const auto addWindowAction = [this, menu](QAction *source)
    {
        auto *action = menu->addAction(source->text());
        action->setObjectName(source->objectName() + u"Tray"_s);
        const auto refresh = [this, source, action]
        {
            action->setText(source->text());
            action->setIcon(source->icon());
            action->setCheckable(source->isCheckable());
            action->setChecked(source->isChecked());
            action->setVisible(source->isVisible());
            action->setEnabled(source->isEnabled() && !isUILocked() && !QApplication::activeModalWidget());
        };
        connect(source, &QAction::changed, menu, refresh);
        connect(menu, &QMenu::aboutToShow, menu, refresh);
        connect(action, &QAction::triggered, this, [this, source]
        {
            if (!isUILocked() && !QApplication::activeModalWidget())
                source->trigger();
        });
        refresh();
    };
    addWindowAction(m_ui->actionOpen);
    addWindowAction(m_ui->actionDownloadFromURL);
    menu->addSeparator();
    auto *manage = menu->addAction(icon(u"folder-remote"_s), tr("Manage connections..."));
    manage->setObjectName(u"trayManageConnectionsAction"_s);
    connect(manage, &QAction::triggered, this, [this]
    {
        if (!isUILocked() && !QApplication::activeModalWidget())
            emit connectionRequested();
    });
    auto *disconnect = menu->addAction(icon(u"disconnected"_s), tr("Disconnect"));
    disconnect->setObjectName(u"trayDisconnectAction"_s);
    connect(disconnect, &QAction::triggered, this, [this]
    {
        if (!isUILocked() && !QApplication::activeModalWidget())
            m_connection->disconnectFromServer();
    });
    menu->addSeparator();
    addWindowAction(m_ui->actionUseAlternativeSpeedLimits);
    addWindowAction(m_ui->actionSetGlobalSpeedLimits);
    menu->addSeparator();
    addWindowAction(m_ui->actionResumeSession);
    addWindowAction(m_ui->actionPauseSession);
    menu->addSeparator();
    addWindowAction(m_ui->actionOptions);
    menu->addSeparator();
    auto *exit = menu->addAction(icon(u"application-exit"_s), tr("E&xit"));
    exit->setObjectName(u"trayExitAction"_s);
    connect(exit, &QAction::triggered, this, &MainWindow::trayExitRequested);
    const auto refresh = [this, toggle, manage, disconnect, exit]
    {
        const bool available = !QApplication::activeModalWidget();
        toggle->setText(isVisible() && !isMinimized() ? tr("Hide") : tr("Show"));
        toggle->setEnabled(available);
        exit->setEnabled(available);
        manage->setEnabled(available && !isUILocked());
        disconnect->setEnabled(available && !isUILocked() && m_connection->state() != Connection::State::Disconnected);
    };
    connect(menu, &QMenu::aboutToShow, menu, refresh);
    connect(m_connection, &Connection::dataReadyChanged, menu, refresh);
    refresh();
    return menu;
}

void Remote::MainWindow::createTransferView()
{
    auto *tabs = new HidableTabWidget(this);
    m_tabs = tabs;
    tabs->setObjectName(u"remoteMainTabs"_s);
    auto *splitter = new QSplitter(Qt::Horizontal, tabs);
    m_splitter = splitter;
    auto *vertical = new QSplitter(Qt::Vertical, splitter);
    vertical->setObjectName(u"detailsSplitter"_s);
    vertical->setChildrenCollapsible(false);
    vertical->setFrameShape(QFrame::NoFrame);
    createFilters();
    splitter->insertWidget(0, m_sidebar);
    splitter->setCollapsible(0, false);
    splitter->setStretchFactor(1, 1);

    m_proxy->setSourceModel(m_model);
    m_view->setObjectName(u"transferList"_s);
    m_view->setModel(m_proxy);
    m_view->setItemDelegate(new TransferListDelegate(m_view));
    m_view->setUniformRowHeights(true);
    m_view->setRootIsDecorated(false);
    m_view->setAllColumnsShowFocus(true);
    m_view->setSortingEnabled(true);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setItemsExpandable(false);
    m_view->setAutoScroll(true);
    m_view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_view->header()->setFirstSectionMovable(true);
    m_view->header()->setSectionsMovable(true);
    m_view->header()->setStretchLastSection(false);
    m_view->header()->setTextElideMode(Qt::ElideRight);
    // These are the official default hidden columns in TransferListWidget.
    for (int column = 0; column < TransferListModel::NB_COLUMNS; ++column)
    {
        const bool visible = (column == TransferListModel::TR_QUEUE_POSITION) || (column == TransferListModel::TR_NAME)
            || ((column >= TransferListModel::TR_SIZE) && (column <= TransferListModel::TR_RATIO)
                && (column != TransferListModel::TR_TOTAL_SIZE))
            || (column == TransferListModel::TR_CATEGORY) || (column == TransferListModel::TR_TAGS)
            || (column == TransferListModel::TR_AVAILABILITY);
        m_view->setColumnHidden(column, !visible);
    }
    m_view->setColumnWidth(TransferListModel::TR_NAME, 250);
    m_view->setColumnWidth(TransferListModel::TR_QUEUE_POSITION, 45);
    m_view->sortByColumn(TransferListModel::TR_NAME, Qt::AscendingOrder);
    auto *transferArea = new QWidget(vertical);
    auto *transferLayout = new QVBoxLayout(transferArea);
    transferLayout->setContentsMargins(0, 0, 0, 0);
    m_dataNotice = new QWidget(transferArea);
    auto *noticeLayout = new QHBoxLayout(m_dataNotice);
    m_dataNoticeText = new QLabel(m_dataNotice);
    m_dataNoticeText->setTextFormat(Qt::PlainText);
    m_dataNoticeText->setWordWrap(true);
    noticeLayout->addWidget(m_dataNoticeText, 1);
    m_retryConnection = new QPushButton(tr("Retry connection"), m_dataNotice);
    m_connectionReason = new QPushButton(tr("View reason"), m_dataNotice);
    noticeLayout->addWidget(m_retryConnection);
    noticeLayout->addWidget(m_connectionReason);
    connect(m_retryConnection, &QPushButton::clicked, this, [this]
    {
        if (m_retryConnection->isEnabled())
            emit connectionProfileRequested(m_connection->runtimeState().targetProfileId);
    });
    connect(m_connectionReason, &QPushButton::clicked, this, [this]
    {
        m_connectionBar->showPanelAt(m_dataNotice->mapToGlobal(QPoint()));
    });
    transferLayout->addWidget(m_dataNotice);
    m_transferPages = new QStackedWidget(transferArea);
    m_transferPages->setObjectName(u"transferListPages"_s);
    m_transferPages->addWidget(m_view);
    m_disconnectedMessage = new QLabel(tr("Disconnected from server"), m_transferPages);
    m_disconnectedMessage->setObjectName(u"disconnectedTransferMessage"_s);
    m_disconnectedMessage->setAlignment(Qt::AlignCenter);
    m_disconnectedMessage->setWordWrap(true);
    m_disconnectedMessage->setMargin(24);
    m_disconnectedMessage->setAutoFillBackground(true);
    m_disconnectedMessage->setBackgroundRole(QPalette::Base);
    m_disconnectedMessage->setForegroundRole(QPalette::PlaceholderText);
    QFont messageFont = m_disconnectedMessage->font();
    messageFont.setPointSizeF(std::max(18.0, messageFont.pointSizeF() * 2));
    messageFont.setWeight(QFont::Bold);
    messageFont.setItalic(true);
    m_disconnectedMessage->setFont(messageFont);
    m_transferPages->addWidget(m_disconnectedMessage);
    transferLayout->addWidget(m_transferPages, 1);
    vertical->addWidget(transferArea);
    m_propertiesWidget = new PropertiesWidget(m_connection, vertical);
    vertical->addWidget(m_propertiesWidget);
    vertical->setSizes({300, 200});
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
        [this](const QModelIndex &current) { updateCurrentTorrent(current); });
    connect(m_view, &QTreeView::doubleClicked, this, &MainWindow::activateTorrent);
    auto *activate = new QShortcut(QKeySequence(Qt::Key_Return), m_view);
    activate->setContext(Qt::WidgetShortcut);
    connect(activate, &QShortcut::activated, this, [this] { activateTorrent(m_view->currentIndex()); });
    applyPresentationSettings();
    connect(m_propertiesWidget, &PropertiesWidget::errorOccurred, this,
        [this](const QString &message) { statusBar()->showMessage(message); });
    connect(m_propertiesWidget, &PropertiesWidget::messageReceived, this,
        [this](const QString &message) { statusBar()->showMessage(message, 5000); });
    tabs->addTab(splitter, icon(u"folder-remote"_s), tr("Transfers"));
    m_ui->centralWidgetLayout->addWidget(tabs);
    splitter->setSizes({190, 724});

    auto *filterWidget = new QWidget(this);
    auto *layout = new QHBoxLayout(filterWidget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addStretch();
    auto *filter = new LineEdit(filterWidget);
    m_filter = filter;
    m_filter->setObjectName(u"torrentFilter"_s);
    m_filter->setPlaceholderText(tr("Filter torrents..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->setFixedWidth(200);
    m_filterColumn = new QComboBox(filterWidget);
    m_filterColumn->setObjectName(u"filterColumn"_s);
    for (const int column : {TransferListModel::TR_NAME, TransferListModel::TR_SAVE_PATH,
                            TransferListModel::TR_INFOHASH_V1, TransferListModel::TR_INFOHASH_V2})
    {
        m_filterColumn->addItem(m_model->headerData(column, Qt::Horizontal).toString(), column);
    }
    layout->addWidget(m_filter);
    layout->addWidget(new QLabel(tr("Filter by:"), filterWidget));
    layout->addWidget(m_filterColumn);
    auto *spacer = new QWidget(this);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_filterSpacer = m_ui->toolBar->insertWidget(m_ui->actionLock, spacer);
    m_filterAction = m_ui->toolBar->insertWidget(m_ui->actionLock, filterWidget);
    connect(filter, &LineEdit::textUpdated, m_proxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(m_filterColumn, &QComboBox::currentIndexChanged, this, [this]
    {
        m_proxy->setFilterKeyColumn(m_filterColumn->currentData().toInt());
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, &MainWindow::updateActions);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QWidget::customContextMenuRequested, this, &MainWindow::showTaskMenu);
    m_view->header()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view->header(), &QWidget::customContextMenuRequested, this, &MainWindow::showColumnsMenu);
    const auto focusFilter = [this]
    {
        if (!transfersCurrent())
            return;
        if ((m_filter->hasFocus() || !m_filter->isVisible()) && m_propertiesWidget->focusContentFilter())
            return;
        if (m_filter->isVisible())
        {
            m_filter->setFocus();
            m_filter->selectAll();
        }
    };
    new QShortcut(QKeySequence::Find, this, this, focusFilter);
    new QShortcut(Qt::CTRL | Qt::Key_E, this, this, focusFilter);
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), m_filter);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, m_filter, &QLineEdit::clear);
}

void Remote::MainWindow::createFilters()
{
    m_sidebar = new QWidget(this);
    m_sidebar->setObjectName(u"filtersSidebar"_s);
    m_sidebar->setBackgroundRole(QPalette::Base);
    auto *scroll = new QScrollArea(m_sidebar);
    auto *sidebarLayout = new QVBoxLayout(m_sidebar);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    sidebarLayout->addWidget(scroll);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *contents = new QWidget(scroll);
    auto *layout = new QVBoxLayout(contents);
    layout->setContentsMargins(0, 2, 0, 0);
    layout->setSpacing(2);
    layout->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_statusFilter = filterList(contents, u"statusFilter"_s);
    for (size_t i = 0; i < STATUS_NAMES.size(); ++i)
    {
        auto *item = new QListWidgetItem(icon(QLatin1StringView(STATUS_ICONS.at(i))), {}, m_statusFilter);
        item->setData(Qt::UserRole, static_cast<int>(i));
    }
    m_statusFilter->setCurrentRow(0);
    m_categoryFilter = new QTreeWidget(contents);
    m_categoryFilter->setObjectName(u"categoryFilter"_s);
    m_categoryFilter->setHeaderHidden(true);
    m_categoryFilter->setFrameShape(QFrame::NoFrame);
    m_categoryFilter->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_categoryFilter->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_categoryFilter->setUniformRowHeights(true);
    m_categoryFilter->setIconSize({16, 16});
    m_categoryFilter->setIndentation(0);
    m_categoryFilter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_categoryFilter, &QTreeWidget::itemExpanded, this, [this] { resizeCategoryFilter(m_categoryFilter); });
    connect(m_categoryFilter, &QTreeWidget::itemCollapsed, this, [this] { resizeCategoryFilter(m_categoryFilter); });
    m_tagFilter = filterList(contents, u"tagFilter"_s);
    m_trackerStatusFilter = filterList(contents, u"trackerStatusFilter"_s);
    m_trackerFilter = filterList(contents, u"trackerFilter"_s);
    const auto addSection = [this, contents, layout](const QString &name, QWidget *list, const std::function<void(bool)> &toggle)
    {
        auto *section = new TransferListFiltersWidgetItem(name, list, contents);
        section->setObjectName(list->objectName() + u"Section");
        m_filterSections.append(section);
        section->setChecked(true);
        connect(section, &TransferListFiltersWidgetItem::toggled, this, toggle);
        layout->addWidget(section);
    };
    addSection(tr("Status"), m_statusFilter, [this](const bool enabled)
    {
        m_proxy->setStatus(enabled ? static_cast<TransferListProxy::Status>(m_statusFilter->currentRow()) : TransferListProxy::Status::All);
    });
    addSection(tr("Categories"), m_categoryFilter, [this](const bool enabled)
    {
        const auto *item = enabled ? m_categoryFilter->currentItem() : nullptr;
        m_proxy->setCategory((!m_categoryFilter->isHidden() && item && item->data(0, Qt::UserRole).isValid())
            ? std::optional<QString>(item->data(0, Qt::UserRole).toString()) : std::nullopt);
    });
    addSection(tr("Tags"), m_tagFilter, [this](const bool enabled)
    {
        const auto *item = enabled ? m_tagFilter->currentItem() : nullptr;
        m_proxy->setTag((!m_tagFilter->isHidden() && item && item->data(Qt::UserRole).isValid())
            ? std::optional<QString>(item->data(Qt::UserRole).toString()) : std::nullopt);
    });
    addSection(tr("Trackers"), m_trackerFilter, [this](bool) { applyTrackerFilter(); });
    addSection(tr("Tracker status"), m_trackerStatusFilter, [this](bool) { applyTrackerFilter(); });
    layout->addStretch();
    scroll->setWidget(contents);
    connect(m_trackerStatusFilter, &QListWidget::currentRowChanged, this, &MainWindow::applyTrackerFilter);
    connect(m_trackerFilter, &QListWidget::currentRowChanged, this, &MainWindow::applyTrackerFilter);
    connect(m_statusFilter, &QListWidget::currentRowChanged, this, [this](const int row)
    {
        if (row >= 0)
            m_proxy->setStatus(static_cast<TransferListProxy::Status>(row));
    });
    connect(m_categoryFilter, &QTreeWidget::currentItemChanged, this, [this]
    {
        const auto *item = m_categoryFilter->currentItem();
        m_proxy->setCategory((!m_categoryFilter->isHidden() && item && item->data(0, Qt::UserRole).isValid())
            ? std::optional<QString>(item->data(0, Qt::UserRole).toString()) : std::nullopt);
    });
    connect(m_tagFilter, &QListWidget::currentRowChanged, this, [this]
    {
        const auto *item = m_tagFilter->currentItem();
        m_proxy->setTag((!m_tagFilter->isHidden() && item && item->data(Qt::UserRole).isValid())
            ? std::optional<QString>(item->data(Qt::UserRole).toString()) : std::nullopt);
    });
    m_categoryFilter->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tagFilter->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_categoryFilter, &QWidget::customContextMenuRequested, this,
        [this](const QPoint &point) { showLabelManagementMenu(false, point); });
    connect(m_tagFilter, &QWidget::customContextMenuRequested, this,
        [this](const QPoint &point) { showLabelManagementMenu(true, point); });
    for (auto *filter : {m_statusFilter, m_trackerFilter})
    {
        filter->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(filter, &QWidget::customContextMenuRequested, this,
            [this, filter](const QPoint &point) { showSidebarMenu(filter, point); });
    }
}

void Remote::MainWindow::updateFilters()
{
    const auto &torrents = m_connection->store()->torrents();
    for (size_t status = 0; status < STATUS_NAMES.size(); ++status)
    {
        int count = torrents.size();
        if (status != 0)
        {
            count = 0;
            for (const QJsonObject &torrent : torrents)
                count += TransferListProxy::matchesStatus(torrent, static_cast<TransferListProxy::Status>(status));
        }
        m_statusFilter->item(static_cast<int>(status))->setText(tr("%1 (%2)").arg(tr(STATUS_NAMES.at(status))).arg(count));
        setThemedIcon(m_statusFilter->item(static_cast<int>(status)), QLatin1StringView(STATUS_ICONS.at(status)));
        m_statusFilter->item(static_cast<int>(status))->setHidden(m_hideZeroStatusFilters && (count == 0)
            && (status != 0) && (static_cast<int>(status) != m_statusFilter->currentRow()));
    }
    resizeFilter(m_statusFilter);
    // Count tags once per snapshot instead of scanning every torrent per tag.
    QHash<QString, int> tagCounts;
    int untagged = 0;
    for (const QJsonObject &torrent : torrents)
    {
        QStringList tags = torrent.value(u"tags"_s).toString().split(u',', Qt::SkipEmptyParts);
        for (QString &tag : tags)
            tag = tag.trimmed();
        untagged += tags.isEmpty();
        tags.removeDuplicates();
        for (const QString &tag : tags)
        {
            if (!tag.isEmpty())
                ++tagCounts[tag];
        }
    }
    QStringList names = m_connection->store()->tags();
    names.append(tagCounts.keys());
    for (QString &name : names)
        name = name.trimmed();
    names.removeAll({});
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    {
        const QSignalBlocker blocker(m_tagFilter);
        bool rebuild = m_tagFilter->count() != names.size() + 2;
        for (int row = 0; !rebuild && (row < names.size()); ++row)
            rebuild = m_tagFilter->item(row + 2)->data(Qt::UserRole).toString() != names.at(row);
        if (rebuild)
        {
            const QVariant previous = m_tagFilter->currentItem()
                ? m_tagFilter->currentItem()->data(Qt::UserRole) : QVariant();
            m_tagFilter->clear();
            setThemedIcon(new QListWidgetItem(m_tagFilter), u"tags"_s);
            auto *empty = new QListWidgetItem(m_tagFilter);
            empty->setData(Qt::UserRole, QString());
            setThemedIcon(empty, u"tags"_s);
            for (const QString &name : names)
            {
                auto *item = new QListWidgetItem(m_tagFilter);
                item->setData(Qt::UserRole, name);
                setThemedIcon(item, u"tags"_s);
            }
            int selected = 0;
            for (int row = 1; row < m_tagFilter->count(); ++row)
            {
                if (previous.isValid() && (m_tagFilter->item(row)->data(Qt::UserRole) == previous))
                    selected = row;
            }
            m_tagFilter->setCurrentRow(selected);
        }
        m_tagFilter->item(0)->setText(tr("All (%1)").arg(torrents.size()));
        m_tagFilter->item(1)->setText(tr("%1 (%2)").arg(tr("Untagged")).arg(untagged));
        for (int row = 0; row < names.size(); ++row)
            m_tagFilter->item(row + 2)->setText(tr("%1 (%2)").arg(names.at(row)).arg(tagCounts.value(names.at(row))));
        resizeFilter(m_tagFilter);
    }
    updateCategoryFilter();
    const auto *category = m_categoryFilter->currentItem();
    m_proxy->setCategory((!m_categoryFilter->isHidden() && category && category->data(0, Qt::UserRole).isValid())
        ? std::optional<QString>(category->data(0, Qt::UserRole).toString()) : std::nullopt);
    const auto *tag = m_tagFilter->currentItem();
    m_proxy->setTag((!m_tagFilter->isHidden() && tag && tag->data(Qt::UserRole).isValid())
        ? std::optional<QString>(tag->data(Qt::UserRole).toString()) : std::nullopt);
    updateTrackerFilter();
    const auto *store = m_connection->store();
    m_filterCategories = store->categories();
    m_filterTags = store->tags();
    m_filterTrackers = store->trackers();
    m_filterHasTrackerMap = store->hasTrackerMap();
}

bool Remote::MainWindow::trayEnabled() const
{
    return QSystemTrayIcon::isSystemTrayAvailable()
        && (!m_settings || m_settings->value(u"GUI/ShowTray"_s, true).toBool());
}

void Remote::MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_settings && m_settings->value(u"GUI/CloseToTray"_s, true).toBool()
        && trayEnabled())
    {
        event->ignore();
        hide();
        return;
    }
    QMainWindow::closeEvent(event);
}

void Remote::MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if ((event->type() == QEvent::WindowStateChange) && isMinimized()
        && m_settings && m_settings->value(u"GUI/MinimizeToTray"_s, false).toBool()
        && trayEnabled())
    {
        QTimer::singleShot(0, this, [this]
        {
            if (isMinimized())
                hide();
        });
    }
    if ((event->type() == QEvent::PaletteChange) && m_trackerFilter)
        updateFilters();
}

void Remote::MainWindow::updateCategoryFilter()
{
    const QVariant previous = m_categoryFilter->currentItem()
        ? m_categoryFilter->currentItem()->data(0, Qt::UserRole) : QVariant();
    QSet<QString> expanded;
    for (QTreeWidgetItemIterator it(m_categoryFilter); *it; ++it)
    {
        if ((*it)->isExpanded())
            expanded.insert((*it)->data(0, Qt::UserRole).toString());
    }
    const bool first = m_categoryFilter->topLevelItemCount() == 0;
    const QSignalBlocker blocker(m_categoryFilter);
    const auto &torrents = m_connection->store()->torrents();
    QStringList names = m_connection->store()->categories().keys();
    QHash<QString, int> counts;
    int empty = 0;
    for (const auto &torrent : torrents)
    {
        const QString name = torrent.value(u"category"_s).toString();
        if (name.isEmpty())
        {
            ++empty;
            continue;
        }
        names.append(name);
        ++counts[name];
        for (qsizetype slash = name.indexOf(u'/'); slash >= 0; slash = name.indexOf(u'/', slash + 1))
            ++counts[name.left(slash)];
    }
    names.removeAll({});
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    // Retain tree items and expansion/scroll state when only counts change.
    if (!first && (m_categoryNames == names))
    {
        m_categoryFilter->topLevelItem(0)->setText(0, tr("All (%1)").arg(torrents.size()));
        m_categoryFilter->topLevelItem(1)->setText(0, tr("%1 (%2)").arg(tr("Uncategorized")).arg(empty));
        for (QTreeWidgetItemIterator it(m_categoryFilter); *it; ++it)
        {
            const QString path = (*it)->data(0, Qt::UserRole).toString();
            if (!path.isEmpty())
                (*it)->setText(0, tr("%1 (%2)").arg(path.section(u'/', -1)).arg(counts.value(path)));
        }
        resizeCategoryFilter(m_categoryFilter);
        return;
    }
    m_categoryNames = names;
    const bool hasSubcategories = std::any_of(names.cbegin(), names.cend(), [](const QString &name)
    {
        return name.contains(u'/');
    });
    if (hasSubcategories)
        m_categoryFilter->resetIndentation();
    else
        m_categoryFilter->setIndentation(0);
    m_categoryFilter->clear();
    auto *all = new QTreeWidgetItem(m_categoryFilter, {tr("All (%1)").arg(torrents.size())});
    setThemedIcon(all, u"view-categories"_s);
    auto *uncategorized = new QTreeWidgetItem(m_categoryFilter);
    uncategorized->setData(0, Qt::UserRole, QString());
    setThemedIcon(uncategorized, u"view-categories"_s);
    uncategorized->setText(0, tr("%1 (%2)").arg(tr("Uncategorized")).arg(empty));
    QHash<QString, QTreeWidgetItem *> items;
    QTreeWidgetItem *selected = previous.isValid() && previous.toString().isEmpty() ? uncategorized : all;
    for (const QString &name : names)
    {
        QString path;
        QTreeWidgetItem *parent = nullptr;
        for (const QString &component : name.split(u'/', Qt::SkipEmptyParts))
        {
            path += path.isEmpty() ? component : u'/' + component;
            auto *item = items.value(path);
            if (!item)
            {
                item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_categoryFilter);
                item->setData(0, Qt::UserRole, path);
                setThemedIcon(item, u"view-categories"_s);
                item->setText(0, tr("%1 (%2)").arg(component).arg(counts.value(path)));
                item->setExpanded(first || expanded.contains(path));
                items.insert(path, item);
            }
            if (previous.isValid() && (previous.toString() == path))
                selected = item;
            parent = item;
        }
    }
    m_categoryFilter->setCurrentItem(selected);
    resizeCategoryFilter(m_categoryFilter);
}

void Remote::MainWindow::updateTrackerFilter()
{
    const auto &torrents = m_connection->store()->torrents();
    const auto &trackers = m_connection->store()->trackers();
    m_trackerHosts.clear();
    for (auto it = trackers.begin(); it != trackers.end(); ++it)
    {
        const QString host = QUrl(it.key()).host().toLower();
        if (host.isEmpty())
            continue;
        for (const QJsonValue &id : it.value().toArray())
        {
            if (torrents.contains(id.toString()))
                m_trackerHosts[host].insert(id.toString());
        }
    }
    // Legacy servers only expose the primary tracker in the task summary.
    if (!m_connection->store()->hasTrackerMap())
    {
        for (auto it = torrents.cbegin(); it != torrents.cend(); ++it)
        {
            const QString host = QUrl(it.value().value(u"tracker"_s).toString()).host().toLower();
            if (!host.isEmpty())
                m_trackerHosts[host].insert(it.key());
        }
    }
    const QVariant previous = m_trackerFilter->currentItem() ? m_trackerFilter->currentItem()->data(Qt::UserRole) : QVariant();
    const QVariant previousStatus = m_trackerStatusFilter->currentItem()
        ? m_trackerStatusFilter->currentItem()->data(Qt::UserRole) : QVariant();
    const QSignalBlocker statusBlocker(m_trackerStatusFilter);
    m_trackerStatusFilter->clear();
    const bool separate = m_settings && m_settings->value(u"GUI/SeparateTrackerStatus"_s, false).toBool();
    for (auto *section : m_filterSections)
    {
        if (section->objectName() == m_trackerStatusFilter->objectName() + u"Section"_s
            || section->isAncestorOf(m_trackerStatusFilter))
            section->setVisible(separate);
    }
    const QSignalBlocker blocker(m_trackerFilter);
    m_trackerFilter->clear();
    QSet<QString> tracked;
    for (const auto &ids : m_trackerHosts)
        tracked.unite(ids);
    const auto add = [this, separate](const QString &label, const QString &iconName, const QVariant &key, int count)
    {
        auto *item = new QListWidgetItem(icon(iconName), tr("%1 (%2)").arg(label).arg(count),
            separate && key.isValid() && key.typeId() == QMetaType::Int ? m_trackerStatusFilter : m_trackerFilter);
        item->setData(Qt::UserRole, key);
    };
    add(tr("All"), u"trackers"_s, {}, torrents.size());
    if (separate)
        new QListWidgetItem(icon(u"trackers"_s), tr("All"), m_trackerStatusFilter);
    add(tr("Trackerless"), u"trackerless"_s, 1, torrents.size() - tracked.size());
    const std::array<const char *, 3> flags {"has_tracker_error", "has_other_announce_error", "has_tracker_warning"};
    const QStringList labels {tr("Tracker error"), tr("Other error"), tr("Warning")};
    for (size_t index = 0; index < flags.size(); ++index)
    {
        int count = 0;
        bool supported = torrents.isEmpty();
        for (const auto &torrent : torrents)
        {
            supported |= torrent.contains(QLatin1StringView(flags.at(index)));
            count += torrent.value(QLatin1StringView(flags.at(index))).toBool();
        }
        add(labels.at(index), (index == 2) ? u"tracker-warning"_s : u"tracker-error"_s, static_cast<int>(index) + 2, count);
        if (!supported)
        {
            auto *list = separate ? m_trackerStatusFilter : m_trackerFilter;
            auto *item = list->item(list->count() - 1);
            item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
            item->setToolTip(tr("This server does not report tracker status in task summaries."));
        }
    }
    QStringList hosts = m_trackerHosts.keys();
    hosts.sort(Qt::CaseInsensitive);
    for (const QString &host : hosts)
        add(host, u"trackers"_s, host, m_trackerHosts.value(host).size());
    int selected = 0;
    for (int row = 1; row < m_trackerFilter->count(); ++row)
    {
        if (previous.isValid() && (previous == m_trackerFilter->item(row)->data(Qt::UserRole))
                && m_trackerFilter->item(row)->flags().testFlag(Qt::ItemIsEnabled))
            selected = row;
    }
    m_trackerFilter->setCurrentRow(selected);
    resizeFilter(m_trackerFilter);
    if (separate)
    {
        int statusRow = 0;
        for (int row = 1; row < m_trackerStatusFilter->count(); ++row)
        {
            auto *item = m_trackerStatusFilter->item(row);
            if (item->flags().testFlag(Qt::ItemIsEnabled)
                && item->data(Qt::UserRole) == (previousStatus.isValid() ? previousStatus : previous))
                statusRow = row;
        }
        m_trackerStatusFilter->setCurrentRow(statusRow);
        resizeFilter(m_trackerStatusFilter);
    }
    applyTrackerFilter();
}

void Remote::MainWindow::applyTrackerFilter()
{
    const auto *item = m_trackerFilter->isHidden() ? nullptr : m_trackerFilter->currentItem();
    const auto *statusItem = m_trackerStatusFilter->isHidden() || m_trackerStatusFilter->parentWidget()->isHidden()
        ? nullptr : m_trackerStatusFilter->currentItem();
    const QVariant hostKey = item ? item->data(Qt::UserRole) : QVariant();
    const QVariant statusKey = statusItem ? statusItem->data(Qt::UserRole) : QVariant();
    const QVariant key = statusKey.isValid() ? statusKey : hostKey;
    if (!key.isValid())
    {
        m_proxy->setTrackerTorrentIDs(std::nullopt);
        return;
    }
    QSet<QString> ids;
    if (key.metaType().id() == QMetaType::QString)
        ids = m_trackerHosts.value(key.toString());
    else
    {
        const QStringList flags {u"has_tracker_error"_s, u"has_other_announce_error"_s, u"has_tracker_warning"_s};
        const auto &torrents = m_connection->store()->torrents();
        for (auto it = torrents.cbegin(); it != torrents.cend(); ++it)
        {
            if ((key.toInt() != 1) && it.value().value(flags.at(key.toInt() - 2)).toBool())
                ids.insert(it.key());
            else if (key.toInt() == 1)
                ids.insert(it.key());
        }
        if (key.toInt() == 1)
        {
            for (const auto &tracked : m_trackerHosts)
                ids.subtract(tracked);
        }
    }
    if (statusKey.isValid() && hostKey.typeId() == QMetaType::QString)
        ids.intersect(m_trackerHosts.value(hostKey.toString()));
    m_proxy->setTrackerTorrentIDs(std::move(ids));
}

void Remote::MainWindow::createStatusBar()
{
    m_statusBar = new StatusBar(m_connection, this);
    setStatusBar(m_statusBar);
    connect(m_statusBar, &StatusBarView::alternativeSpeedsButtonClicked, this, [this] { runOperation(Operation::ToggleSpeedLimits); });
    connect(m_statusBar, &StatusBarView::speedLimitsRequested, this, &MainWindow::showSpeedLimits);
}

void Remote::MainWindow::bindActions()
{
    // Actions with a remote implementation are enabled below.
    for (QAction *action : findChildren<QAction *>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (!action->isSeparator() && !action->menu() && action->objectName().startsWith(u"action"))
        {
            action->setEnabled(false);
            action->setToolTip({});
        }
    }
    const QList<QPair<QAction *, QString>> icons {
        {m_ui->actionOpen, u"list-add"_s}, {m_ui->actionDownloadFromURL, u"insert-link"_s},
        {m_ui->actionDelete, u"list-remove"_s}, {m_ui->actionStart, u"torrent-start"_s},
        {m_ui->actionStop, u"torrent-stop"_s}, {m_ui->actionPauseSession, u"pause-session"_s},
        {m_ui->actionResumeSession, u"torrent-start"_s}, {m_ui->actionTopQueuePos, u"go-top"_s},
        {m_ui->actionIncreaseQueuePos, u"go-up"_s}, {m_ui->actionDecreaseQueuePos, u"go-down"_s},
        {m_ui->actionBottomQueuePos, u"go-bottom"_s}, {m_ui->actionCreateTorrent, u"torrent-creator"_s},
        {m_ui->actionOptions, u"configure"_s}, {m_ui->actionLock, u"object-locked"_s},
        {m_ui->actionExit, u"application-exit"_s}, {m_ui->actionAbout, u"help-about"_s},
        {m_ui->actionUseAlternativeSpeedLimits, u"speedometer"_s},
        {m_ui->actionSetGlobalSpeedLimits, u"speedometer"_s}, {m_ui->actionStatistics, u"view-statistics"_s},
        {m_ui->actionDocumentation, u"help-contents"_s}
    };
    for (const auto &[action, name] : icons)
        setThemedIcon(action, name);
    m_ui->toolBar->setIconSize({24, 24});
    m_ui->toolBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_queueSeparator = m_ui->toolBar->insertSeparator(m_ui->actionTopQueuePos);
    m_queueMenuSeparator = m_ui->menuEdit->insertSeparator(m_ui->actionTopQueuePos);
    m_ui->actionLock->setText(tr("Lock Qbitra"));
    m_ui->actionLock->setEnabled(trayEnabled());
    auto *lockMenu = new QMenu(m_ui->menuView);
    lockMenu->addAction(tr("&Set Password"), this, &MainWindow::defineUILockPassword);
    lockMenu->addAction(tr("&Clear Password"), this, [this]
    {
        if (QMessageBox::question(this, tr("Clear the password"),
            tr("Are you sure you want to clear the password?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        m_lockPassword.clear();
        if (m_settings)
            m_settings->remove(u"Locking/password_PBKDF2"_s);
    });
    m_ui->actionLock->setMenu(lockMenu);
    connect(m_ui->actionLock, &QAction::triggered, this, &MainWindow::lockInterface);
    m_forceStart = new QAction(icon(u"torrent-start"_s), tr("Force start"), this);
    setThemedIcon(m_forceStart, u"torrent-start"_s);
    m_forceStart->setObjectName(u"actionForceStart"_s);
    m_ui->menuEdit->insertAction(m_ui->actionStop, m_forceStart);
    connect(m_forceStart, &QAction::triggered, this, [this] { runOperation(Operation::ForceStart); });
    m_ui->actionExit->setEnabled(true);
    m_ui->actionExit->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    connect(m_ui->actionExit, &QAction::triggered, this, &QCoreApplication::quit);
    auto *capabilities = m_ui->menuHelp->addAction(tr("Server capabilities…"), this, [this]
    {
        ServerCapabilitiesDialog dialog(m_connection, this);
        dialog.exec();
    });
    capabilities->setObjectName(u"actionServerCapabilities"_s);
    setThemedIcon(capabilities, u"network-server"_s);
    // Help -> About describes Qbitra itself and needs no remote connection.
    m_ui->actionAbout->setEnabled(true);
    m_ui->actionAbout->setToolTip({});
    m_ui->actionAbout->setMenuRole(QAction::AboutRole);
    connect(m_ui->actionAbout, &QAction::triggered, this, [this]
    {
        if (m_aboutDialog)
        {
            if (m_aboutDialog->isMinimized())
                m_aboutDialog->showNormal();
            m_aboutDialog->show();
            m_aboutDialog->raise();
            m_aboutDialog->activateWindow();
            return;
        }
        m_aboutDialog = new AboutDialog(this);
        m_aboutDialog->setAttribute(Qt::WA_DeleteOnClose);
        m_aboutDialog->show();
    });
#ifdef Q_OS_MACOS
    m_ui->actionCloseWindow->setEnabled(true);
    m_ui->actionCloseWindow->setShortcut(QKeySequence::Close);
    connect(m_ui->actionCloseWindow, &QAction::triggered, this, &QWidget::close);
    m_ui->actionMinimize->setEnabled(true);
    m_ui->actionMinimize->setShortcut(Qt::CTRL | Qt::Key_M);
    addAction(m_ui->actionMinimize);
    connect(m_ui->actionMinimize, &QAction::triggered, this, &QWidget::showMinimized);
#else
    m_ui->actionCloseWindow->setVisible(false);
#endif
    for (QAction *action : {m_ui->actionCheckForUpdates, m_ui->actionDonateMoney})
        action->setVisible(false);
    connect(m_ui->actionManageCookies, &QAction::triggered, this, [this]
    {
        ServerCookiesDialog dialog(m_connection, this);
        dialog.exec();
    });
    m_shutdownServerAction = m_ui->menuOptions->addAction(tr("Shut down remote qBittorrent…"), this, &MainWindow::shutdownServer);
    m_shutdownServerAction->setObjectName(u"remoteShutdownServer"_s);
    m_ui->menuAutoShutdownOnDownloadsCompletion->menuAction()->setVisible(false);
    m_ui->actionDocumentation->setEnabled(true);
    m_ui->actionDocumentation->setShortcut(QKeySequence::HelpContents);
    connect(m_ui->actionDocumentation, &QAction::triggered, this, []
    {
        QDesktopServices::openUrl(QUrl(u"https://github.com/qbittorrent/qBittorrent/wiki"_s));
    });
    for (QMenu *menu : {m_ui->menuHelp, m_ui->menuOptions})
    {
        bool previousSeparator = true;
        QAction *lastSeparator = nullptr;
        for (QAction *action : menu->actions())
        {
            if (!action->isVisible())
                continue;
            if (action->isSeparator())
            {
                action->setVisible(!previousSeparator);
                lastSeparator = action;
            }
            else
                lastSeparator = nullptr;
            previousSeparator = action->isSeparator();
        }
        if (lastSeparator)
            lastSeparator->setVisible(false);
    }
    connect(m_ui->actionOpen, &QAction::triggered, this, [this] { showAddTorrentDialog(true); });
    setAcceptDrops(true);
    new QShortcut(QKeySequence::Paste, m_view, this, [this]
    {
        if (!m_uiLocked && transfersCurrent())
            queueExternalTorrents(torrentSources(QApplication::clipboard()->mimeData()));
    }, Qt::WidgetShortcut);
    connect(m_ui->actionDownloadFromURL, &QAction::triggered, this, [this] { showAddTorrentDialog(false); });
    m_ui->actionOpen->setShortcut(QKeySequence::Open);
    m_ui->actionDownloadFromURL->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    const auto bindView = [this](QAction *action, QWidget *widget)
    {
        action->setEnabled(true);
        action->setChecked(true);
        action->setToolTip({});
        connect(action, &QAction::toggled, widget, &QWidget::setVisible);
    };
    bindView(m_ui->actionTopToolBar, m_ui->toolBar);
    connect(m_ui->actionTopToolBar, &QAction::toggled, this, [this](const bool shown)
    {
        if (!shown)
        {
            m_filter->clear();
            m_proxy->setFilterFixedString({});
        }
    });
    bindView(m_ui->actionShowStatusbar, statusBar());
    m_connectionAction = new QAction(tr("Connection"), this);
    m_connectionAction->setObjectName(u"actionConnection"_s);
    m_ui->menuFile->insertAction(m_ui->actionOpen, m_connectionAction);
    m_ui->menuFile->insertSeparator(m_ui->actionOpen);
    connect(m_connectionAction, &QAction::triggered, this, [this]
    {
        // Anchor on whichever entry is actually available: the open menu item,
        // the visible summary, or the menu bar itself.
        QPoint anchor;
        const QRect actionRect = m_ui->menuFile->actionGeometry(m_connectionAction);
        if (m_ui->menuFile->isVisible() && actionRect.isValid())
            anchor = m_ui->menuFile->mapToGlobal(actionRect.center());
        else if (m_connectionBar->isVisible())
            anchor = m_connectionBar->mapToGlobal(QPoint(0, 0));
        else if (auto *fileAction = m_ui->menuFile->menuAction();
            fileAction && menuBar()->isVisible() && menuBar()->actionGeometry(fileAction).isValid())
            anchor = menuBar()->mapToGlobal(menuBar()->actionGeometry(fileAction).center());
        else
            anchor = menuBar()->isVisible() ? menuBar()->mapToGlobal(QPoint(menuBar()->width(), menuBar()->height()))
                : frameGeometry().topLeft() + QPoint(width() / 2, height() / 3);
        m_connectionBar->showPanelAt(anchor);
    });
    m_connectionBarMenu = new QMenu(tr("Connection bar"), this);
    m_connectionBarMenu->setEnabled(m_settings);
    m_ui->menuView->insertMenu(m_ui->actionTopToolBar, m_connectionBarMenu);
    auto *visibilityGroup = new QActionGroup(m_connectionBarMenu);
    const QStringList visibilityLabels {tr("Always visible"), tr("Only when connection or data is not ready"), tr("Hidden")};
    for (int mode = 0; mode < visibilityLabels.size(); ++mode)
    {
        auto *action = m_connectionBarMenu->addAction(visibilityLabels[mode]);
        action->setCheckable(true);
        action->setData(mode);
        visibilityGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode]
        {
            m_connectionBar->setVisibility(static_cast<ConnectionBar::Visibility>(mode));
            // The QAction changes before saving; restore the committed selection on failure.
            applyConnectionBarSettings();
        });
    }
    connect(m_ui->actionShowStatusbar, &QAction::toggled, this, &MainWindow::applyConnectionBarSettings);
    applyConnectionBarSettings();
    bindView(m_ui->actionShowFiltersSidebar, m_sidebar);
    m_ui->actionSpeedInTitleBar->setEnabled(true);
    m_ui->actionSpeedInTitleBar->setToolTip(tr("Show Transfer Speed in Title Bar"));
    connect(m_ui->actionSpeedInTitleBar, &QAction::toggled, this, &MainWindow::updateStatus);
    m_recheck = new QAction(icon(u"force-recheck"_s), tr("Force recheck"), this);
    m_recheck->setObjectName(u"actionRecheck"_s);
    connect(m_recheck, &QAction::triggered, this, [this] { runOperation(Operation::Recheck); });
    connect(m_ui->actionStart, &QAction::triggered, this, [this] { runOperation(Operation::Start); });
    connect(m_ui->actionStop, &QAction::triggered, this, [this] { runOperation(Operation::Stop); });
    connect(m_ui->actionPauseSession, &QAction::triggered, this, [this] { runOperation(Operation::PauseSession); });
    connect(m_ui->actionResumeSession, &QAction::triggered, this, [this] { runOperation(Operation::ResumeSession); });
    connect(m_ui->actionDelete, &QAction::triggered, this, [this] { deleteSelection(); });
    const QList<QPair<QAction *, Operation>> queueActions {
        {m_ui->actionTopQueuePos, Operation::QueueTop}, {m_ui->actionIncreaseQueuePos, Operation::QueueUp},
        {m_ui->actionDecreaseQueuePos, Operation::QueueDown}, {m_ui->actionBottomQueuePos, Operation::QueueBottom}
    };
    for (const auto &[action, operation] : queueActions)
        connect(action, &QAction::triggered, this, [this, operation] { runOperation(operation); });
    connect(m_ui->actionUseAlternativeSpeedLimits, &QAction::triggered, this, [this] { runOperation(Operation::ToggleSpeedLimits); });
    // Reuse the existing limits action in Tools so the status-bar entry is
    // equally reachable from the keyboard, including when the bar is hidden.
    m_ui->menuOptions->insertAction(m_ui->actionOptions, m_ui->actionSetGlobalSpeedLimits);
    connect(m_ui->actionSetGlobalSpeedLimits, &QAction::triggered, this, &MainWindow::showSpeedLimits);
    connect(m_ui->actionOptions, &QAction::triggered, this, &MainWindow::showOptions);
    m_ui->actionOptions->setShortcut(Qt::ALT | Qt::Key_O);
    connect(m_ui->actionStatistics, &QAction::triggered, this, &MainWindow::showStatistics);
    m_ui->actionStatistics->setShortcut(Qt::CTRL | Qt::Key_I);
    connect(m_ui->actionCreateTorrent, &QAction::triggered, this, &MainWindow::showTorrentCreator);
    m_ui->actionCreateTorrent->setShortcut(QKeySequence::New);
    new QShortcut(Qt::ALT | Qt::Key_1, this, this, [this] { m_tabs->setCurrentWidget(m_splitter); });
    m_searchAction = new QAction(tr("&Search Engine"), this);
    m_searchAction->setObjectName(u"actionRemoteSearchEngine"_s);
    m_searchAction->setCheckable(true);
    setThemedIcon(m_searchAction, u"edit-find"_s);
    m_ui->menuView->insertAction(m_ui->actionRSSReader, m_searchAction);
    for (const auto &[action, shortcut] : {std::pair {m_searchAction, Qt::ALT | Qt::Key_2},
             std::pair {m_ui->actionRSSReader, Qt::ALT | Qt::Key_3},
             std::pair {m_ui->actionExecutionLogs, Qt::ALT | Qt::Key_4}})
    {
        action->setChecked(false);
        connect(action, &QAction::toggled, this, [this, action](const bool shown) { toggleRemotePage(action, shown); });
        new QShortcut(shortcut, this, this, [this, action]
        {
            if (!action->isEnabled())
                return;
            if (action->isChecked())
                toggleRemotePage(action, true);
            else
                action->setChecked(true);
        });
    }
    m_ui->actionTopQueuePos->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Plus));
    m_ui->actionIncreaseQueuePos->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Plus));
    m_ui->actionDecreaseQueuePos->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    m_ui->actionBottomQueuePos->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Minus));
    m_ui->actionStart->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_S));
    m_ui->actionStop->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    m_ui->actionPauseSession->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P));
    m_ui->actionResumeSession->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
#ifdef Q_OS_MACOS
    const QKeySequence deleteKey = Qt::Key_Backspace;
    const QKeySequence deleteFilesKey = Qt::CTRL | Qt::Key_Backspace;
#else
    const QKeySequence deleteKey = QKeySequence::Delete;
    const QKeySequence deleteFilesKey = Qt::SHIFT | Qt::Key_Delete;
#endif
    m_ui->actionDelete->setShortcut(deleteKey);
    m_ui->actionDelete->setShortcutContext(Qt::WidgetShortcut);
    auto *deleteShortcut = new QShortcut(deleteKey, m_view, this, [this] { deleteSelection(); }, Qt::WidgetShortcut);
    auto *deleteFilesShortcut = new QShortcut(deleteFilesKey, m_view, this, [this] { deleteSelection(true); }, Qt::WidgetShortcut);
    deleteShortcut->setAutoRepeat(false);
    deleteFilesShortcut->setAutoRepeat(false);
    m_ui->toolBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_ui->toolBar, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        QMenu menu(this);
        QActionGroup group(&menu);
        const std::array<const char *, 5> names {"Icons only", "Text only", "Text beside icons", "Text under icons", "Follow system style"};
        for (int style = 0; style < static_cast<int>(names.size()); ++style)
        {
            auto *action = menu.addAction(tr(names.at(style)));
            group.addAction(action);
            action->setCheckable(true);
            action->setChecked(m_ui->toolBar->toolButtonStyle() == style);
            connect(action, &QAction::triggered, this, [this, style]
            {
                m_ui->toolBar->setToolButtonStyle(static_cast<Qt::ToolButtonStyle>(style));
            });
        }
        menu.exec(m_ui->toolBar->mapToGlobal(point));
    });
}

QStringList Remote::MainWindow::selectedIDs() const
{
    QStringList ids;
    for (const QModelIndex &index : m_view->selectionModel()->selectedRows())
        ids.append(index.data(TransferListModel::TorrentIDRole).toString());
    ids.removeDuplicates();
    return ids;
}

void Remote::MainWindow::updateActions()
{
    const bool connected = m_connection->dataReady();
    const bool ready = connected && m_pending.isEmpty();
    const bool selected = ready && transfersCurrent() && !selectedIDs().isEmpty();
    m_filterAction->setVisible(transfersCurrent());
    m_filterSpacer->setVisible(transfersCurrent());
    m_forceStart->setEnabled(selected);
    m_ui->actionOpen->setEnabled(connected);
    m_ui->actionOpen->setToolTip(tr("Upload local .torrent files to the remote server"));
    m_ui->actionDownloadFromURL->setEnabled(connected);
    m_ui->actionDownloadFromURL->setToolTip(tr("Add links for the remote server to download"));
    const bool queueing = m_connection->store()->serverState().value(u"queueing"_s).toBool();
    for (QAction *action : {m_ui->actionTopQueuePos, m_ui->actionIncreaseQueuePos, m_ui->actionDecreaseQueuePos, m_ui->actionBottomQueuePos})
    {
        action->setEnabled(selected && queueing);
        action->setVisible(queueing);
        action->setToolTip(queueing ? action->text().remove(u'&') : tr("Enable torrent queueing on the remote server to use this action."));
    }
    m_queueSeparator->setVisible(queueing);
    m_queueMenuSeparator->setVisible(queueing);
    m_view->setColumnHidden(TransferListModel::TR_QUEUE_POSITION, !queueing || !m_queueColumnVisible);
    m_ui->actionUseAlternativeSpeedLimits->setEnabled(ready);
    m_ui->actionUseAlternativeSpeedLimits->setChecked(m_connection->store()->serverState().value(u"use_alt_speed_limits"_s).toBool());
    m_ui->actionUseAlternativeSpeedLimits->setToolTip(tr("Alternative Speed Limits"));
    m_ui->actionSetGlobalSpeedLimits->setEnabled(ready);
    m_ui->actionSetGlobalSpeedLimits->setToolTip(tr("Global Speed Limits"));
    m_ui->actionOptions->setEnabled(true);
    m_ui->actionOptions->setToolTip(tr("Client appearance and remote server settings"));
    m_statusBar->setCommandReady(ready);
    for (QAction *action : {m_ui->actionStart, m_ui->actionStop, m_ui->actionDelete, m_recheck})
    {
        action->setEnabled(selected);
        action->setToolTip(action->text().remove(u'&'));
    }
    const auto &profile = m_connection->profile();
    const auto available = [connected, &profile](const Operation operation)
        { return connected && profile && profile->endpoint(operation).has_value(); };
    m_searchAction->setEnabled(available(Operation::SearchStart));
    m_ui->actionManageCookies->setEnabled(available(Operation::ServerCookies));
    m_shutdownServerAction->setEnabled(available(Operation::ShutdownServer));
    for (const auto &[action, feature] : {std::pair {m_ui->actionRSSReader, Feature::RSS},
             std::pair {m_ui->actionExecutionLogs, Feature::Logs},
             std::pair {m_ui->actionCreateTorrent, Feature::TorrentCreator}})
    {
        const bool supported = connected && profile && profile->supports(feature);
        action->setEnabled(supported);
        action->setToolTip(supported ? action->text().remove(u'&')
            : connected ? tr("qBittorrent %1 does not support this feature.").arg(
                redactSensitiveInfo(m_connection->applicationVersion()))
                        : tr("Connect to a server to use this feature."));
        if (!supported && action->isCheckable())
            action->setChecked(false);
    }
    m_ui->actionStatistics->setEnabled(connected);
    m_ui->actionStatistics->setToolTip(m_ui->actionStatistics->text().remove(u'&'));
    for (const auto &[action, operation] : {std::pair {m_ui->actionPauseSession, Operation::PauseSession},
                                           std::pair {m_ui->actionResumeSession, Operation::ResumeSession}})
    {
        const bool supported = profile && profile->endpoint(operation).has_value();
        action->setEnabled(ready && supported);
        action->setToolTip(supported ? action->text().remove(u'&') : tr("This server does not support session pause/resume."));
    }
    const bool paused = m_connection->store()->serverState().value(u"session_state"_s).toBool();
    m_ui->actionPauseSession->setVisible(profile && profile->endpoint(Operation::PauseSession) && !paused);
    m_ui->actionResumeSession->setVisible(profile && profile->endpoint(Operation::ResumeSession) && paused);
}

bool Remote::MainWindow::transfersCurrent() const
{
    return m_tabs->currentWidget() == m_splitter;
}

QString Remote::MainWindow::serverIdentity() const
{
    const QString endpoint = m_connection->serverUrl().toDisplayString();
    if (endpoint.isEmpty())
        return m_lastServerIdentity.isEmpty() ? tr("No server selected") : m_lastServerIdentity;
    const QString name = m_connection->serverDisplayName();
    return (name == endpoint) ? endpoint : u"%1 (%2)"_s.arg(name, endpoint);
}

void Remote::MainWindow::updateStatus()
{
    m_transferPages->setCurrentWidget(m_connection->state() == Connection::State::Disconnected
        ? static_cast<QWidget *>(m_disconnectedMessage) : m_view);
    const auto &runtime = m_connection->runtimeState();
    const bool stale = !m_connection->dataReady() && runtime.lastSynchronized.isValid();
    const bool loading = !m_connection->dataReady()
        && (m_connection->attemptingConnection() || m_connection->synchronizingData());
    QString notice;
    if (stale)
    {
        notice = tr("Not updated · Last synchronized %1").arg(
            Remote::numberDateLocale().toString(runtime.lastSynchronized.toLocalTime(), QLocale::ShortFormat));
        if (loading)
            notice += tr(" · Restoring data");
    }
    else if (loading)
        notice = tr("Synchronizing data");
    else if (!m_connection->dataReady() && m_connection->state() != Connection::State::Disconnected)
        notice = tr("Data unavailable — not synchronized");
    if (runtime.unconfirmedOperations > 0)
    {
        const QString unconfirmed = tr("Operation result unconfirmed — check it after the connection recovers.");
        notice = notice.isEmpty() ? unconfirmed : notice + u'\n' + unconfirmed;
    }
    m_dataNoticeText->setText(notice);
    m_dataNotice->setVisible(!notice.isEmpty());
    m_retryConnection->setVisible(stale || !runtime.errorMessage.isEmpty());
    m_retryConnection->setEnabled(!m_connection->attemptingConnection() && !m_connection->synchronizingData()
        && !runtime.preparingProfile && !m_connectionBar->primaryActionText().isEmpty());
    m_connectionReason->setVisible(stale || !runtime.errorMessage.isEmpty());
    m_connectionReason->setEnabled(!runtime.errorMessage.isEmpty());
    QString status;
    switch (m_connection->state())
    {
    case Connection::State::Connected: status = tr("Connected"); break;
    case Connection::State::Reconnecting: status = tr("Reconnecting — showing cached tasks"); break;
    case Connection::State::AuthenticationRequired: status = tr("Authentication required — showing cached tasks"); break;
    case Connection::State::Failed: status = tr("Connection failed — showing cached tasks"); break;
    case Connection::State::Disconnected: status = tr("Disconnected"); break;
    default: status = tr("Connecting"); break;
    }
    const QString identity = serverIdentity();
    if (!m_connection->serverUrl().isEmpty())
        m_lastServerIdentity = identity;
    m_connectionBar->setVisible(m_connectionBar->shouldShow());
    const bool disconnected = m_connection->state() == Connection::State::Disconnected;
    QString title = disconnected ? u"Qbitra"_s : m_connectionBar->detailedTitle()
        ? tr("Qbitra — %1 — %2").arg(identity, status)
        : tr("Qbitra - %1").arg(m_connectionBar->displayName());
    if (!disconnected && !m_connectionBar->detailedTitle() && !m_connection->dataReady())
        title += u" - "_s + status;
    if ((m_connection->dataReady()) && m_ui->actionSpeedInTitleBar->isChecked())
    {
        const QJsonObject &state = m_connection->store()->serverState();
        const auto speed = [&state](const QString &field)
        {
            const QJsonValue value = state.value(field);
            return TransferListModel::friendlyUnit(value.isDouble() ? value.toDouble() : -1, true);
        };
        title = tr("[D: %1, U: %2] %3", "D = Download; U = Upload; %3 is the rest of the window title")
            .arg(speed(u"dl_info_speed"_s), speed(u"up_info_speed"_s), title);
    }
    setWindowTitle(redactSensitiveInfo(title));
}

void Remote::MainWindow::applyConnectionBarSettings()
{
    m_connectionBar->updatePresentation();
    m_connectionBarMenu->setTitle(m_ui->actionShowStatusbar->isChecked()
        ? tr("Connection bar") : tr("Connection bar (status bar is hidden)"));
    for (auto *action : m_connectionBarMenu->actions())
        action->setChecked(action->data().toInt() == static_cast<int>(m_connectionBar->visibility()));
    updateStatus();
}

namespace
{
    QByteArray lockPasswordKey(const QString &password, const QByteArray &salt)
    {
        return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha512, password.toUtf8(),
            salt, 100000, 64);
    }
}

bool Remote::MainWindow::defineUILockPassword()
{
    bool accepted = false;
    const QString password = QInputDialog::getText(this, tr("UI lock password"),
        tr("Please type the UI lock password:"), QLineEdit::Password, {}, &accepted);
    if (!accepted)
        return false;
    if (password.size() < 3)
    {
        QMessageBox::warning(this, tr("Invalid password"), tr("The password must be at least 3 characters long"));
        return false;
    }
    quint32 randomSalt[4];
    QRandomGenerator::system()->fillRange(randomSalt);
    const QByteArray salt(reinterpret_cast<const char *>(randomSalt), sizeof(randomSalt));
    const QByteArray key = lockPasswordKey(password, salt);
    if (key.isEmpty())
        return false;
    m_lockPassword = salt.toBase64() + ':' + key.toBase64();
    if (m_settings)
        m_settings->setValue(u"Locking/password_PBKDF2"_s, m_lockPassword);
    return true;
}

void Remote::MainWindow::lockInterface()
{
    if (!trayEnabled() || (m_lockPassword.isEmpty() && !defineUILockPassword()))
        return;

    m_uiLocked = true;
    if (m_settings)
    {
        m_settings->setValue(u"Locking/locked"_s, true);
        m_settings->sync();
    }
    for (auto *dialog : findChildren<QDialog *>())
        dialog->hide();
    hide();
}

bool Remote::MainWindow::isUILocked() const
{
    return m_uiLocked;
}

bool Remote::MainWindow::unlockUI()
{
    if (!m_uiLocked)
        return true;

    bool accepted = false;
    const QString password = QInputDialog::getText(this, tr("UI lock password"),
        tr("Please type the UI lock password:"), QLineEdit::Password, {}, &accepted);
    if (!accepted)
        return false;

    const auto parts = m_lockPassword.split(':');
    const QByteArray key = parts.size() == 2 ? QByteArray::fromBase64(parts.at(1)) : QByteArray();
    if (key.size() != 64 || lockPasswordKey(password, QByteArray::fromBase64(parts.at(0))) != key)
    {
        QMessageBox::warning(this, tr("Invalid password"), tr("The password is invalid"));
        return false;
    }
    m_uiLocked = false;
    QTimer::singleShot(0, this, &MainWindow::openQueuedTorrents);
    if (m_settings)
    {
        m_settings->setValue(u"Locking/locked"_s, false);
        m_settings->sync();
    }
    return true;
}

void Remote::MainWindow::runOperation(const Operation operation)
{
    if ((!m_connection->dataReady()) || !m_pending.isEmpty())
        return;
    const bool session = (operation == Operation::PauseSession) || (operation == Operation::ResumeSession);
    const bool global = session || (operation == Operation::ToggleSpeedLimits);
    if (!global && !transfersCurrent())
        return;
    const bool queue = (operation == Operation::QueueTop) || (operation == Operation::QueueUp)
        || (operation == Operation::QueueDown) || (operation == Operation::QueueBottom);
    // Delete is routed through its confirmation dialog, never this public slot.
    if (!global && !queue && (operation != Operation::Start) && (operation != Operation::Stop)
        && (operation != Operation::Recheck) && (operation != Operation::ForceStart))
        return;
    if (queue && !m_connection->store()->serverState().value(u"queueing"_s).toBool())
        return;
    const QStringList ids = selectedIDs();
    if (!global && ids.isEmpty())
        return;
    m_issuingCommand = true;
    m_submissionRejected = false;
    QMap<QString, QString> parameters;
    if (!global)
        parameters.insert(u"hashes"_s, ids.join(u'|'));
    if (operation == Operation::ForceStart)
        parameters.insert(u"value"_s, u"true"_s);
    const quint64 id = m_connection->submit(operation, parameters);
    m_issuingCommand = false;
    if (!m_submissionRejected)
    {
        m_pending.insert(id);
        statusBar()->showMessage(tr("Waiting for the server to confirm the command…"));
    }
    updateActions();
}

void Remote::MainWindow::deleteSelection(const bool includeFiles)
{
    if (!m_ui->actionDelete->isEnabled())
        return;
    const QStringList ids = selectedIDs();
    const quint64 generation = m_connectionGeneration;
    deleteTorrents(ids, generation, includeFiles);
}

void Remote::MainWindow::deleteTorrents(const QStringList &ids, const quint64 generation, const bool includeFiles)
{
    if (!labelTargetsAvailable(ids, generation))
        return;
    bool removeFiles = false;
    if (includeFiles || !m_settings || m_settings->value(u"GUI/ConfirmDeletion"_s, true).toBool())
    {
        QMessageBox dialog(QMessageBox::Question, tr("Delete torrents"),
            tr("Are you sure you want to delete the selected %1 torrent(s)?").arg(ids.size()),
            QMessageBox::Yes | QMessageBox::No, this);
        dialog.setObjectName(u"torrentDeleteConfirmation"_s);
        dialog.setTextFormat(Qt::PlainText);
        dialog.setInformativeText(tr("Server: %1").arg(serverIdentity()));
        dialog.setDefaultButton(QMessageBox::No);
        auto *deleteFiles = new QCheckBox(tr("Also delete the files on the remote server"), &dialog);
        deleteFiles->setChecked(includeFiles);
        dialog.setCheckBox(deleteFiles);
        connect(m_connection, &Connection::sessionReset, &dialog, &QDialog::reject);
        connect(m_connection, &Connection::dataReadyChanged, &dialog, [&dialog](const bool ready)
        {
            if (!ready)
                dialog.reject();
        });
        if (dialog.exec() != QMessageBox::Yes)
            return;
        removeFiles = deleteFiles->isChecked();
    }
    // The modal dialog can span a disconnect or a server-side deletion.
    if (!transfersCurrent() || (generation != m_connectionGeneration) || (!m_connection->dataReady())
        || !m_pending.isEmpty())
        return;
    for (const QString &id : ids)
    {
        if (!m_connection->store()->torrents().contains(id))
        {
            statusBar()->showMessage(tr("The selected tasks changed. Select them again before deleting."));
            return;
        }
    }
    QMap<QString, QString> parameters {{u"hashes"_s, ids.join(u'|')}};
    if (m_connection->profile()->family() == APIFamily::V2)
        parameters.insert(u"deleteFiles"_s, removeFiles ? u"true"_s : u"false"_s);
    m_issuingCommand = true;
    m_submissionRejected = false;
    const quint64 id = m_connection->submit(removeFiles ? Operation::DeleteFiles : Operation::Delete, parameters);
    m_issuingCommand = false;
    if (!m_submissionRejected)
    {
        m_pending.insert(id);
        statusBar()->showMessage(tr("Waiting for the server to confirm the deletion…"));
    }
    updateActions();
}

void Remote::MainWindow::showTaskMenu(const QPoint &point)
{
    if (!transfersCurrent())
        return;
    QMenu menu(this);
    menu.setObjectName(u"taskContextMenu"_s);
    menu.setToolTipsVisible(true);
    const QStringList ids = selectedIDs();
    const quint64 generation = m_connectionGeneration;
    connect(m_connection, &Connection::sessionReset, &menu, &QWidget::close);
    connect(m_tabs, &QTabWidget::currentChanged, &menu, &QWidget::close);
    connect(m_connection, &Connection::dataReadyChanged, &menu, [&menu](const bool ready)
    {
        if (!ready)
            menu.close();
    });
    menu.addAction(m_ui->actionStart);
    menu.addAction(m_forceStart);
    menu.addAction(m_ui->actionStop);
    for (const auto &[label, operation] : {std::pair {tr("Force reannounce"), Operation::Reannounce},
        std::pair {tr("Sequential download"), Operation::SequentialDownload},
        std::pair {tr("Download first and last pieces first"), Operation::FirstLastPiecePriority}})
    {
        auto *action = menu.addAction(label);
        action->setEnabled(labelTargetsAvailable(ids, generation) && m_connection->profile()->endpoint(operation).has_value());
        if (operation != Operation::Reannounce)
        {
            const QString field = operation == Operation::SequentialDownload ? u"seq_dl"_s : u"f_l_piece_prio"_s;
            action->setCheckable(true);
            action->setChecked(std::all_of(ids.cbegin(), ids.cend(), [this, field](const QString &id)
                { return m_connection->store()->torrents().value(id).value(field).toBool(); }));
        }
        connect(action, &QAction::triggered, this, [this, ids, generation, operation](const bool enabled)
        {
            if (operation == Operation::Reannounce)
            {
                submitTorrentOperation(operation, ids, generation);
                return;
            }
            const QString field = operation == Operation::SequentialDownload ? u"seq_dl"_s : u"f_l_piece_prio"_s;
            QStringList changes;
            for (const QString &id : ids)
            {
                if (m_connection->store()->torrents().value(id).value(field).toBool() != enabled)
                    changes.append(id);
            }
            if (!changes.isEmpty())
                submitTorrentOperation(operation, changes, generation);
        });
    }
    for (const auto &[label, operation, field, parameter] : {
        std::tuple {tr("Automatic torrent management"), Operation::AutomaticManagement, u"auto_tmm"_s, u"enable"_s},
        std::tuple {tr("Super seeding"), Operation::SuperSeeding, u"super_seeding"_s, u"value"_s}})
    {
        auto *action = menu.addAction(label);
        action->setCheckable(true);
        action->setChecked(std::all_of(ids.cbegin(), ids.cend(), [this, field](const QString &id)
            { return m_connection->store()->torrents().value(id).value(field).toBool(); }));
        action->setEnabled(labelTargetsAvailable(ids, generation));
        connect(action, &QAction::triggered, this, [this, ids, generation, operation, parameter](const bool enabled)
            { submitTorrentOperation(operation, ids, generation, {{parameter, enabled ? u"true"_s : u"false"_s}}); });
    }
    auto *rename = menu.addAction(tr("Rename torrent…"));
    rename->setEnabled((ids.size() == 1) && labelTargetsAvailable(ids, generation));
    connect(rename, &QAction::triggered, this, [this, ids, generation]
    {
        if ((ids.size() != 1) || !labelTargetsAvailable(ids, generation))
            return;
        bool accepted = false;
        const QString name = QInputDialog::getText(this, tr("Rename torrent"), tr("Name:"), QLineEdit::Normal,
            m_connection->store()->torrents().value(ids.first()).value(u"name"_s).toString(), &accepted);
        if (accepted && !name.trimmed().isEmpty())
            submitTorrentOperation(Operation::RenameTorrent, ids, generation, {{u"name"_s, name.trimmed()}});
    });
    auto *location = menu.addAction(tr("Set location…"));
    location->setEnabled(labelTargetsAvailable(ids, generation));
    connect(location, &QAction::triggered, this, [this, ids, generation]
    {
        if (!labelTargetsAvailable(ids, generation))
            return;
        const QString current = m_connection->store()->torrents().value(ids.first()).value(u"save_path"_s).toString();
        QString path;
        if (RemotePathDialog::isSupported(m_connection))
        {
            RemotePathDialog dialog(m_connection, current, this);
            if (dialog.exec() == QDialog::Accepted)
                path = dialog.selectedPath();
        }
        else
        {
            bool accepted = false;
            path = QInputDialog::getText(this, tr("Set location"), tr("Save path on remote server:"),
                QLineEdit::Normal, current, &accepted);
            if (!accepted)
                return;
        }
        if (!path.isEmpty())
            submitTorrentOperation(Operation::SetLocation, ids, generation, {{u"location"_s, path}});
    });
    if (const auto &profile = m_connection->profile();
        profile && profile->endpoint(Operation::SetTorrentDownloadPath))
    {
        const bool manual = std::none_of(ids.cbegin(), ids.cend(), [this](const QString &id)
            { return m_connection->store()->torrents().value(id).value(u"auto_tmm"_s).toBool(); });
        for (const auto &[label, operation, field] : {
            std::tuple {tr("Set final save path…"), Operation::SetTorrentSavePath, u"save_path"_s},
            std::tuple {tr("Set or clear temporary download path…"), Operation::SetTorrentDownloadPath, u"download_path"_s}})
        {
            auto *action = menu.addAction(label);
            action->setEnabled(manual && labelTargetsAvailable(ids, generation));
            connect(action, &QAction::triggered, this, [this, ids, generation, label, operation, field]
            {
                bool accepted = false;
                const QString path = QInputDialog::getText(this, label,
                    operation == Operation::SetTorrentDownloadPath ? tr("Server path (leave blank to clear):") : tr("Server path:"),
                    QLineEdit::Normal, m_connection->store()->torrents().value(ids.first()).value(field).toString(), &accepted).trimmed();
                if (accepted && (!path.isEmpty() || operation == Operation::SetTorrentDownloadPath))
                    submitTorrentOperation(operation, ids, generation, {{u"path"_s, path}});
            });
        }
    }
    for (const auto &[label, operation] : {std::pair {tr("Limit download rate…"), Operation::TorrentDownloadLimit},
        std::pair {tr("Limit upload rate…"), Operation::TorrentUploadLimit}})
    {
        auto *action = menu.addAction(label);
        action->setEnabled(labelTargetsAvailable(ids, generation));
        connect(action, &QAction::triggered, this, [this, ids, generation, operation, label]
        {
            if (!labelTargetsAvailable(ids, generation))
                return;
            bool accepted = false;
            const QString field = operation == Operation::TorrentDownloadLimit ? u"dl_limit"_s : u"up_limit"_s;
            const int initial = (std::max)(0, m_connection->store()->torrents().value(ids.first()).value(field).toInt()) / 1024;
            const int limit = QInputDialog::getInt(this, label, tr("KiB/s (0 = unlimited):"), initial, 0,
                (std::numeric_limits<int>::max)() / 1024, 1, &accepted);
            if (accepted)
                submitTorrentOperation(operation, ids, generation, {{u"limit"_s, QString::number(limit * 1024)}});
        });
    }
    menu.addSeparator();
    menu.addAction(m_ui->actionTopQueuePos);
    menu.addAction(m_ui->actionIncreaseQueuePos);
    menu.addAction(m_ui->actionDecreaseQueuePos);
    menu.addAction(m_ui->actionBottomQueuePos);
    menu.addSeparator();
    addLabelMenus(&menu, ids, generation);
    auto *copyMenu = menu.addMenu(tr("Copy"));
    for (const auto &[label, field] : {
        std::pair {tr("Magnet links"), u"magnet_uri"_s}, std::pair {tr("v1 info hashes"), u"infohash_v1"_s},
        std::pair {tr("v2 info hashes"), u"infohash_v2"_s}, std::pair {tr("Torrent IDs"), u"hash"_s},
        std::pair {tr("Content paths"), u"content_path"_s}})
    {
        QStringList values;
        for (const QString &id : ids)
        {
            const QString value = field == u"hash" ? id : m_connection->store()->torrents().value(id).value(field).toString();
            if (!value.isEmpty()) values.append(value);
        }
        copyMenu->addAction(label, this, [values] { QApplication::clipboard()->setText(values.join(u'\n')); })
            ->setEnabled(!values.isEmpty());
    }
    const auto &profile = m_connection->profile();
    auto *sharing = menu.addAction(tr("Torrent sharing limits…"));
    sharing->setObjectName(u"editTorrentSharingLimits"_s);
    sharing->setEnabled(labelTargetsAvailable(ids, generation)
        && profile && profile->supports(Feature::TorrentShareLimits));
    connect(sharing, &QAction::triggered, this, [this, ids, generation]
    {
        if (!labelTargetsAvailable(ids, generation))
            return;
        TorrentShareLimitsDialog dialog(m_connection, ids, this);
        dialog.setWindowTitle(u"%1 — %2"_s.arg(dialog.windowTitle(), serverIdentity()));
        dialog.exec();
    });
    auto *exportTorrent = menu.addAction(tr("Export .torrent…"));
    exportTorrent->setObjectName(u"exportTorrent"_s);
    exportTorrent->setEnabled(labelTargetsAvailable(ids, generation)
        && TorrentExportDialog::isSupported(m_connection));
    connect(exportTorrent, &QAction::triggered, this, [this, ids, generation]
    {
        if (!labelTargetsAvailable(ids, generation))
            return;
        TorrentExportDialog dialog(m_connection, ids, this);
        dialog.exec();
    });
    menu.addSeparator();
    menu.addAction(m_recheck);
    menu.addAction(m_ui->actionDelete);
    auto *removeWithFiles = menu.addAction(tr("Delete torrents and remote files…"), this,
        [this, ids, generation] { deleteTorrents(ids, generation, true); });
    removeWithFiles->setEnabled(m_ui->actionDelete->isEnabled());
    menu.exec(m_view->viewport()->mapToGlobal(point));
}

void Remote::MainWindow::addLabelMenus(QMenu *menu, const QStringList &ids, const quint64 generation)
{
    const auto label = [](QString name) { return name.replace(u'&', u"&&"_s); };
    const bool ready = labelTargetsAvailable(ids, generation);
    auto *categories = menu->addMenu(icon(u"folder-documents"_s), tr("Category"));
    categories->setObjectName(u"taskCategoryMenu"_s);
    categories->setToolTipsVisible(true);
    categories->setEnabled(ready);
    QStringList names = m_connection->store()->categories().keys();
    names.removeAll({});
    names.sort(Qt::CaseInsensitive);
    names.prepend(QString());
    for (const QString &category : names)
    {
        auto *action = categories->addAction(category.isEmpty() ? tr("Uncategorized") : label(category));
        action->setObjectName(category.isEmpty() ? u"clearTorrentCategory"_s : u"assignTorrentCategory"_s);
        action->setData(category);
        action->setCheckable(true);
        bool allMatch = !ids.isEmpty();
        for (const QString &id : ids)
            allMatch &= m_connection->store()->torrents().value(id).value(u"category"_s).toString() == category;
        action->setChecked(allMatch);
        action->setEnabled(ready && (category == category.trimmed()));
        if (category != category.trimmed())
            action->setToolTip(tr("Category names with surrounding whitespace are not supported by Qbitra yet."));
        connect(action, &QAction::triggered, this,
            [this, ids, category, generation] { assignCategory(ids, category, generation); });
    }
    const auto &profile = m_connection->profile();
    const bool supported = profile && profile->supports(Feature::Tags);
    QStringList tags = m_connection->store()->tags();
    tags.removeDuplicates();
    tags.sort(Qt::CaseInsensitive);
    for (const bool add : {true, false})
    {
        auto *tagMenu = menu->addMenu(icon(u"tags"_s), add ? tr("Add tags") : tr("Remove tags"));
        tagMenu->setObjectName(add ? u"taskAddTagsMenu"_s : u"taskRemoveTagsMenu"_s);
        tagMenu->setEnabled(ready && supported && !tags.isEmpty());
        if (!supported)
            tagMenu->menuAction()->setToolTip(tr("This server does not support tags."));
        else if (tags.isEmpty())
            tagMenu->menuAction()->setToolTip(tr("No existing tags are available on the server."));
        for (const QString &tag : tags)
        {
            auto *action = tagMenu->addAction(label(tag));
            action->setData(tag);
            const bool valid = !tag.isEmpty() && (tag == tag.trimmed()) && !tag.contains(u',');
            action->setEnabled(ready && supported && valid);
            connect(action, &QAction::triggered, this,
                [this, ids, tag, add, generation] { changeTags(ids, tag, add, generation); });
        }
    }
}

bool Remote::MainWindow::labelTargetsAvailable(const QStringList &ids, const quint64 generation) const
{
    if (!transfersCurrent() || (generation != m_connectionGeneration) || (!m_connection->dataReady())
        || !m_pending.isEmpty() || ids.isEmpty())
    {
        return false;
    }
    for (const QString &id : ids)
    {
        if (!m_connection->store()->torrents().contains(id))
            return false;
    }
    return true;
}

void Remote::MainWindow::assignCategory(const QStringList &ids, const QString &category, const quint64 generation)
{
    if (!labelTargetsAvailable(ids, generation))
        return;
    bool managementMayChange = false;
    for (const QString &id : ids)
    {
        const QJsonValue automatic = m_connection->store()->torrents().value(id).value(u"auto_tmm"_s);
        managementMayChange |= !automatic.isBool() || automatic.toBool();
    }
    if (managementMayChange)
    {
        const QString target = category.isEmpty() ? tr("Uncategorized") : category;
        QMessageBox confirmation(QMessageBox::Question, tr("Change torrent category"),
            tr("Assign “%1” to %2 selected torrent(s)?\n\nSome selected torrents use automatic management, "
                "or the server does not report their mode. Changing the category can move their downloaded files "
                "on the remote server or change automatic management according to the server's policy.")
                .arg(target).arg(ids.size()), QMessageBox::Yes | QMessageBox::No, this);
        confirmation.setObjectName(u"confirmCategoryAssignment"_s);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.setInformativeText(tr("Server: %1").arg(serverIdentity()));
        confirmation.setDefaultButton(QMessageBox::No);
        connect(m_connection, &Connection::sessionReset, &confirmation, &QDialog::reject);
        connect(m_connection, &Connection::dataReadyChanged, &confirmation, [&confirmation](const bool ready)
        {
            if (!ready)
                confirmation.reject();
        });
        if (confirmation.exec() != QMessageBox::Yes)
            return;
    }
    if (!labelTargetsAvailable(ids, generation))
        return;
    m_issuingCommand = true;
    m_submissionRejected = false;
    const quint64 requestID = m_connection->setTorrentCategory(ids, category);
    m_issuingCommand = false;
    if (!m_submissionRejected)
    {
        m_pending.insert(requestID);
        statusBar()->showMessage(tr("Category change requested. Waiting for the server response and synchronized task state…"));
    }
    updateActions();
}

void Remote::MainWindow::changeTags(const QStringList &ids, const QString &tag, const bool add, const quint64 generation)
{
    if (!labelTargetsAvailable(ids, generation))
        return;
    m_issuingCommand = true;
    m_submissionRejected = false;
    const quint64 requestID = m_connection->changeTorrentTags(ids, {tag}, add);
    m_issuingCommand = false;
    if (!m_submissionRejected)
    {
        m_pending.insert(requestID);
        statusBar()->showMessage(tr("Tag change requested. Waiting for the server response and synchronized task state…"));
    }
    updateActions();
}

bool Remote::MainWindow::labelManagementAvailable(const quint64 generation) const
{
    return transfersCurrent() && (generation == m_connectionGeneration) && (m_connection->dataReady())
        && m_pending.isEmpty();
}

void Remote::MainWindow::showLabelManagementMenu(const bool tags, const QPoint &point)
{
    if (!transfersCurrent())
        return;
    QAbstractItemView *list = tags ? static_cast<QAbstractItemView *>(m_tagFilter) : m_categoryFilter;
    const QVariant key = tags ? (m_tagFilter->itemAt(point) ? m_tagFilter->itemAt(point)->data(Qt::UserRole) : QVariant())
        : (m_categoryFilter->itemAt(point) ? m_categoryFilter->itemAt(point)->data(0, Qt::UserRole) : QVariant());
    const QString name = key.toString();
    const quint64 generation = m_connectionGeneration;
    const auto &profile = m_connection->profile();
    const bool supported = !tags || (profile && profile->supports(Feature::Tags));
    const bool ready = labelManagementAvailable(generation) && supported;
    const bool known = !name.isEmpty() && (tags ? m_connection->store()->tags().contains(name)
        : m_connection->store()->categories().contains(name));
    const bool valid = !name.isEmpty() && (name == name.trimmed()) && !name.contains(u'\n') && !name.contains(u'\r')
        && (!tags || !name.contains(u','));
    QMenu menu(this);
    menu.setObjectName(tags ? u"tagManagementMenu"_s : u"categoryManagementMenu"_s);
    menu.setToolTipsVisible(true);
    connect(m_connection, &Connection::sessionReset, &menu, &QWidget::close);
    connect(m_tabs, &QTabWidget::currentChanged, &menu, &QWidget::close);
    connect(m_connection, &Connection::dataReadyChanged, &menu, [&menu](const bool ready)
    {
        if (!ready)
            menu.close();
    });
    auto *create = menu.addAction(icon(u"list-add"_s), tags ? tr("Create tags…") : tr("Create category…"));
    create->setObjectName(tags ? u"createTags"_s : u"createCategory"_s);
    create->setEnabled(ready);
    if (!supported)
        create->setToolTip(tr("This server does not support tags."));
    connect(create, &QAction::triggered, this, [this, tags, generation] { manageLabel(tags, false, {}, generation); });
    auto *unused = menu.addAction(tags ? tr("Remove unused tags") : tr("Remove unused categories"));
    unused->setObjectName(tags ? u"removeUnusedTags"_s : u"removeUnusedCategories"_s);
    unused->setEnabled(ready);
    connect(unused, &QAction::triggered, this, [this, tags, generation] { removeUnusedLabels(tags, generation); });
    if (!tags)
    {
        auto *subcategory = menu.addAction(tr("Add subcategory…"));
        subcategory->setObjectName(u"addSubcategory"_s);
        subcategory->setEnabled(ready && !name.isEmpty());
        connect(subcategory, &QAction::triggered, this, [this, name, generation]
        {
            manageLabel(false, false, name + u'/', generation);
        });
        auto *edit = menu.addAction(tr("Edit category save path…"));
        edit->setObjectName(u"editCategory"_s);
        edit->setData(name);
        edit->setEnabled(ready && known && m_connection->canEditCategory(name));
        if (!edit->isEnabled())
        {
            edit->setToolTip(tr("Select an existing category with complete options supported by this server."));
        }
        connect(edit, &QAction::triggered, this, [this, name, generation] { manageLabel(false, true, name, generation); });
        auto *sharing = menu.addAction(tr("Category sharing limits…"));
        sharing->setObjectName(u"editCategorySharingLimits"_s);
        sharing->setEnabled(ready && known && profile && profile->supports(Feature::CategoryShareLimits));
        connect(sharing, &QAction::triggered, this, [this, name, generation]
        {
            if (!labelManagementAvailable(generation) || !m_connection->store()->categories().contains(name))
                return;
            TorrentShareLimitsDialog dialog(m_connection, TorrentShareLimitsDialog::Scope::Category, name, this);
            dialog.setWindowTitle(u"%1 — %2"_s.arg(dialog.windowTitle(), serverIdentity()));
            dialog.exec();
        });
    }
    auto *remove = menu.addAction(icon(u"list-remove"_s), tags ? tr("Delete tag globally…") : tr("Remove category…"));
    remove->setObjectName(tags ? u"deleteTag"_s : u"removeCategory"_s);
    remove->setData(name);
    remove->setEnabled(ready && known && valid);
    if (known && !valid)
        remove->setToolTip(tr("Qbitra cannot safely submit this name because it contains a separator or surrounding whitespace."));
    connect(remove, &QAction::triggered, this, [this, tags, name, generation] { deleteLabel(tags, name, generation); });
    menu.addSeparator();
    addSidebarTorrentActions(&menu, sidebarIDs(tags ? static_cast<QWidget *>(m_tagFilter) : m_categoryFilter, key), generation);
    menu.exec(list->viewport()->mapToGlobal(point));
}

QStringList Remote::MainWindow::sidebarIDs(QWidget *filter, const QVariant &key) const
{
    QStringList ids;
    QSet<QString> tracked;
    for (const auto &hostIDs : m_trackerHosts)
        tracked.unite(hostIDs);
    for (auto it = m_connection->store()->torrents().cbegin(); it != m_connection->store()->torrents().cend(); ++it)
    {
        bool matches = true;
        if (filter == m_statusFilter)
            matches = key.isValid() && TransferListProxy::matchesStatus(it.value(), static_cast<TransferListProxy::Status>(key.toInt()));
        else if ((filter == m_categoryFilter) && key.isValid())
        {
            const QString category = it.value().value(u"category"_s).toString();
            matches = (category == key.toString()) || (!key.toString().isEmpty() && category.startsWith(key.toString() + u'/'));
        }
        else if ((filter == m_tagFilter) && key.isValid())
        {
            QStringList tags = it.value().value(u"tags"_s).toString().split(u',', Qt::SkipEmptyParts);
            for (auto &tag : tags)
                tag = tag.trimmed();
            matches = key.toString().isEmpty() ? tags.isEmpty() : tags.contains(key.toString());
        }
        else if ((filter == m_trackerFilter) && key.isValid())
        {
            if (key.metaType().id() == QMetaType::QString)
                matches = m_trackerHosts.value(key.toString()).contains(it.key());
            else if (key.toInt() == 1)
                matches = !tracked.contains(it.key());
            else
            {
                const QStringList flags {u"has_tracker_error"_s, u"has_other_announce_error"_s, u"has_tracker_warning"_s};
                const int index = key.toInt() - 2;
                matches = (index >= 0) && (index < flags.size()) && it.value().value(flags.at(index)).toBool();
            }
        }
        if (matches)
            ids.append(it.key());
    }
    return ids;
}

void Remote::MainWindow::submitTorrentOperation(const Operation operation, const QStringList &ids,
    const quint64 generation, QMap<QString, QString> parameters)
{
    if (!labelTargetsAvailable(ids, generation) || !m_connection->profile()->endpoint(operation))
        return;
    if (operation == Operation::RenameTorrent)
        parameters.insert(u"hash"_s, ids.first());
    else if ((operation == Operation::SetTorrentSavePath) || (operation == Operation::SetTorrentDownloadPath))
        parameters.insert(u"id"_s, ids.join(u'|'));
    else
        parameters.insert(u"hashes"_s, ids.join(u'|'));
    m_issuingCommand = true;
    m_submissionRejected = false;
    const quint64 request = m_connection->submit(operation, parameters);
    m_issuingCommand = false;
    if (!m_submissionRejected)
        m_pending.insert(request);
    updateActions();
}

void Remote::MainWindow::addSidebarTorrentActions(QMenu *menu, const QStringList &ids, const quint64 generation)
{
    for (const auto &[label, operation] : {std::pair {tr("Start torrents"), Operation::Start},
        std::pair {tr("Force start torrents"), Operation::ForceStart}, std::pair {tr("Stop torrents"), Operation::Stop}})
    {
        auto *action = menu->addAction(label);
        action->setObjectName(operation == Operation::Start ? u"sidebarStart"_s
            : operation == Operation::Stop ? u"sidebarStop"_s : u"sidebarForceStart"_s);
        action->setEnabled(labelTargetsAvailable(ids, generation));
        connect(action, &QAction::triggered, this, [this, ids, generation, operation]
        {
            submitTorrentOperation(operation, ids, generation,
                operation == Operation::ForceStart ? QMap<QString, QString> {{u"value"_s, u"true"_s}} : QMap<QString, QString>());
        });
    }
    auto *remove = menu->addAction(tr("Remove torrents…"));
    remove->setObjectName(u"sidebarRemove"_s);
    remove->setEnabled(labelTargetsAvailable(ids, generation));
    connect(remove, &QAction::triggered, this, [this, ids, generation] { deleteTorrents(ids, generation); });
}

void Remote::MainWindow::showSidebarMenu(QListWidget *filter, const QPoint &point)
{
    const auto *item = filter->itemAt(point);
    if (!item || !transfersCurrent())
        return;
    const QStringList ids = sidebarIDs(filter, item->data(Qt::UserRole));
    QMenu menu(this);
    menu.setObjectName(filter == m_statusFilter ? u"statusFilterMenu"_s : u"trackerFilterMenu"_s);
    addSidebarTorrentActions(&menu, item->flags().testFlag(Qt::ItemIsEnabled) ? ids : QStringList(), m_connectionGeneration);
    if (filter == m_statusFilter)
    {
        menu.addSeparator();
        auto *hideZero = menu.addAction(tr("Hide zero-count status filters"));
        hideZero->setObjectName(u"hideZeroStatusFilters"_s);
        hideZero->setCheckable(true);
        hideZero->setChecked(m_hideZeroStatusFilters);
        connect(hideZero, &QAction::toggled, this, [this](const bool hidden)
        {
            m_hideZeroStatusFilters = hidden;
            if (m_settings)
                m_settings->setValue(u"GUI/HideZeroStatusFilters"_s, hidden);
            updateFilters();
        });
    }
    connect(m_connection, &Connection::sessionReset, &menu, &QWidget::close);
    connect(m_tabs, &QTabWidget::currentChanged, &menu, &QWidget::close);
    menu.exec(filter->viewport()->mapToGlobal(point));
}

void Remote::MainWindow::removeUnusedLabels(const bool tags, const quint64 generation)
{
    if (!labelManagementAvailable(generation))
        return;
    QStringList unused = tags ? m_connection->store()->tags() : m_connection->store()->categories().keys();
    for (auto it = unused.begin(); it != unused.end();)
    {
        if (!sidebarIDs(tags ? static_cast<QWidget *>(m_tagFilter) : m_categoryFilter, *it).isEmpty())
            it = unused.erase(it);
        else
            ++it;
    }
    if (unused.isEmpty())
        return;
    QMessageBox confirmation(QMessageBox::Question, tags ? tr("Remove unused tags") : tr("Remove unused categories"),
        tr("Remove these unused names from the remote server?\n%1").arg(unused.join(u'\n')),
        QMessageBox::Yes | QMessageBox::No, this);
    confirmation.setDefaultButton(QMessageBox::No);
    confirmation.setTextFormat(Qt::PlainText);
    connect(m_connection, &Connection::sessionReset, &confirmation, &QDialog::reject);
    if ((confirmation.exec() != QMessageBox::Yes) || !labelManagementAvailable(generation))
        return;
    for (const auto &name : unused)
    {
        if (!sidebarIDs(tags ? static_cast<QWidget *>(m_tagFilter) : m_categoryFilter, name).isEmpty())
            return;
    }
    m_issuingCommand = true;
    m_submissionRejected = false;
    const quint64 request = tags ? m_connection->deleteTags(unused) : m_connection->removeCategories(unused);
    m_issuingCommand = false;
    if (!m_submissionRejected) m_pending.insert(request);
    updateActions();
}

void Remote::MainWindow::manageLabel(const bool tags, const bool edit, const QString &name, const quint64 generation)
{
    if (!labelManagementAvailable(generation) || (edit && !m_connection->canEditCategory(name)))
        return;
    LabelDialog dialog(m_connection, tags ? LabelDialog::Mode::CreateTags
        : (edit ? LabelDialog::Mode::EditCategory : LabelDialog::Mode::CreateCategory), name, this);
    dialog.setWindowTitle(u"%1 — %2"_s.arg(dialog.windowTitle(), serverIdentity()));
    if ((dialog.exec() == QDialog::Accepted) && (generation == m_connectionGeneration))
        statusBar()->showMessage(tr("The server accepted the change. Categories and tags update when the server synchronizes."), 5000);
}

void Remote::MainWindow::deleteLabel(const bool tags, const QString &name, const quint64 generation)
{
    const auto targetExists = [this, tags, &name]
    {
        return !name.isEmpty() && (tags ? m_connection->store()->tags().contains(name)
            : m_connection->store()->categories().contains(name));
    };
    if (!labelManagementAvailable(generation) || !targetExists())
        return;
    QMessageBox confirmation(QMessageBox::Question, tags ? tr("Delete tag globally") : tr("Remove category"),
        tags ? tr("Delete tag “%1” from the remote server?\n\nThis removes the tag from ALL torrents on this server, "
            "including torrents hidden by the current filters. It does not delete torrents or downloaded files.").arg(name)
        : tr("Remove category “%1” from the remote server?\n\nThe server may also remove its subcategories. All affected torrents are "
            "reassigned to a remaining parent category or become uncategorized, according to the server version. "
            "This does not delete torrents or their data. Automatic management may move files or change "
            "management mode according to server settings.").arg(name),
        QMessageBox::Yes | QMessageBox::No, this);
    confirmation.setObjectName(u"labelDeleteConfirmation"_s);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setInformativeText(tr("Server: %1").arg(serverIdentity()));
    confirmation.setDefaultButton(QMessageBox::No);
    connect(m_connection, &Connection::sessionReset, &confirmation, &QDialog::reject);
    connect(m_connection, &Connection::dataReadyChanged, &confirmation, [&confirmation](const bool ready)
    {
        if (!ready)
            confirmation.reject();
    });
    if ((confirmation.exec() != QMessageBox::Yes) || !labelManagementAvailable(generation) || !targetExists())
        return;
    m_issuingCommand = true;
    m_submissionRejected = false;
    const quint64 id = tags ? m_connection->deleteTags({name}) : m_connection->removeCategories({name});
    m_issuingCommand = false;
    if (!m_submissionRejected)
    {
        m_pending.insert(id);
        statusBar()->showMessage(tr("Removal requested. Waiting for the server response and synchronized state…"));
    }
    updateActions();
}

void Remote::MainWindow::showSpeedLimits()
{
    if ((!m_connection->dataReady()) || !m_pending.isEmpty())
        return;
    SpeedLimitDialog dialog(m_connection, this);
    dialog.setWindowTitle(u"%1 — %2"_s.arg(dialog.windowTitle(), serverIdentity()));
    dialog.exec();
}

void Remote::MainWindow::showOptions()
{
    if (m_optionsDialog)
    {
        m_optionsDialog->showNormal();
        m_optionsDialog->raise();
        m_optionsDialog->activateWindow();
        return;
    }
    m_optionsDialog = new OptionsDialog(m_connection, this, m_settings);
    connect(m_connectionBar, &ConnectionBar::settingsChanged, m_optionsDialog,
        &OptionsDialog::refreshSavedDisplaySettings);
    connect(m_optionsDialog, &OptionsDialog::localSettingsApplied, this, [this]
    {
        applyPresentationSettings();
        applyConnectionBarSettings();
        m_model->refreshFormattedValues();
        m_propertiesWidget->refreshFormattedValues();
        if (m_statusBar)
            m_statusBar->refreshFormattedValues();
        if (m_searchWidget)
            m_searchWidget->refreshFormattedValues();
        m_ui->actionLock->setEnabled(trayEnabled());
        emit traySettingsChanged();
    });
    connect(m_optionsDialog, &OptionsDialog::interfaceLanguageChanged, this, [this]
    {
        QMessageBox confirmation(QMessageBox::Question, tr("Restart Qbitra"),
            tr("Language changes take effect after restarting Qbitra. Restart now?"),
            QMessageBox::Yes | QMessageBox::No, this);
        confirmation.button(QMessageBox::Yes)->setText(tr("Restart now"));
        confirmation.button(QMessageBox::No)->setText(tr("Restart later"));
        confirmation.setDefaultButton(QMessageBox::No);
        confirmation.setEscapeButton(QMessageBox::No);
        if (confirmation.exec() != QMessageBox::Yes)
            return;

        const auto downloads = findChildren<ContentWidget *>();
        if (!findChildren<AddTorrentDialog *>().isEmpty() || !m_pending.isEmpty()
            || std::any_of(downloads.cbegin(), downloads.cend(), [](const ContentWidget *widget) { return widget->hasFileDownloads(); }))
        {
            QMessageBox::information(this, tr("Restart Qbitra"),
                tr("Finish or close the add dialogs and local downloads before restarting. The language will be applied on the next start."));
            return;
        }
        saveSettings();
        emit restartRequested();
    }, Qt::QueuedConnection);
    m_optionsDialog->setAttribute(Qt::WA_DeleteOnClose);
    m_optionsDialog->show();
}

void Remote::MainWindow::updateCurrentTorrent(const QModelIndex &index)
{
    m_propertiesWidget->setTorrentID(index.isValid() ? index.data(TransferListModel::TorrentIDRole).toString() : QString());
}

void Remote::MainWindow::applyPresentationSettings()
{
    const auto setting = [this](const QString &key, const bool fallback)
    {
        return m_settings ? m_settings->value(key, fallback).toBool() : fallback;
    };
    m_view->setAlternatingRowColors(setting(u"GUI/AlternatingRowColors"_s, true));
    m_hideZeroStatusFilters = setting(u"GUI/HideZeroStatusFilters"_s, false);
    updateFilters();
    const int zeroMode = m_settings ? m_settings->value(u"GUI/HideZeroMode"_s).toInt() : 0;
    m_model->setHideZeroMode(setting(u"GUI/HideZero"_s, false) ? zeroMode : -1);
    m_model->setStateColorsEnabled(setting(u"GUI/TorrentStateColors"_s, true));
    if (auto *delegate = qobject_cast<TransferListDelegate *>(m_view->itemDelegate()))
        delegate->setProgressBarFollowsTextColor(setting(u"GUI/ProgressBarFollowsTextColor"_s, false));
    m_view->viewport()->update();
    if (m_statusBar)
        m_statusBar->setInformationVisible(setting(u"GUI/FreeSpace"_s, false), setting(u"GUI/ExternalIP"_s, false));
}

void Remote::MainWindow::activateTorrent(const QModelIndex &index)
{
    if (!index.isValid() || !transfersCurrent() || !m_pending.isEmpty())
        return;
    const QString id = index.data(TransferListModel::TorrentIDRole).toString();
    const QJsonObject torrent = m_model->torrent(id);
    const QString key = torrent.value(u"progress"_s).toDouble() >= 1
        ? u"GUI/CompletedDoubleClick"_s : u"GUI/DownloadingDoubleClick"_s;
    const QString action = m_settings ? m_settings->value(key, u"toggle"_s).toString() : u"toggle"_s;
    if (action == u"sharing")
    {
        if (m_connection->profile() && m_connection->profile()->supports(Feature::TorrentShareLimits))
        {
            TorrentShareLimitsDialog dialog(m_connection, TorrentShareLimitsDialog::Scope::Torrent, id, this);
            dialog.exec();
        }
        else
            statusBar()->showMessage(tr("qBittorrent %1 does not support this feature.").arg(
                redactSensitiveInfo(m_connection->applicationVersion())));
    }
    else if (action == u"toggle")
    {
        const QString state = TransferListModel::normalizedState(torrent);
        submitTorrentOperation(state.startsWith(u"stopped") || state.startsWith(u"paused")
            ? Operation::Start : Operation::Stop, {id}, m_connectionGeneration);
    }
}

QStringList Remote::MainWindow::pendingTorrentSources() const
{
    return m_queuedExternalTorrents + m_queuedTorrentURLs;
}

void Remote::MainWindow::locateTorrents(const QStringList &ids)
{
    if (m_uiLocked || (!m_connection->dataReady()))
        return;
    m_tabs->setCurrentIndex(0);
    m_filter->clear();
    m_proxy->setFilterFixedString({});
    m_statusFilter->setCurrentRow(0);
    m_categoryFilter->setCurrentItem(m_categoryFilter->topLevelItem(0));
    m_tagFilter->setCurrentRow(0);
    m_trackerFilter->setCurrentRow(0);
    m_trackerStatusFilter->setCurrentRow(0);
    m_proxy->setStatus(TransferListProxy::Status::All);
    m_proxy->setCategory(std::nullopt);
    m_proxy->setTag(std::nullopt);
    m_proxy->setTrackerTorrentIDs(std::nullopt);
    m_view->selectionModel()->clearSelection();
    for (int row = 0; row < m_proxy->rowCount(); ++row)
    {
        const QModelIndex index = m_proxy->index(row, 0);
        if (ids.contains(index.data(TransferListModel::TorrentIDRole).toString()))
        {
            m_view->selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
            m_view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
            m_view->scrollTo(index);
        }
    }
}

void Remote::MainWindow::openExternalTorrent(const QString &source)
{
    QMimeData mime;
    mime.setText(source);
    queueExternalTorrents(torrentSources(&mime));
}

void Remote::MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!m_uiLocked && transfersCurrent() && m_view->rect().contains(m_view->mapFrom(this, event->position().toPoint()))
        && !torrentSources(event->mimeData()).isEmpty())
        event->acceptProposedAction();
}

void Remote::MainWindow::dropEvent(QDropEvent *event)
{
    if (m_uiLocked || !transfersCurrent() || !m_view->rect().contains(m_view->mapFrom(this, event->position().toPoint())))
        return;
    const QStringList sources = torrentSources(event->mimeData());
    if (!sources.isEmpty())
    {
        event->acceptProposedAction();
        queueExternalTorrents(sources);
    }
}

void Remote::MainWindow::queueExternalTorrents(const QStringList &sources)
{
    for (const QString &source : sources)
    {
        if (!m_queuedExternalTorrents.contains(source))
            m_queuedExternalTorrents.append(source);
    }
    if (m_addTorrentDialog && !m_queuedExternalTorrents.isEmpty() && !m_uiLocked)
    {
        showAddTorrentDialog(isLocalTorrent(m_queuedExternalTorrents.first()));
        return;
    }
    openQueuedTorrents();
}

void Remote::MainWindow::openQueuedTorrents()
{
    if (m_uiLocked || m_addTorrentDialog || !m_connection->dataReady()
        || m_queuedExternalTorrents.isEmpty())
        return;
    const bool files = isLocalTorrent(m_queuedExternalTorrents.first());
    QStringList sources;
    while (!m_queuedExternalTorrents.isEmpty() && (isLocalTorrent(m_queuedExternalTorrents.first()) == files))
        sources.append(m_queuedExternalTorrents.takeFirst());
    showAddTorrentDialog(files);
    if (m_addTorrentDialog)
    {
        if (files) m_addTorrentDialog->addLocalFiles(sources);
        else m_addTorrentDialog->setURLs(sources);
    }
}

void Remote::MainWindow::shutdownServer()
{
    const quint64 generation = m_connectionGeneration;
    if (QMessageBox::question(this, tr("Shut down remote qBittorrent"),
            tr("Stop the qBittorrent process on %1? Active transfers on this server will stop.").arg(serverIdentity()),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    if (generation == m_connectionGeneration && m_connection->dataReady()
        && m_connection->profile() && m_connection->profile()->endpoint(Operation::ShutdownServer))
        m_pending.insert(m_connection->submit(Operation::ShutdownServer, {}));
}

void Remote::MainWindow::showAddTorrentDialog(const bool files)
{
    if (!m_connection->dataReady())
        return;
    if (m_addTorrentDialog)
    {
        m_addTorrentDialog->showNormal();
        m_addTorrentDialog->raise();
        m_addTorrentDialog->activateWindow();
        return;
    }
    m_addTorrentDialog = files
        ? new AddTorrentDialog(m_connection, AddTorrentDialog::Mode::Files, this)
        : new AddTorrentDialog(m_connection, AddTorrentDialog::Mode::URLs, this);
    connect(m_addTorrentDialog, &AddTorrentDialog::locateRequested, this, &MainWindow::locateTorrents);
    m_addTorrentDialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_addTorrentDialog, &QObject::destroyed, this, [this]
    {
        m_addTorrentDialog = nullptr;
        QTimer::singleShot(0, this, [this]
        {
            if (!m_queuedTorrentURLs.isEmpty())
                showTorrentURL(m_queuedTorrentURLs.takeFirst());
            else
                openQueuedTorrents();
        });
    });
    m_addTorrentDialog->show();
}

void Remote::MainWindow::showTorrentURL(const QString &url)
{
    if ((!m_connection->dataReady()) || url.isEmpty())
        return;
    if (m_addTorrentDialog)
    {
        m_addTorrentDialog->showNormal();
        m_addTorrentDialog->raise();
        m_addTorrentDialog->activateWindow();
        if (!m_queuedTorrentURLs.contains(url))
            m_queuedTorrentURLs.append(url);
        statusBar()->showMessage(tr("Queued %1 torrent links for review after the open add dialog.").arg(m_queuedTorrentURLs.size()));
        return;
    }
    showAddTorrentDialog(false);
    if (m_addTorrentDialog)
        m_addTorrentDialog->setURLs({url});
}

void Remote::MainWindow::showStatistics()
{
    if (!m_connection->dataReady())
        return;
    if (!m_statsDialog)
    {
        m_statsDialog = new StatsDialog(m_connection, this);
        m_statsDialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_statsDialog->showNormal();
    m_statsDialog->raise();
    m_statsDialog->activateWindow();
}

void Remote::MainWindow::showTorrentCreator()
{
    const auto &profile = m_connection->profile();
    if ((!m_connection->dataReady()) || !profile || !profile->supports(Feature::TorrentCreator))
        return;
    if (!m_creatorDialog)
    {
        m_creatorDialog = new TorrentCreatorDialog(m_connection, this);
        m_creatorDialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_creatorDialog->showNormal();
    m_creatorDialog->raise();
    m_creatorDialog->activateWindow();
}

void Remote::MainWindow::toggleRemotePage(QAction *action, const bool shown)
{
    QWidget *page = nullptr;
    if (action == m_ui->actionRSSReader)
    {
        if (shown && !m_rssWidget)
        {
            m_rssWidget = new RSSWidget(m_connection, m_tabs);
            connect(m_rssWidget, &RSSWidget::downloadRequested, this, &MainWindow::showTorrentURL);
        }
        page = m_rssWidget;
    }
    else if (action == m_ui->actionExecutionLogs)
    {
        if (shown && !m_executionLogs)
            m_executionLogs = new ExecutionLogWidget(m_connection, m_tabs);
        page = m_executionLogs;
    }
    else if (action == m_searchAction)
    {
        if (shown && !m_searchWidget)
        {
            m_searchWidget = new SearchWidget(m_connection, m_tabs);
            connect(m_searchWidget, &SearchWidget::locateRequested, this, &MainWindow::locateTorrents);
        }
        page = m_searchWidget;
    }
    if (!page)
        return;
    const int index = m_tabs->indexOf(page);
    if (shown)
    {
        if (index < 0)
        {
            const QString label = (action == m_ui->actionExecutionLogs) ? tr("Execution Log")
                : (action == m_searchAction) ? tr("Search") : action->text().remove(u'&');
            m_tabs->addTab(page, label);
        }
        m_tabs->setCurrentWidget(page);
        page->show();
    }
    else if (index >= 0)
    {
        m_tabs->removeTab(index);
        page->hide();
    }
}

void Remote::MainWindow::restoreSettings()
{
    applyPresentationSettings();
    if (!m_settings)
        return;
    m_hideZeroStatusFilters = m_settings->value(u"GUI/HideZeroStatusFilters"_s, false).toBool();
    for (auto *section : m_filterSections)
        section->setChecked(m_settings->value(u"GUI/Filters/"_s + section->objectName(), true).toBool());
    updateFilters();
    restoreGeometry(m_settings->value(u"GUI/Geometry"_s).toByteArray());
    restoreState(m_settings->value(u"GUI/WindowState"_s).toByteArray());
    m_splitter->restoreState(m_settings->value(u"GUI/Splitter"_s).toByteArray());
    // Match upstream: restore pane sizes without persisting the handle's style state.
    m_propertiesWidget->restoreSettings(*m_settings);
    m_view->header()->restoreState(m_settings->value(u"GUI/Columns"_s).toByteArray());
    m_view->setColumnHidden(TransferListModel::TR_NAME, false);
    m_queueColumnVisible = m_settings->value(u"GUI/QueueColumnVisible"_s, true).toBool();
    const int column = m_settings->value(u"GUI/SortColumn"_s, TransferListModel::TR_NAME).toInt();
    const int order = m_settings->value(u"GUI/SortOrder"_s, Qt::AscendingOrder).toInt();
    if ((column >= 0) && (column < TransferListModel::NB_COLUMNS) && ((order == Qt::AscendingOrder) || (order == Qt::DescendingOrder)))
        m_view->sortByColumn(column, static_cast<Qt::SortOrder>(order));
    m_ui->actionShowFiltersSidebar->setChecked(m_settings->value(u"GUI/Sidebar"_s, true).toBool());
    m_ui->actionTopToolBar->setChecked(m_settings->value(u"GUI/Toolbar"_s, true).toBool());
    m_ui->actionShowStatusbar->setChecked(m_settings->value(u"GUI/StatusBar"_s, true).toBool());
    m_ui->actionSpeedInTitleBar->setChecked(m_settings->value(u"GUI/SpeedInTitleBar"_s, false).toBool());
    const int style = m_settings->value(u"GUI/ToolbarStyle"_s, Qt::ToolButtonIconOnly).toInt();
    if ((style >= Qt::ToolButtonIconOnly) && (style <= Qt::ToolButtonFollowStyle))
        m_ui->toolBar->setToolButtonStyle(static_cast<Qt::ToolButtonStyle>(style));
    updateActions();
}

void Remote::MainWindow::saveSettings()
{
    if (!m_settings)
        return;
    m_settings->setValue(u"GUI/Geometry"_s, saveGeometry());
    m_settings->setValue(u"GUI/WindowState"_s, saveState());
    m_settings->setValue(u"GUI/Splitter"_s, m_splitter->saveState());
    m_propertiesWidget->saveSettings(*m_settings);
    m_settings->setValue(u"GUI/Columns"_s, m_view->header()->saveState());
    m_settings->setValue(u"GUI/QueueColumnVisible"_s, m_queueColumnVisible);
    m_settings->setValue(u"GUI/SortColumn"_s, m_view->header()->sortIndicatorSection());
    m_settings->setValue(u"GUI/SortOrder"_s, static_cast<int>(m_view->header()->sortIndicatorOrder()));
    m_settings->setValue(u"GUI/Sidebar"_s, m_ui->actionShowFiltersSidebar->isChecked());
    m_settings->setValue(u"GUI/Toolbar"_s, m_ui->actionTopToolBar->isChecked());
    m_settings->setValue(u"GUI/StatusBar"_s, m_ui->actionShowStatusbar->isChecked());
    m_settings->setValue(u"GUI/SpeedInTitleBar"_s, m_ui->actionSpeedInTitleBar->isChecked());
    m_settings->setValue(u"GUI/ToolbarStyle"_s, static_cast<int>(m_ui->toolBar->toolButtonStyle()));
    for (const auto *section : m_filterSections)
        m_settings->setValue(u"GUI/Filters/"_s + section->objectName(), section->isChecked());
    m_settings->sync();
}

void Remote::MainWindow::showColumnsMenu(const QPoint &point)
{
    QMenu menu(this);
    for (int column = 0; column < TransferListModel::NB_COLUMNS; ++column)
    {
        QAction *action = menu.addAction(m_model->headerData(column, Qt::Horizontal).toString());
        action->setCheckable(true);
        action->setChecked(!m_view->isColumnHidden(column));
        // Keep the name visible so a completely hidden list is impossible.
        action->setEnabled((column != TransferListModel::TR_NAME)
            && ((column != TransferListModel::TR_QUEUE_POSITION) || m_connection->store()->serverState().value(u"queueing"_s).toBool()));
        connect(action, &QAction::toggled, this, [this, column](const bool shown)
        {
            if (column == TransferListModel::TR_QUEUE_POSITION)
                m_queueColumnVisible = shown;
            m_view->setColumnHidden(column, !shown);
        });
    }
    menu.exec(m_view->header()->mapToGlobal(point));
}
