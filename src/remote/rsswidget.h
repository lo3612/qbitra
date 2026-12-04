// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>
#include <optional>

#include <QMap>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QWidget>

#include "apiprofile.h"
#include "rssdata.h"

class QLabel;
class QAction;
class QHideEvent;
class QPushButton;
class QShowEvent;
class QTimer;
class QUrl;
class QTreeWidgetItem;

namespace Ui
{
    class RSSWidget;
}

namespace Remote
{
    class Connection;
    class RSSRulesDialog;

    class RSSWidget final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(RSSWidget)

    public:
        explicit RSSWidget(Connection *connection, QWidget *parent = nullptr);
        ~RSSWidget() override;

    public slots:
        void refresh();
        void moveItems(const QString &folder);

    signals:
        void downloadRequested(const QString &url);

    protected:
        void showEvent(QShowEvent *event) override;
        void hideEvent(QHideEvent *event) override;
        bool eventFilter(QObject *watched, QEvent *event) override;

    private:
        enum class Verification
        {
            None,
            AddedFeed,
            AddedFolder,
            RemovedItem,
            MarkedRead,
            ArticleRead,
            Refreshed,
            MovedItem,
            FeedRefreshInterval
        };

        bool available() const;
        bool busy() const;
        void updateControls();
        void invalidateSession();
        void readSnapshot(bool withPreferences);
        void scheduleSync();
        void queueArticleRead(const QJsonObject &article);
        void markArticlesRead();
        void openArticleLink(const QUrl &link);
        void rebuildItems();
        void showArticles();
        void showArticle();
        void addSubscription();
        void addFolder();
        void removeSelected();
        void moveSelected();
        void editFeed(bool existing);
        void refreshFeeds(bool all);
        void markSelectedRead();
        void showRules();
        QString selectedPath() const;
        QString selectedParentPath() const;
        QStringList selectedPaths() const;
        void submitSelected(Operation operation, Verification verification, const QString &parameter, bool all = false);
        void submitNext();
        struct PendingChange
        {
            Operation operation;
            QMap<QString, QString> parameters;
            Verification verification;
            QString path;
            QString url;
            std::optional<qint64> refreshInterval = std::nullopt;
            QString articleID;
        };
        QList<PendingChange> m_changes;
        QSet<QPair<QString, QString>> m_pendingArticleReads;
        QSet<QPair<QString, QString>> m_articleReadBatch;
        void submit(Operation operation, const QMap<QString, QString> &parameters, Verification verification,
            const QString &path = {}, const QString &url = {}, std::optional<qint64> refreshInterval = std::nullopt,
            const QString &articleID = {});
        bool verify(const RSSData &data) const;

        Connection *m_connection;
        std::unique_ptr<Ui::RSSWidget> m_ui;
        QLabel *m_status;
        QPushButton *m_reload;
        QAction *m_markArticles;
        QTimer *m_syncTimer;
        int m_loadingPolls = 0;
        QPointer<RSSRulesDialog> m_rules;
        std::optional<RSSData> m_data = std::nullopt;
        quint64 m_generation = 0;
        quint64 m_readID = 0;
        quint64 m_preferencesID = 0;
        quint64 m_writeID = 0;
        bool m_issuing = false;
        bool m_confirming = false;
        bool m_requiresReload = false;
        Verification m_verification = Verification::None;
        QString m_expectedPath;
        QString m_expectedURL;
        std::optional<qint64> m_expectedRefreshInterval = std::nullopt;
        QString m_expectedArticleID;
    };
}
