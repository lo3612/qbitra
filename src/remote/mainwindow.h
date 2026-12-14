// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>

#include <QMainWindow>
#include <QPointer>
#include <QSet>

#include "connection.h"

class QAction;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QComboBox;
class QPushButton;
class QTreeView;
class QTreeWidget;
class QSettings;
class QSplitter;
class QStackedWidget;
class HidableTabWidget;
class TransferListFiltersWidgetItem;

namespace Ui
{
    class MainWindow;
}

namespace Remote
{
    class AboutDialog;
    class AddTorrentDialog;
    class TransferListModel;
    class TransferListProxy;
    class StatusBar;
    class PropertiesWidget;
    class OptionsDialog;
    class ExecutionLogWidget;
    class RSSWidget;
    class SearchWidget;
    class StatsDialog;
    class TorrentCreatorDialog;
    class ConnectionBar;

    // Remote controller for the official MainWindow form and presentation widgets.
    class MainWindow final : public QMainWindow
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(MainWindow)

    public:
        // settings is an optional UI-only store and must outlive this window.
        explicit MainWindow(Connection *connection, QWidget *parent = nullptr, QSettings *settings = nullptr);
        ~MainWindow() override;
        TransferListModel *taskModel() const;
        TransferListProxy *taskProxy() const;
        QTreeView *taskView() const;
        QMenu *createTrayMenu();
        QStringList selectedIDs() const;

        void openExternalTorrent(const QString &source);
        QStringList pendingTorrentSources() const;
        void locateTorrents(const QStringList &ids);
        bool unlockUI();
        bool isUILocked() const;

    public slots:
        void runOperation(Remote::Operation operation);

        bool trayEnabled() const;

    signals:
        void traySettingsChanged();
        void trayVisibilityRequested();
        void trayExitRequested();
        void restartRequested();
        void connectionRequested();
        void connectionProfileRequested(const QString &id);

    protected:
        void closeEvent(QCloseEvent *event) override;
        void changeEvent(QEvent *event) override;
        void dragEnterEvent(QDragEnterEvent *event) override;
        void dropEvent(QDropEvent *event) override;

    private:
        void createTransferView();
        void createFilters();
        void createStatusBar();
        void bindActions();
        void updateActions();
        void updateFilters();
        void updateTrackerFilter();
        void updateCategoryFilter();
        void applyTrackerFilter();
        void updateStatus();
        void applyConnectionBarSettings();
        void lockInterface();
        bool defineUILockPassword();
        bool m_uiLocked = false;
        QByteArray m_lockPassword;
        bool transfersCurrent() const;
        QString serverIdentity() const;
        void deleteSelection(bool includeFiles = false);
        void deleteTorrents(const QStringList &ids, quint64 generation, bool includeFiles = false);
        void submitTorrentOperation(Operation operation, const QStringList &ids, quint64 generation,
            QMap<QString, QString> parameters = {});
        QStringList sidebarIDs(QWidget *filter, const QVariant &key) const;
        void addSidebarTorrentActions(QMenu *menu, const QStringList &ids, quint64 generation);
        void showSidebarMenu(QListWidget *filter, const QPoint &point);
        void removeUnusedLabels(bool tags, quint64 generation);
        void showTaskMenu(const QPoint &point);
        void addLabelMenus(QMenu *menu, const QStringList &ids, quint64 generation);
        bool labelTargetsAvailable(const QStringList &ids, quint64 generation) const;
        void assignCategory(const QStringList &ids, const QString &category, quint64 generation);
        void changeTags(const QStringList &ids, const QString &tag, bool add, quint64 generation);
        void showLabelManagementMenu(bool tags, const QPoint &point);
        bool labelManagementAvailable(quint64 generation) const;
        void manageLabel(bool tags, bool edit, const QString &name, quint64 generation);
        void deleteLabel(bool tags, const QString &name, quint64 generation);
        void showColumnsMenu(const QPoint &point);
        void showSpeedLimits();
        void showOptions();
        void showAddTorrentDialog(bool files);
        void showTorrentURL(const QString &url);
        void queueExternalTorrents(const QStringList &sources);
        void openQueuedTorrents();
        void shutdownServer();
        void showStatistics();
        void showTorrentCreator();
        void toggleRemotePage(QAction *action, bool shown);
        void updateCurrentTorrent(const QModelIndex &index);
        void restoreSettings();
        void saveSettings();
        void applyPresentationSettings();
        void activateTorrent(const QModelIndex &index);
        QStringList m_queuedTorrentURLs;
        QStringList m_queuedExternalTorrents;

        std::unique_ptr<Ui::MainWindow> m_ui;
        Connection *m_connection;
        TransferListModel *m_model;
        TransferListProxy *m_proxy;
        QTreeView *m_view;
        QStackedWidget *m_transferPages = nullptr;
        QLabel *m_disconnectedMessage = nullptr;
        QWidget *m_dataNotice = nullptr;
        QLabel *m_dataNoticeText = nullptr;
        QPushButton *m_retryConnection = nullptr;
        QPushButton *m_connectionReason = nullptr;
        QWidget *m_sidebar = nullptr;
        QListWidget *m_statusFilter = nullptr;
        QTreeWidget *m_categoryFilter = nullptr;
        QStringList m_categoryNames;
        QListWidget *m_tagFilter = nullptr;
        QListWidget *m_trackerStatusFilter = nullptr;
        QListWidget *m_trackerFilter = nullptr;
        QHash<QString, QSet<QString>> m_trackerHosts;
        QJsonObject m_filterCategories;
        QStringList m_filterTags;
        QJsonObject m_filterTrackers;
        bool m_filterHasTrackerMap = false;
        QLineEdit *m_filter = nullptr;
        QComboBox *m_filterColumn = nullptr;
        QAction *m_recheck = nullptr;
        QAction *m_forceStart = nullptr;
        QAction *m_filterAction = nullptr;
        QAction *m_filterSpacer = nullptr;
        QAction *m_queueSeparator = nullptr;
        QAction *m_queueMenuSeparator = nullptr;
        QList<TransferListFiltersWidgetItem *> m_filterSections;
        bool m_hideZeroStatusFilters = false;
        StatusBar *m_statusBar = nullptr;
        QSplitter *m_splitter = nullptr;
        PropertiesWidget *m_propertiesWidget = nullptr;
        HidableTabWidget *m_tabs = nullptr;
        ConnectionBar *m_connectionBar = nullptr;
        QAction *m_connectionBarToggle = nullptr;
        QAction *m_connectionAction = nullptr;
        QAction *m_searchAction = nullptr;
        QAction *m_shutdownServerAction = nullptr;
        QString m_lastServerIdentity;
        ExecutionLogWidget *m_executionLogs = nullptr;
        RSSWidget *m_rssWidget = nullptr;
        SearchWidget *m_searchWidget = nullptr;
        QSettings *m_settings = nullptr;
        bool m_queueColumnVisible = true;
        QPointer<AboutDialog> m_aboutDialog;
        QPointer<AddTorrentDialog> m_addTorrentDialog;
        QPointer<OptionsDialog> m_optionsDialog;
        QPointer<StatsDialog> m_statsDialog;
        QPointer<TorrentCreatorDialog> m_creatorDialog;
        QSet<quint64> m_pending;
        quint64 m_connectionGeneration = 0;
        QStringList m_syncSelection;
        QString m_syncCurrent;
        bool m_issuingCommand = false;
        bool m_submissionRejected = false;
    };
}
