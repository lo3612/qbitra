// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "rsswidget.h"

#include <algorithm>
#include <limits>
#include <utility>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QHideEvent>
#include <QJsonArray>
#include <QSet>
#include <QItemSelectionModel>
#include <QDesktopServices>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <QUrl>

#include "ui_rssfeeddialog.h"
#include "ui_rsswidget.h"

#include "connection.h"
#include "rssrulesdialog.h"
#include "sensitiveinfo.h"
#include "torrentmetadata.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    // Keep writes serial while sharing one exact readback across a bounded batch.
    constexpr qsizetype ArticleReadBatchSize = 64;

    bool validFeedURL(const QString &text)
    {
        const QUrl url(text, QUrl::StrictMode);
        return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty()
            && ((url.scheme() == u"http") || (url.scheme() == u"https"));
    }

    QString torrentURL(const QJsonObject &article)
    {
        const QString text = Remote::normalizeTorrentSource(article.value(u"torrentURL"_s).toString().trimmed());
        return QUrl(text).userInfo().isEmpty() ? text : QString();
    }

    QString articleKey(const QJsonObject &article)
    {
        QString id = article.value(u"id"_s).toString();
        if (id.isEmpty())
            id = article.value(u"title"_s).toString() + u'\n' + article.value(u"date"_s).toString();
        return article.value(u"_qbitraFeedPath"_s).toString() + QChar::Null + id;
    }
}

