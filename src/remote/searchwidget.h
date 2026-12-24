// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QJsonArray>
#include <QList>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

class QComboBox;
class QDialog;
class QJsonValue;
class QLabel;
class QLineEdit;
class QPushButton;
class QProgressBar;
class QShowEvent;
class QTableWidget;

namespace Remote
{
    class Connection;
    class AddTorrentDialog;
    enum class Operation;

    class SearchWidget final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(SearchWidget)

    public:
        explicit SearchWidget(Connection *connection, QWidget *parent = nullptr);
        void refreshFormattedValues();

    signals:
        void locateRequested(const QStringList &ids);

    protected:
        void showEvent(QShowEvent *event) override;

    private:
        struct Job
        {
            int id;
            QString pattern;
            int total;
            bool running;
        };

        void refresh();
        void readStatus();
        void readResults();
        void readPlugins();
        void receiveStatus(const QJsonValue &value);
        void receiveResults(const QJsonValue &value);
        void receivePlugins(const QJsonValue &value);
        void rebuildCategories();
        void selectPage(int offset);
        void startSearch();
        void addResult();
        void submit(Operation operation, const QMap<QString, QString> &parameters = {});
        void finishCommand(quint64 id);
        void failRequest(quint64 id, const QString &message);
        void invalidateRequests();
        void resetSession();
        void updateControls();
        void updatePluginFeedback();
        void beginPluginWait(const QJsonArray &plugins);
        void finishPluginWait(bool confirmed);
        bool pluginChangeConfirmed() const;
        bool supports(Operation operation) const;
        int currentJobID() const;
        Job *currentJob();

        Connection *m_connection;
        QPointer<AddTorrentDialog> m_addDialog;
        QLineEdit *m_pattern;
        QComboBox *m_pluginFilter;
        QComboBox *m_category;
        QPushButton *m_start;
        QPushButton *m_managePlugins;
        QComboBox *m_history;
        QPushButton *m_refresh;
        QPushButton *m_stop;
        QPushButton *m_delete;
        QTableWidget *m_results;
        QProgressBar *m_progress;
        QPushButton *m_add;
        QPushButton *m_previous;
        QPushButton *m_next;
        QLabel *m_pageInfo;
        QLabel *m_feedback;
        QDialog *m_pluginDialog;
        QTableWidget *m_pluginTable;
        QProgressBar *m_pluginProgress;
        QLineEdit *m_pluginSource;
        QPushButton *m_installPlugin;
        QPushButton *m_enablePlugin;
        QPushButton *m_uninstallPlugin;
        QPushButton *m_updatePlugins;
        QPushButton *m_refreshPlugins;
        QLabel *m_pluginFeedback;
        QTimer m_timer;
        QList<Job> m_jobs;
        QJsonArray m_plugins;
        int m_offset = 0;
        int m_preferredJobID = 0;
        int m_pluginRefreshes = 0;
        int m_pluginWaitAttempts = 0;
        int m_pluginWaitLimit = 0;
        Operation m_pluginWaitCommand {};
        QJsonArray m_pluginWaitSnapshot;
        bool m_statusLoaded = false;
        bool m_resultsLoaded = false;
        bool m_pluginsLoaded = false;
        quint64 m_statusRequest = 0;
        quint64 m_resultsRequest = 0;
        quint64 m_pluginsRequest = 0;
        quint64 m_startRequest = 0;
        quint64 m_commandRequest = 0;
        Operation m_command {};
    };
}