Remote::RSSWidget::RSSWidget(Connection *connection, QWidget *parent)
    : QWidget(parent)
    , m_connection {connection}
    , m_ui {std::make_unique<Ui::RSSWidget>()}
    , m_status {new QLabel(this)}
    , m_reload {new QPushButton(tr("Reload"), this)}
    , m_markArticles {new QAction(tr("Mark selected articles read"), this)}
    , m_syncTimer {new QTimer(this)}
{
    m_ui->setupUi(this);
    m_syncTimer->setSingleShot(true);
    m_syncTimer->setObjectName(u"rssSyncTimer"_s);
    connect(m_syncTimer, &QTimer::timeout, this, [this]
    {
        if (isVisible() && !m_requiresReload)
            readSnapshot(false);
    });
    m_markArticles->setObjectName(u"rssMarkArticlesRead"_s);
    connect(m_markArticles, &QAction::triggered, this, &RSSWidget::markArticlesRead);
    setObjectName(u"remoteRSSWidget"_s);
    m_ui->labelWarn->setTextFormat(Qt::PlainText);
    m_ui->labelWarn->hide();
    m_ui->labelWarn->setText(tr("RSS feed fetching is disabled on the server."));
    connect(connection, &Connection::preferencesReceived, this, [this](const quint64 id, const QJsonObject &preferences)
    {
        if (!m_preferencesID || id != m_preferencesID)
            return;
        m_preferencesID = 0;
        const QJsonValue enabled = preferences.value(u"rss_processing_enabled"_s);
        m_ui->labelWarn->setVisible(enabled.isBool() && !enabled.toBool());
    });
    connect(connection, &Connection::preferencesFailed, this, [this](const quint64 id, const QString &)
    {
        if (id == m_preferencesID)
            m_preferencesID = 0;
    });
    auto *scope = new QLabel(tr("RSS feeds and automatic download rules are managed by the connected server."), this);
    scope->setTextFormat(Qt::PlainText);
    scope->setWordWrap(true);
    m_ui->verticalLayout_2->insertWidget(0, scope);
    m_status->setObjectName(u"rssStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_ui->verticalLayout_2->addWidget(m_status);
    m_reload->setObjectName(u"rssReload"_s);
    m_ui->horizontalLayout->insertWidget(3, m_reload);
    m_ui->feedListWidget->setHeaderHidden(true);
    m_ui->feedListWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_ui->feedListWidget->setDragDropMode(QAbstractItemView::InternalMove);
    m_ui->feedListWidget->setDefaultDropAction(Qt::MoveAction);
    m_ui->feedListWidget->viewport()->installEventFilter(this);
    m_ui->feedListWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    m_ui->articleListWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_ui->articleListWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    m_ui->splitterSide->setStretchFactor(0, 0);
    m_ui->splitterSide->setStretchFactor(1, 1);
    m_ui->splitterMain->setStretchFactor(0, 1);
    m_ui->splitterMain->setStretchFactor(1, 1);
    connect(m_ui->actionRename, &QAction::triggered, this, &RSSWidget::moveSelected);
    connect(m_ui->actionEditFeed, &QAction::triggered, this, [this] { editFeed(true); });
    connect(m_ui->actionOpenNewsURL, &QAction::triggered, this, [this]
    {
        const auto *item = m_ui->articleListWidget->currentItem();
        const QJsonObject article = item ? item->data(Qt::UserRole).toJsonObject() : QJsonObject();
        const QString link = article.value(u"link"_s).toString();
        if (available() && validFeedURL(link))
        {
            queueArticleRead(article);
            QDesktopServices::openUrl(QUrl(link));
        }
    });
    connect(m_ui->textBrowser, &QTextBrowser::anchorClicked, this, &RSSWidget::openArticleLink);
    connect(m_reload, &QPushButton::clicked, this, &RSSWidget::refresh);
    connect(m_ui->newFeedButton, &QPushButton::clicked, this, &RSSWidget::addSubscription);
    connect(m_ui->markReadButton, &QPushButton::clicked, this, &RSSWidget::markSelectedRead);
    connect(m_ui->updateAllButton, &QPushButton::clicked, this, [this] { refreshFeeds(true); });
    connect(m_ui->rssDownloaderBtn, &QPushButton::clicked, this, &RSSWidget::showRules);
    connect(m_ui->actionNewSubscription, &QAction::triggered, this, &RSSWidget::addSubscription);
    connect(m_ui->actionNewFolder, &QAction::triggered, this, &RSSWidget::addFolder);
    connect(m_ui->actionDelete, &QAction::triggered, this, &RSSWidget::removeSelected);
    connect(m_ui->actionUpdate, &QAction::triggered, this, [this] { refreshFeeds(false); });
    connect(m_ui->actionUpdateAllFeeds, &QAction::triggered, this, [this] { refreshFeeds(true); });
    connect(m_ui->actionMarkItemsRead, &QAction::triggered, this, &RSSWidget::markSelectedRead);
    connect(m_ui->actionCopyFeedURL, &QAction::triggered, this, [this]
    {
        QStringList urls;
        for (const QString &path : selectedPaths())
        {
            if (m_data && m_data->feeds.contains(path))
                urls.append(m_data->feeds.value(path).url);
        }
        QApplication::clipboard()->setText(urls.join(u'\n'));
    });
    connect(m_ui->actionDownloadTorrent, &QAction::triggered, this, [this]
    {
        if (!available())
            return;
        QStringList urls;
        for (const QListWidgetItem *item : m_ui->articleListWidget->selectedItems())
        {
            const QJsonObject article = item->data(Qt::UserRole).toJsonObject();
            const QString url = torrentURL(article);
            if (!url.isEmpty() && !urls.contains(url))
                urls.append(url);
            if (!url.isEmpty())
                queueArticleRead(article);
        }
        for (const QString &url : urls)
            emit downloadRequested(url);
    });
    connect(m_ui->articleListWidget, &QListWidget::itemDoubleClicked, this, [this]
    {
        m_ui->actionDownloadTorrent->trigger();
    });
    connect(m_ui->feedListWidget, &QTreeWidget::itemSelectionChanged, this, [this]
    {
        if (const auto *item = m_ui->articleListWidget->currentItem())
            queueArticleRead(item->data(Qt::UserRole).toJsonObject());
        showArticles();
    });
    connect(m_ui->articleListWidget, &QListWidget::currentItemChanged, this,
        [this](QListWidgetItem *, const QListWidgetItem *previous)
    {
        if (previous)
            queueArticleRead(previous->data(Qt::UserRole).toJsonObject());
        showArticle();
    });
    connect(m_ui->articleListWidget, &QListWidget::itemSelectionChanged, this, &RSSWidget::updateControls);
    connect(m_ui->feedListWidget, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        if (QTreeWidgetItem *item = m_ui->feedListWidget->itemAt(point); item && !item->isSelected())
            m_ui->feedListWidget->setCurrentItem(item);
        updateControls();
        QMenu menu(this);
        menu.addActions({m_ui->actionNewSubscription, m_ui->actionNewFolder});
        menu.addSeparator();
        menu.addActions({m_ui->actionUpdate, m_ui->actionUpdateAllFeeds, m_ui->actionMarkItemsRead});
        menu.addSeparator();
        menu.addActions({m_ui->actionRename, m_ui->actionEditFeed, m_ui->actionCopyFeedURL, m_ui->actionDelete});
        auto *move = menu.addAction(tr("Move selected items to folder..."));
        move->setEnabled(available() && !busy() && m_data && !m_requiresReload
            && !selectedPaths().contains(QString()) && !selectedPaths().isEmpty()
            && m_connection->profile()->endpoint(Operation::RSSMoveItem));
        connect(move, &QAction::triggered, this, [this]
        {
            const quint64 generation = m_generation;
            QStringList folders = m_data->folders;
            for (QString &folder : folders)
                folder.prepend(u'\\');
            folders.prepend(tr("Root folder"));
            bool accepted = false;
            const QString destination = QInputDialog::getItem(this, tr("Move RSS items"), tr("Destination folder:"),
                folders, 0, false, &accepted);
            if (accepted && generation == m_generation)
                moveItems(destination == folders.first() ? QString() : destination.sliced(1));
        });
        menu.exec(m_ui->feedListWidget->viewport()->mapToGlobal(point));
    });
    connect(m_ui->articleListWidget, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        if (QListWidgetItem *item = m_ui->articleListWidget->itemAt(point); item && !item->isSelected())
            m_ui->articleListWidget->setCurrentItem(item);
        updateControls();
        QMenu menu(this);
        menu.addAction(m_ui->actionDownloadTorrent);
        menu.addAction(m_ui->actionOpenNewsURL);
        menu.addAction(m_markArticles);
        menu.exec(m_ui->articleListWidget->viewport()->mapToGlobal(point));
    });
    connect(m_connection, &Connection::sessionReset, this, &RSSWidget::invalidateSession);
    connect(m_connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            invalidateSession();
        else if (isVisible())
            refresh();
        updateControls();
    });
    connect(m_connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if ((id != m_readID) && !m_issuing)
            return;
        m_issuing = false;
        m_readID = 0;
        const auto data = value.isObject() ? RSSData::fromJSON(value.toObject()) : std::nullopt;
        if (!data)
        {
            m_requiresReload = true;
            m_status->setText(tr("The server returned invalid RSS data. Reload before making changes."));
        }
        else
        {
            const bool confirmed = !m_confirming || verify(*data);
            const bool changed = !m_data || (m_data->raw != data->raw);
            m_data = data;
            if (changed)
                rebuildItems();
            m_requiresReload = !confirmed;
            if (!confirmed)
                m_status->setText(tr("The server did not confirm the RSS change. Reload and review its state before trying again."));
            else if (m_confirming && (m_verification == Verification::Refreshed))
                m_status->setText(tr("The server accepted the refresh request. Feed loading may still be in progress."));
            else if (m_confirming)
                m_status->setText(tr("The RSS change was confirmed by the server."));
            else
                m_status->setText(tr("Loaded %1 feeds from the server.").arg(m_data->feeds.size()));
        }
        if (m_confirming && (m_verification == Verification::ArticleRead))
        {
            for (const auto &article : std::as_const(m_articleReadBatch))
                m_pendingArticleReads.remove(article);
            m_articleReadBatch.clear();
        }
        m_confirming = false;
        m_verification = Verification::None;
        if (m_requiresReload)
        {
            m_changes.clear();
            m_pendingArticleReads.clear();
        }
        else
            submitNext();
        updateControls();
        scheduleSync();
    });
    connect(m_connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if ((id != m_readID) && !m_issuing)
            return;
        m_issuing = false;
        m_readID = 0;
        m_confirming = false;
        m_requiresReload = true;
        m_status->setText(tr("Unable to read RSS data: %1 Reload before making changes.").arg(message));
        m_changes.clear();
        m_pendingArticleReads.clear();
        m_articleReadBatch.clear();
        updateControls();
    });
    connect(m_connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if ((id != m_writeID) && !m_issuing)
            return;
        m_issuing = false;
        m_writeID = 0;
        if (m_verification == Verification::ArticleRead)
        {
            m_articleReadBatch.insert({m_expectedPath, m_expectedArticleID});
            if ((m_articleReadBatch.size() < ArticleReadBatchSize) && !m_changes.isEmpty()
                && (m_changes.first().verification == Verification::ArticleRead))
            {
                submitNext();
                return;
            }
        }
        m_confirming = true;
        readSnapshot(false);
    });
    connect(m_connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if ((id != m_writeID) && !m_issuing)
            return;
        m_issuing = false;
        m_writeID = 0;
        m_confirming = false;
        m_requiresReload = true;
        m_status->setText(tr("RSS change failed: %1 The command was not retried. Reload before making changes.").arg(message));
        m_changes.clear();
        m_pendingArticleReads.clear();
        m_articleReadBatch.clear();
        updateControls();
    });
    updateControls();
}

Remote::RSSWidget::~RSSWidget() = default;

bool Remote::RSSWidget::available() const
{
    return (m_connection->state() == Connection::State::Connected) && m_connection->profile()
        && m_connection->profile()->supports(Feature::RSS);
}

bool Remote::RSSWidget::busy() const
{
    return m_issuing || (m_readID != 0) || (m_writeID != 0);
}

void Remote::RSSWidget::updateControls()
{
    const bool ready = available() && !busy() && m_changes.isEmpty() && m_data && !m_requiresReload;
    const QString path = selectedPath();
    const bool selected = m_data && !path.isEmpty() && m_data->contains(path);
    const bool refreshSupported = available() && m_connection->profile()->supports(Feature::RSSRefresh);
    const bool markSupported = available() && m_connection->profile()->supports(Feature::RSSMarkRead);
    m_reload->setEnabled(available() && !busy());
    m_ui->newFeedButton->setEnabled(ready);
    m_ui->actionNewSubscription->setEnabled(ready);
    m_ui->actionNewFolder->setEnabled(ready);
    m_ui->actionDelete->setEnabled(ready && selected);
    m_ui->actionRename->setText(tr("Rename or move…"));
    m_ui->actionRename->setEnabled(ready && selected && selectedPaths().size() == 1
        && m_connection->profile()->endpoint(Operation::RSSMoveItem));
    m_ui->feedListWidget->setDragEnabled(ready && m_connection->profile()->endpoint(Operation::RSSMoveItem));
    m_ui->feedListWidget->setAcceptDrops(ready && m_connection->profile()->endpoint(Operation::RSSMoveItem));
    const bool editFeedSupported = available() && (m_connection->profile()->endpoint(Operation::RSSSetFeedURL)
        || m_connection->profile()->endpoint(Operation::RSSSetFeedRefreshInterval));
    m_ui->actionEditFeed->setEnabled(ready && selected && selectedPaths().size() == 1 && m_data->feeds.contains(path) && editFeedSupported);
    const auto *articleItem = m_ui->articleListWidget->currentItem();
    const QString articleURL = articleItem ? articleItem->data(Qt::UserRole).toJsonObject().value(u"link"_s).toString() : QString();
    m_ui->actionOpenNewsURL->setEnabled(available() && validFeedURL(articleURL));
    m_ui->actionCopyFeedURL->setEnabled(available() && m_data && m_data->feeds.contains(path));
    m_ui->updateAllButton->setEnabled(ready && refreshSupported);
    m_ui->actionUpdateAllFeeds->setEnabled(ready && refreshSupported);
    m_ui->actionUpdate->setEnabled(ready && selected && refreshSupported);
    m_ui->markReadButton->setEnabled(ready && markSupported);
    m_ui->actionMarkItemsRead->setEnabled(ready && markSupported);
    m_ui->rssDownloaderBtn->setEnabled(available() && !busy());
    const QString unsupportedTip = tr("qBittorrent %1 does not support this feature.").arg(
        redactSensitiveInfo(m_connection->applicationVersion()));
    const QString refreshTip = refreshSupported ? tr("Ask the server to refresh RSS feeds.") : unsupportedTip;
    m_ui->updateAllButton->setToolTip(refreshTip);
    m_ui->actionUpdate->setToolTip(refreshTip);
    m_ui->markReadButton->setToolTip(markSupported ? tr("Mark the selected feed or folder as read on the server.")
        : unsupportedTip);
    m_ui->actionEditFeed->setToolTip(editFeedSupported ? QString() : unsupportedTip);
    bool downloadable = false;
    bool unread = false;
    for (const auto *item : m_ui->articleListWidget->selectedItems())
    {
        const QJsonObject article = item->data(Qt::UserRole).toJsonObject();
        downloadable |= !torrentURL(article).isEmpty();
        unread |= !article.value(u"isRead"_s).toBool() && !article.value(u"id"_s).toString().isEmpty();
    }
    m_ui->actionDownloadTorrent->setEnabled(available() && downloadable);
    m_markArticles->setEnabled(available() && markSupported && !m_requiresReload && unread);
    if (!available() && !busy())
        m_status->setText(tr("Connect to a server with RSS WebAPI support to manage its feeds."));
}

void Remote::RSSWidget::invalidateSession()
{
    m_syncTimer->stop();
    m_loadingPolls = 0;
    ++m_generation;
    m_readID = 0;
    m_writeID = 0;
    m_preferencesID = 0;
    m_ui->labelWarn->hide();
    m_issuing = false;
    m_confirming = false;
    m_requiresReload = false;
    m_verification = Verification::None;
    m_data.reset();
    m_changes.clear();
    m_pendingArticleReads.clear();
    m_articleReadBatch.clear();
    const QSignalBlocker feedBlocker(m_ui->feedListWidget);
    const QSignalBlocker articleBlocker(m_ui->articleListWidget);
    m_ui->feedListWidget->clear();
    m_ui->articleListWidget->clear();
    m_ui->textBrowser->clear();
    if (m_rules)
        m_rules->reject();
    for (QDialog *dialog : findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly))
        dialog->reject();
    updateControls();
}

void Remote::RSSWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!busy() && !m_requiresReload)
        refresh();
}

void Remote::RSSWidget::hideEvent(QHideEvent *event)
{
    m_syncTimer->stop();
    if (const auto *item = m_ui->articleListWidget->currentItem())
        queueArticleRead(item->data(Qt::UserRole).toJsonObject());
    QWidget::hideEvent(event);
}

void Remote::RSSWidget::refresh()
{
    readSnapshot(true);
}

void Remote::RSSWidget::readSnapshot(const bool withPreferences)
{
    if (!available() || busy())
        return;
    m_syncTimer->stop();
    if (withPreferences && !m_confirming && !m_preferencesID)
        m_preferencesID = m_connection->readPreferences();
    m_status->setText(m_confirming ? tr("Reading RSS data to confirm the change…") : tr("Reading RSS data…"));
    m_issuing = true;
    const quint64 id = m_connection->readResource(Operation::RSSItems, {{u"withData"_s, u"true"_s}});
    if (m_issuing)
    {
        m_readID = id;
        m_issuing = false;
    }
    updateControls();
}

void Remote::RSSWidget::scheduleSync()
{
    m_syncTimer->stop();
    if (!isVisible() || !available() || busy() || m_requiresReload)
        return;
    bool loading = false;
    if (m_data)
    {
        for (const RSSFeed &feed : m_data->feeds)
            loading |= feed.loading;
    }
    if (!loading)
        m_loadingPolls = 0;
    m_syncTimer->start(loading && (m_loadingPolls++ < 30) ? 1000 : 30000);
}

QString Remote::RSSWidget::selectedPath() const
{
    const QTreeWidgetItem *item = m_ui->feedListWidget->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

QString Remote::RSSWidget::selectedParentPath() const
{
    const QString path = selectedPath();
    if (!m_data || m_data->folders.contains(path))
        return path;
    return path.contains(u'\\') ? path.first(path.lastIndexOf(u'\\')) : QString();
}

void Remote::RSSWidget::rebuildItems()
{
    const QStringList selected = selectedPaths();
    const QString current = selectedPath();
    const bool initial = m_ui->feedListWidget->topLevelItemCount() == 0;
    QSet<QString> expanded;
    for (QTreeWidgetItemIterator it(m_ui->feedListWidget); *it; ++it)
    {
        if ((*it)->isExpanded())
            expanded.insert((*it)->data(0, Qt::UserRole).toString());
    }
    const int scroll = m_ui->feedListWidget->verticalScrollBar()->value();
    const QSignalBlocker blocker(m_ui->feedListWidget);
    m_ui->feedListWidget->clear();
    auto *all = new QTreeWidgetItem(m_ui->feedListWidget, {tr("All articles")});
    all->setData(0, Qt::UserRole, QString());
    all->setFlags(all->flags() & ~Qt::ItemIsDragEnabled);
    QMap<QString, QTreeWidgetItem *> items {{QString(), all}};
    QStringList paths = m_data->folders;
    paths.append(m_data->feeds.keys());
    paths.sort();
    QTreeWidgetItem *selection = all;
    for (const QString &path : paths)
    {
        const qsizetype separator = path.lastIndexOf(u'\\');
        const QString parent = separator < 0 ? QString() : path.first(separator);
        const QString name = separator < 0 ? path : path.sliced(separator + 1);
        auto *item = new QTreeWidgetItem(items.value(parent, all), {name});
        item->setData(0, Qt::UserRole, path);
        if (const auto feed = m_data->feeds.constFind(path); feed != m_data->feeds.cend())
        {
            item->setToolTip(0, feed->hasError ? tr("The server reports an error loading this feed.")
                : (feed->loading ? tr("The server is loading this feed.") : feed->url));
        }
        items.insert(path, item);
        item->setExpanded(initial || expanded.contains(path));
        if (m_data->feeds.contains(path))
            item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
        if (selected.contains(path))
            item->setSelected(true);
        if (path == current)
            selection = item;
    }
    all->setExpanded(initial || expanded.contains(QString()));
    m_ui->feedListWidget->setCurrentItem(selection, 0, QItemSelectionModel::NoUpdate);
    if (selected.isEmpty() || selected.contains(QString()) || m_ui->feedListWidget->selectedItems().isEmpty())
        all->setSelected(true);
    m_ui->feedListWidget->doItemsLayout();
    m_ui->feedListWidget->verticalScrollBar()->setValue(scroll);
    showArticles();
}

void Remote::RSSWidget::showArticles()
{
    QSet<QString> selected;
    for (const auto *item : m_ui->articleListWidget->selectedItems())
        selected.insert(articleKey(item->data(Qt::UserRole).toJsonObject()));
    const auto *previous = m_ui->articleListWidget->currentItem();
    const QString current = previous ? articleKey(previous->data(Qt::UserRole).toJsonObject()) : QString();
    const int scroll = m_ui->articleListWidget->verticalScrollBar()->value();
    const int bodyScroll = m_ui->textBrowser->verticalScrollBar()->value();
    const QSignalBlocker blocker(m_ui->articleListWidget);
    m_ui->articleListWidget->clear();
    QListWidgetItem *currentItem = nullptr;
    if (m_data)
    {
        QStringList paths = selectedPaths();
        if (paths.isEmpty()) paths.append(selectedPath());
        const QList<QJsonObject> articles = m_data->articles(paths);
        for (const QJsonObject &article : articles)
        {
            auto *item = new QListWidgetItem(article.value(u"title"_s).toString(tr("Untitled article")), m_ui->articleListWidget);
            item->setData(Qt::UserRole, article);
            QFont font = item->font();
            font.setBold(!article.value(u"isRead"_s).toBool());
            item->setFont(font);
            const QString key = articleKey(article);
            item->setSelected(selected.contains(key));
            if (key == current)
                currentItem = item;
        }
    }
    if (currentItem)
        m_ui->articleListWidget->setCurrentItem(currentItem, QItemSelectionModel::NoUpdate);
    else if (m_ui->articleListWidget->count() > 0)
        m_ui->articleListWidget->setCurrentRow(0);
    showArticle();
    m_ui->articleListWidget->doItemsLayout();
    m_ui->articleListWidget->verticalScrollBar()->setValue(scroll);
    if (currentItem)
        m_ui->textBrowser->verticalScrollBar()->setValue(bodyScroll);
    updateControls();
}

void Remote::RSSWidget::showArticle()
{
    const QListWidgetItem *item = m_ui->articleListWidget->currentItem();
    if (item)
    {
        const QJsonObject article = item->data(Qt::UserRole).toJsonObject();
        const QString heading = article.value(u"title"_s).toString() + u'\n'
            + article.value(u"date"_s).toString();
        m_ui->textBrowser->setPlainText(heading + u"\n"_s + article.value(u"description"_s).toString());
    }
    else
        m_ui->textBrowser->clear();
    updateControls();
}

void Remote::RSSWidget::addSubscription()
{
    editFeed(false);
}

void Remote::RSSWidget::editFeed(const bool existing)
{
    if (!available() || busy() || !m_data || m_requiresReload)
        return;
    const QString originalPath = selectedPath();
    if (existing && !m_data->feeds.contains(originalPath))
        return;
    const RSSFeed original = m_data->feeds.value(originalPath);
    const bool canEditURL = !existing || m_connection->profile()->endpoint(Operation::RSSSetFeedURL).has_value();
    const bool canEditInterval = m_connection->profile()->endpoint(Operation::RSSSetFeedRefreshInterval).has_value();
    const quint64 generation = m_generation;
    QDialog dialog(this);
    Ui::RSSFeedDialog ui;
    ui.setupUi(&dialog);
    dialog.setObjectName(existing ? u"remoteRSSFeedEditor"_s : u"remoteRSSSubscriptionDialog"_s);
    dialog.setWindowTitle(existing ? tr("Edit RSS feed") : tr("New subscription"));
    ui.textFeedURL->setText(original.url);
    ui.textFeedURL->setReadOnly(!canEditURL);
    ui.labelFeedURL->setBuddy(ui.textFeedURL);
    const int shownInterval = static_cast<int>((std::min)(original.refreshInterval, static_cast<qint64>((std::numeric_limits<int>::max)())));
    ui.spinRefreshInterval->setRange(0, (std::numeric_limits<int>::max)());
    ui.spinRefreshInterval->setValue(shownInterval);
    ui.spinRefreshInterval->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    ui.spinRefreshInterval->setSuffix(tr(" sec"));
    ui.spinRefreshInterval->setSpecialValueText(tr("Server default"));
    ui.labelRefreshInterval->setBuddy(ui.spinRefreshInterval);
    ui.labelRefreshInterval->setVisible(canEditInterval);
    ui.spinRefreshInterval->setVisible(canEditInterval);
    QLineEdit *path = nullptr;
    if (!existing)
    {
        ui.textFeedURL->clear();
        ui.spinRefreshInterval->setValue(0);
        path = new QLineEdit(RSSData::joinPath(selectedParentPath(), tr("New feed")), &dialog);
        path->setObjectName(u"rssFeedPath"_s);
        auto *label = new QLabel(tr("Feed path:"), &dialog);
        label->setBuddy(path);
        ui.gridLayout->addWidget(label, 2, 0);
        ui.gridLayout->addWidget(path, 2, 1);
        QWidget::setTabOrder(ui.spinRefreshInterval, path);
    }
    const auto update = [&]
    {
        ui.buttonBox->button(QDialogButtonBox::Ok)->setEnabled((generation == m_generation) && m_data
            && ((existing && ui.textFeedURL->text() == original.url) || validFeedURL(ui.textFeedURL->text().trimmed()))
            && (!path || (RSSData::validPath(path->text()) && !m_data->contains(path->text()))));
    };
    connect(ui.textFeedURL, &QLineEdit::textChanged, &dialog, update);
    if (path)
        connect(path, &QLineEdit::textChanged, &dialog, update);
    connect(ui.buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(ui.buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    if ((dialog.exec() != QDialog::Accepted) || (generation != m_generation) || !available() || busy() || !m_data)
        return;
    const QString url = ui.textFeedURL->text().trimmed();
    const qint64 interval = ui.spinRefreshInterval->value();
    if (path)
    {
        QMap<QString, QString> parameters {{u"url"_s, url}, {u"path"_s, path->text()}};
        if (canEditInterval)
            parameters.insert(u"refreshInterval"_s, QString::number(interval));
        submit(Operation::RSSAddFeed, parameters, Verification::AddedFeed, path->text(), url,
            canEditInterval ? std::optional {interval} : std::nullopt);
        return;
    }
    if (canEditURL && (ui.textFeedURL->text() != original.url) && (url != original.url))
        m_changes.append({Operation::RSSSetFeedURL, {{u"path"_s, originalPath}, {u"url"_s, url}},
            Verification::AddedFeed, originalPath, url, std::nullopt});
    if (canEditInterval && (interval != shownInterval))
        m_changes.append({Operation::RSSSetFeedRefreshInterval,
            {{u"path"_s, originalPath}, {u"refreshInterval"_s, QString::number(interval)}},
            Verification::FeedRefreshInterval, originalPath, {}, interval});
    submitNext();
}

void Remote::RSSWidget::addFolder()
{
    if (!available() || busy() || !m_data || m_requiresReload)
        return;
    const quint64 generation = m_generation;
    QInputDialog dialog(this);
    dialog.setObjectName(u"remoteRSSFolderDialog"_s);
    dialog.setWindowTitle(tr("New folder"));
    dialog.setLabelText(tr("Folder path on the server:"));
    dialog.setTextValue(RSSData::joinPath(selectedParentPath(), tr("New folder")));
    if ((dialog.exec() != QDialog::Accepted) || (generation != m_generation) || !available() || busy() || !m_data)
        return;
    const QString path = dialog.textValue();
    if (!RSSData::validPath(path) || m_data->contains(path))
    {
        m_status->setText(tr("Choose a valid, unused RSS folder path."));
        return;
    }
    submit(Operation::RSSAddFolder, {{u"path"_s, path}}, Verification::AddedFolder, path);
}

void Remote::RSSWidget::removeSelected()
{
    const QStringList paths = selectedPaths();
    if (!available() || busy() || !m_data || m_requiresReload || paths.isEmpty() || paths.contains(QString()))
        return;
    const quint64 generation = m_generation;
    const auto result = QMessageBox::question(this, tr("Delete RSS item"),
        tr("Delete \"%1\" and any contained feeds from the remote server?").arg(paths.join(u"\", \""_s)),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if ((result != QMessageBox::Yes) || (generation != m_generation) || !available() || busy())
        return;
    for (const QString &path : paths)
        m_changes.append({Operation::RSSRemoveItem, {{u"path"_s, path}}, Verification::RemovedItem, path, {}});
    submitNext();
}

void Remote::RSSWidget::refreshFeeds(const bool all)
{
    if (!available() || busy() || !m_data || m_requiresReload || !m_connection->profile()->supports(Feature::RSSRefresh))
        return;
    submitSelected(Operation::RSSRefreshItem, Verification::Refreshed, u"itemPath"_s, all);
}

void Remote::RSSWidget::moveSelected()
{
    const QString path = selectedPath();
    if (!available() || busy() || !m_data || m_requiresReload || path.isEmpty()) return;
    const quint64 generation = m_generation;
    bool accepted = false;
    const QString destination = QInputDialog::getText(this, tr("Rename or move RSS item"),
        tr("Destination path (include the item name):"), QLineEdit::Normal, path, &accepted);
    if (!accepted || generation != m_generation || !available() || busy() || !m_data) return;
    if (!RSSData::validPath(destination) || m_data->contains(destination) || destination.startsWith(path + u'\\'))
    { m_status->setText(tr("Choose a valid, unused destination outside the selected folder.")); return; }
    const QString parent = destination.section(u'\\', 0, -2);
    if (destination.contains(u'\\') && !m_data->folders.contains(parent))
    { m_status->setText(tr("Create the destination folder first.")); return; }
    submit(Operation::RSSMoveItem, {{u"itemPath"_s, path}, {u"destPath"_s, destination}}, Verification::MovedItem, path, destination);
}

void Remote::RSSWidget::markSelectedRead()
{
    if (!available() || busy() || !m_data || m_requiresReload || !m_connection->profile()->supports(Feature::RSSMarkRead))
        return;
    submitSelected(Operation::RSSMarkAsRead, Verification::MarkedRead, u"itemPath"_s);
}

void Remote::RSSWidget::queueArticleRead(const QJsonObject &article)
{
    const QString path = article.value(u"_qbitraFeedPath"_s).toString();
    const QString id = article.value(u"id"_s).toString();
    if (!available() || m_requiresReload || !m_data || id.isEmpty() || !m_data->feeds.contains(path)
        || article.value(u"isRead"_s).toBool() || !m_connection->profile()->supports(Feature::RSSMarkRead))
        return;
    const QPair<QString, QString> key {path, id};
    if (m_pendingArticleReads.contains(key))
        return;
    m_pendingArticleReads.insert(key);
    m_changes.append({Operation::RSSMarkAsRead, {{u"itemPath"_s, path}, {u"articleId"_s, id}},
        Verification::ArticleRead, path, {}, std::nullopt, id});
    if (!busy() && (m_changes.size() == 1))
        QTimer::singleShot(0, this, &RSSWidget::submitNext);
}

void Remote::RSSWidget::markArticlesRead()
{
    for (const auto *item : m_ui->articleListWidget->selectedItems())
        queueArticleRead(item->data(Qt::UserRole).toJsonObject());
}

void Remote::RSSWidget::openArticleLink(const QUrl &link)
{
    if (!available())
        return;
    const auto *item = m_ui->articleListWidget->currentItem();
    if (!item)
        return;
    const QJsonObject article = item->data(Qt::UserRole).toJsonObject();
    const QString direct = normalizeTorrentSource(link.toString());
    QUrl target = QUrl(direct).scheme() == u"magnet" ? QUrl(direct) : link;
    if (target.isRelative())
    {
        QUrl base(article.value(u"link"_s).toString());
        if (!validFeedURL(base.toString()) && m_data)
            base = QUrl(m_data->feeds.value(article.value(u"_qbitraFeedPath"_s).toString()).url);
        target = base.resolved(target);
    }
    const QString source = normalizeTorrentSource(target.toString());
    if (!target.userInfo().isEmpty())
        return;
    if (!source.isEmpty() && ((QUrl(source).scheme() == u"magnet")
        || target.path().endsWith(u".torrent", Qt::CaseInsensitive)))
    {
        queueArticleRead(article);
        emit downloadRequested(source);
    }
    else if (validFeedURL(target.toString()))
    {
        queueArticleRead(article);
        QDesktopServices::openUrl(target);
    }
}

QStringList Remote::RSSWidget::selectedPaths() const
{
    QStringList paths;
    for (const QTreeWidgetItem *item : m_ui->feedListWidget->selectedItems())
        paths.append(item->data(0, Qt::UserRole).toString());
    paths.removeDuplicates();
    paths.sort();
    QStringList roots;
    for (const QString &path : paths)
    {
        bool contained = false;
        for (const QString &root : roots)
            contained |= root.isEmpty() || path.startsWith(root + u'\\');
        if (!contained)
            roots.append(path);
    }
    return roots;
}

void Remote::RSSWidget::submitSelected(const Operation operation, const Verification verification, const QString &parameter, const bool all)
{
    QStringList paths = all ? QStringList {QString()} : selectedPaths();
    if (paths.isEmpty()) paths.append(selectedPath());
    for (const QString &path : paths)
        m_changes.append({operation, {{parameter, path}}, verification, path, {}});
    submitNext();
}

void Remote::RSSWidget::submitNext()
{
    if (busy() || m_changes.isEmpty() || !available() || m_requiresReload)
        return;
    const PendingChange change = m_changes.takeFirst();
    submit(change.operation, change.parameters, change.verification, change.path, change.url, change.refreshInterval, change.articleID);
}

bool Remote::RSSWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_ui->feedListWidget->viewport() && event->type() == QEvent::Drop)
    {
        auto *drop = static_cast<QDropEvent *>(event);
        if (drop->source() == m_ui->feedListWidget && available() && !busy() && m_data && !m_requiresReload)
        {
            const QTreeWidgetItem *target = m_ui->feedListWidget->itemAt(drop->position().toPoint());
            const QString folder = target ? target->data(0, Qt::UserRole).toString() : QString();
            moveItems(folder);
            drop->setDropAction(Qt::MoveAction);
            drop->accept();
        }
        else
            drop->ignore();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void Remote::RSSWidget::moveItems(const QString &folder)
{
    if (!available() || busy() || m_requiresReload || !m_changes.isEmpty() || !m_data
        || !m_connection->profile()->endpoint(Operation::RSSMoveItem)
        || (!folder.isEmpty() && !m_data->folders.contains(folder)))
        return;
    QList<PendingChange> changes;
    QSet<QString> destinations;
    for (const QString &path : selectedPaths())
    {
        const QString destination = (folder.isEmpty() ? QString() : folder + u'\\') + path.section(u'\\', -1);
        if (destination == path) continue;
        if (path.isEmpty() || !RSSData::validPath(destination) || destination.startsWith(path + u'\\')
            || m_data->contains(destination) || destinations.contains(destination))
        {
            m_status->setText(tr("Choose a valid, unused destination outside the selected folder."));
            return;
        }
        destinations.insert(destination);
        changes.append({Operation::RSSMoveItem, {{u"itemPath"_s, path}, {u"destPath"_s, destination}},
            Verification::MovedItem, path, destination});
    }
    m_changes.append(changes);
    submitNext();
}

void Remote::RSSWidget::submit(const Operation operation, const QMap<QString, QString> &parameters,
    const Verification verification, const QString &path, const QString &url, const std::optional<qint64> refreshInterval,
    const QString &articleID)
{
    if (!available() || busy() || m_requiresReload)
        return;
    m_verification = verification;
    m_expectedPath = path;
    m_expectedURL = url;
    m_expectedRefreshInterval = refreshInterval;
    m_expectedArticleID = articleID;
    m_syncTimer->stop();
    m_status->setText(tr("Sending RSS change to the server…"));
    m_issuing = true;
    const quint64 id = m_connection->submit(operation, parameters);
    if (m_issuing)
    {
        m_writeID = id;
        m_issuing = false;
    }
    if ((verification != Verification::ArticleRead) || m_articleReadBatch.isEmpty())
        updateControls();
}

bool Remote::RSSWidget::verify(const RSSData &data) const
{
    const auto feed = data.feeds.constFind(m_expectedPath);
    switch (m_verification)
    {
    case Verification::AddedFeed:
        return (feed != data.feeds.cend()) && (feed->url == m_expectedURL)
            && (!m_expectedRefreshInterval || (feed->refreshInterval == *m_expectedRefreshInterval));
    case Verification::FeedRefreshInterval:
        return (feed != data.feeds.cend()) && m_expectedRefreshInterval
            && (feed->refreshInterval == *m_expectedRefreshInterval);
    case Verification::AddedFolder:
        return data.folders.contains(m_expectedPath);
    case Verification::MovedItem:
        return data.contains(m_expectedURL) && !data.contains(m_expectedPath);
    case Verification::RemovedItem:
        return !data.contains(m_expectedPath);
    case Verification::MarkedRead:
        if (!data.contains(m_expectedPath))
            return false;
        for (const QJsonObject &article : data.articles(m_expectedPath))
        {
            if (!article.value(u"isRead"_s).isBool() || !article.value(u"isRead"_s).toBool())
                return false;
        }
        return true;
    case Verification::Refreshed:
        return data.contains(m_expectedPath);
    case Verification::ArticleRead:
    {
        QSet<QString> paths;
        for (const auto &article : m_articleReadBatch)
            paths.insert(article.first);
        auto remaining = m_articleReadBatch;
        for (const QString &path : paths)
        {
            const auto articleFeed = data.feeds.constFind(path);
            if (articleFeed == data.feeds.cend())
                return false;
            for (const QJsonObject &article : articleFeed->articles)
            {
                if (article.value(u"isRead"_s).toBool())
                    remaining.remove({path, article.value(u"id"_s).toString()});
            }
        }
        return remaining.isEmpty();
    }
    case Verification::None:
        return true;
    }
    return false;
}

void Remote::RSSWidget::showRules()
{
    if (!available() || busy())
        return;
    if (m_rules)
    {
        m_rules->show();
        m_rules->raise();
        return;
    }
    m_rules = new RSSRulesDialog(m_connection, this);
    m_rules->open();
}
