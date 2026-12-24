// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef Q_MOC_RUN
#include <QObject>
class RSSChecks : public QObject
{
    Q_OBJECT
private slots:
    void feedSnapshot();
    void articleOrderingAndLargeSnapshot();
    void articleSources();
    void readerSynchronizationAndReadState();
    void individualReadMustBeConfirmed();
    void articleLinks();
    void concurrentRuleSave_data();
    void concurrentRuleSave();
    void ruleDraftRecovery_data();
    void ruleDraftRecovery();
    void captureURL(const QUrl &url);
    void feedEdits();
    void rulesWorkflow();
    void legacyContentLayout_data();
    void legacyContentLayout();
    void importMustConfirmContent();
    void importNormalizesServerReadback();
    void olderServer();
};
#else
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>
#include <QUrlQuery>

#include "remote/connection.h"
#include "remote/rssdata.h"
#include "remote/rssrulesdialog.h"
#include "remote/rsswidget.h"
#include "remote/torrentmetadata.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;

class FakeRSS : public QTcpServer
{
public:
    explicit FakeRSS(QByteArray api = "2.16.2") : apiVersion(std::move(api))
    {
        if (!listen(QHostAddress::LocalHost))
            qFatal("Cannot bind loopback");
        rules.insert(u"Example"_s, QJsonDocument::fromJson(R"({"enabled":true,"mustContain":"match","lastMatch":"Sat, 28 Nov 2026 12:00:00 +0000","previouslyMatchedEpisodes":["S1E1"],"torrentParams":{"unknown_field":"leave it","tags":["old"],"stop_condition":"FilesChecked","use_auto_tmm":true,"stopped":false}})").object());
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (auto *socket = nextPendingConnection())
            {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { handle(socket); });
            }
        });
    }
    Remote::ConnectionOptions options() const
    {
        return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())), .apiKey = u"test-key"_s,
            .requestTimeoutMs = 5000, .pollIntervalMs = 60000};
    }

    QJsonObject rules;
    QJsonObject feeds;
    QList<QByteArray> writes;
    QByteArray imported;
    bool ignoreImport = false;
    bool normalizeImport = false;
    QString requestedMatch;
    QByteArray apiVersion;
    int itemReads = 0;
    int preferenceReads = 0;
    bool delayedRefresh = false;
    bool ignoreMark = false;
    QList<QPair<QString, QString>> markedArticles;
private:
    void handle(QTcpSocket *socket)
    {
        const QByteArray input = socket->property("input").toByteArray() + socket->readAll();
        socket->setProperty("input", input);
        const qsizetype end = input.indexOf("\r\n\r\n");
        if (end < 0 || socket->property("handled").toBool())
            return;
        const auto length = QRegularExpression(u"^Content-Length: ([0-9]+)"_s,
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption).match(QString::fromLatin1(input.first(end)));
        const qsizetype size = length.captured(1).toLongLong();
        if (input.size() < end + 4 + size)
            return;
        socket->setProperty("handled", true);
        const auto tokens = input.first(input.indexOf("\r\n")).split(' ');
        const bool post = tokens.first() == "POST";
        const QUrl url = QUrl::fromEncoded(tokens.value(1));
        const QString path = url.path();
        const QUrlQuery query = post ? QUrlQuery(QString::fromLatin1(input.sliced(end + 4, size))) : QUrlQuery(url);
        const auto arg = [&query](const QString &name) { return query.queryItemValue(name, QUrl::FullyDecoded); };
        QByteArray body;
        QByteArray status = "200 OK";
        if (path == u"/api/v2/app/version")
            body = apiVersion == "2.16.2" ? "v5.3.0" : "v5.2.0";
        else if (path == u"/api/v2/app/webapiVersion")
            body = apiVersion;
        else if (path == u"/api/v2/sync/maindata")
            body = R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})";
        else if (path == u"/api/v2/app/preferences")
        {
            ++preferenceReads;
            body = R"({"rss_processing_enabled":true})";
        }
        else if (path == u"/api/v2/rss/items")
        {
            ++itemReads;
            body = QJsonDocument(feeds).toJson();
        }
        else if (path == u"/api/v2/rss/rules")
            body = QJsonDocument(rules).toJson();
        else if (path == u"/api/v2/rss/exportRules" && !post)
            body = QJsonDocument(rules).toJson();
        else if (path == u"/api/v2/rss/matchingArticles" && !post)
        {
            requestedMatch = arg(u"ruleName"_s);
            body = R"({"Test feed":["Matching title"]})";
        }
        else if (path == u"/api/v2/rss/addFeed" && post)
        {
            writes.append("addFeed:" + arg(u"refreshInterval"_s).toUtf8());
            feeds.insert(arg(u"path"_s), QJsonObject{{u"url"_s,arg(u"url"_s)}, {u"articles"_s,QJsonArray{}},
                {u"refreshInterval"_s,arg(u"refreshInterval"_s).toInt()}});
        }
        else if (path == u"/api/v2/rss/refreshItem" && post)
        {
            writes.append("refreshItem");
            if (delayedRefresh)
            {
                QJsonObject feed = feeds.value(u"Test"_s).toObject();
                feed.insert(u"isLoading"_s, true);
                feeds.insert(u"Test"_s, feed);
                QTimer::singleShot(100, this, [this]
                {
                    QJsonObject updated = feeds.value(u"Test"_s).toObject();
                    updated.insert(u"isLoading"_s, false);
                    QJsonArray articles = updated.value(u"articles"_s).toArray();
                    articles.prepend(QJsonObject{{u"id"_s,u"new"_s},{u"title"_s,u"Arrived later"_s},
                        {u"date"_s,u"Wed, 02 Dec 2026 13:00:00 +0000"_s},{u"isRead"_s,false}});
                    updated.insert(u"articles"_s, articles);
                    feeds.insert(u"Test"_s, updated);
                });
            }
        }
        else if (path == u"/api/v2/rss/markAsRead" && post)
        {
            const QString feedPath = arg(u"itemPath"_s);
            const QString id = arg(u"articleId"_s);
            markedArticles.append({feedPath, id});
            QJsonObject feed = feeds.value(feedPath).toObject();
            QJsonArray articles = feed.value(u"articles"_s).toArray();
            for (qsizetype i = 0; i < articles.size() && !ignoreMark; ++i)
            {
                QJsonObject article = articles.at(i).toObject();
                if (id.isEmpty() || article.value(u"id"_s).toString() == id)
                    article.insert(u"isRead"_s, true);
                articles[i] = article;
            }
            feed.insert(u"articles"_s, articles);
            feeds.insert(feedPath, feed);
        }
        else if ((path == u"/api/v2/rss/setFeedRefreshInterval" || path == u"/api/v2/rss/setFeedURL") && post)
        {
            const QString name = arg(u"path"_s);
            QJsonObject feed = feeds.value(name).toObject();
            if (path.endsWith(u"setFeedURL"))
            {
                writes.append("setFeedURL:" + arg(u"url"_s).toUtf8());
                feed.insert(u"url"_s, arg(u"url"_s));
            }
            else
            {
                const QString val = arg(u"refreshInterval"_s);
                writes.append("setFeedRefreshInterval:" + val.toUtf8());
                if (val.toInt() == 0)
                    feed.remove(u"refreshInterval"_s);
                else
                    feed.insert(u"refreshInterval"_s, val.toInt());
            }
            feeds.insert(name, feed);
        }
        else if (path == u"/api/v2/rss/cloneRule" && post)
        {
            const QString source = arg(u"sourceName"_s);
            const QString name = arg(u"cloneName"_s);
            if (rules.contains(source) && !rules.contains(name))
            {
                auto clone = rules.value(source).toObject();
                clone.insert(u"enabled"_s, false);
                clone.insert(u"lastMatch"_s, QString());
                clone.insert(u"previouslyMatchedEpisodes"_s, QJsonArray());
                rules.insert(name, clone);
            }
        }
        else if (path == u"/api/v2/rss/setRule" && post)
        {
            writes.append("setRule");
            QJsonObject def = QJsonDocument::fromJson(arg(u"ruleDef"_s).toUtf8()).object();
            auto params = def.value(u"torrentParams"_s).toObject();
            for (const QString &key : {u"stop_condition"_s, u"stopped"_s, u"content_layout"_s, u"use_auto_tmm"_s})
            {
                if (params.value(key).isNull())
                    params.remove(key);
            }
            if (def.contains(u"torrentParams"_s))
                def.insert(u"torrentParams"_s, params);
            rules.insert(arg(u"ruleName"_s), def);
        }
        else if (path == u"/api/v2/rss/importRules" && post && input.contains("multipart/form-data"))
        {
            const QByteArray form = input.sliced(end + 4, size);
            const qsizetype start = form.indexOf("\r\n\r\n") + 4;
            imported = form.sliced(start, form.indexOf("\r\n--", start) - start);
            const auto upload = QJsonDocument::fromJson(imported).object();
            for (auto it = upload.constBegin(); it != upload.constEnd(); ++it)
            {
                if (ignoreImport)
                    continue;
                QJsonObject rule = it.value().toObject();
                if (normalizeImport)
                {
                    rule.insert(u"lastMatch"_s, u"server-updated-history"_s);
                    rule.insert(u"previouslyMatchedEpisodes"_s, QJsonArray{u"new episode"_s});
                    rule.insert(u"affectedFeeds"_s, QJsonArray{rule.value(u"affectedFeeds"_s).toString()});
                    rule.insert(u"torrentParams"_s, QJsonObject{{u"content_layout"_s, rule.take(u"torrentContentLayout"_s)}});
                }
                rules.insert(it.key(), rule);
            }
        }
        else
        {
            status = "404 Not Found";
            body = "Unknown route";
        }
        socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size())
            + "\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
};

class RSSChecks : public QObject
{
    Q_OBJECT
    QList<QUrl> m_openedURLs;
private slots:
    void captureURL(const QUrl &url) { m_openedURLs.append(url); }

    void articleOrderingAndLargeSnapshot()
    {
        const auto data = Remote::RSSData::fromJSON(QJsonDocument::fromJson(R"({
            "A":{"url":"https://example.test/a","articles":[
                {"id":"old","title":"Z","date":"Wed, 02 Dec 2026 10:00:00 +0000"},
                {"id":"invalid","title":"A","date":"unknown"}]},
            "B":{"url":"https://example.test/b","articles":[
                {"id":"new","title":"B","date":"Wed, 02 Dec 2026 14:00:00 +0300"}]}
        })").object());
        QVERIFY(data);
        const auto articles = data->articles(QStringList{QString(), u"A"_s, u"B"_s});
        QCOMPARE(articles.size(), 3);
        QCOMPARE(articles.at(0).value(u"id"_s).toString(), u"new"_s);
        QCOMPARE(articles.at(1).value(u"id"_s).toString(), u"old"_s);
        QCOMPARE(articles.at(2).value(u"id"_s).toString(), u"invalid"_s);
        QJsonObject many;
        QJsonArray batch;
        for (int i = 0; i < 500; ++i)
            batch.append(QJsonObject{{u"id"_s,QString::number(i)},{u"title"_s,u"Article"_s}});
        for (int i = 0; i < 101; ++i)
            many.insert(QString::number(i), QJsonObject{{u"url"_s,u"https://example.test/rss"_s},{u"articles"_s,batch}});
        const auto large = Remote::RSSData::fromJSON(many);
        QVERIFY(large);
        QCOMPARE(large->articles(QString()).size(), 50500);
        batch.append(42);
        many.insert(u"malformed"_s,QJsonObject{{u"url"_s,u"https://example.test/rss"_s},{u"articles"_s,batch}});
        QVERIFY(!Remote::RSSData::fromJSON(many));
    }

    void articleSources()
    {
        QCOMPARE(Remote::normalizeTorrentSource(QString(40, u'A')), u"magnet:?xt=urn:btih:"_s + QString(40, u'a'));
        QCOMPARE(Remote::normalizeTorrentSource(QString(32, u'a')), u"magnet:?xt=urn:btih:"_s + QString(32, u'A'));
        QCOMPARE(Remote::normalizeTorrentSource(QString(64, u'B')), u"magnet:?xt=urn:btmh:1220"_s + QString(64, u'b'));
        for (const QString &bad : {u"not a hash"_s, QString(39,u'a'), QString(32,u'1'), u"file:///tmp/a.torrent"_s,
            u"javascript:alert(1)"_s, u"magnet:?dn=missing-xt"_s, u"https:///missing-host"_s})
            QVERIFY2(Remote::normalizeTorrentSource(bad).isEmpty(), qPrintable(bad));
        QCOMPARE(Remote::normalizeTorrentSource(u"https://example.test/a.torrent"_s), u"https://example.test/a.torrent"_s);
        QCOMPARE(Remote::normalizeTorrentSource(u"magnet:?xt=urn:btih:abc"_s), u"magnet:?xt=urn:btih:abc"_s);
    }

    void readerSynchronizationAndReadState()
    {
        FakeRSS server;
        server.delayedRefresh = true;
        server.feeds = QJsonDocument::fromJson(R"({"Test":{"url":"https://example.test/rss","articles":[
            {"id":"one","title":"First","date":"Wed, 02 Dec 2026 12:00:00 +0000","isRead":false},
            {"id":"two","title":"Second","date":"Wed, 02 Dec 2026 11:00:00 +0000","isRead":false},
            {"title":"Missing ID","isRead":false}]}})").object();
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *update = widget.findChild<QPushButton *>("updateAllButton");
        auto *timer = widget.findChild<QTimer *>("rssSyncTimer");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        QVERIFY(list && update && timer && mark);
        QTRY_COMPARE(list->count(), 3);
        QTRY_VERIFY(update->isEnabled());
        QCOMPARE(server.markedArticles.size(), 0);
        list->setCurrentRow(1);
        QTRY_COMPARE(server.markedArticles.size(), 1);
        QCOMPARE(server.markedArticles.first(), (QPair<QString,QString>{u"Test"_s,u"one"_s}));
        QTRY_VERIFY(update->isEnabled());
        QCOMPARE(list->currentItem()->text(), u"Second"_s);
        const int preferences = server.preferenceReads;
        update->click();
        QTRY_COMPARE(list->count(), 4);
        QCOMPARE(list->item(0)->text(), u"Arrived later"_s);
        QCOMPARE(list->currentItem()->text(), u"Second"_s);
        QCOMPARE(server.preferenceReads, preferences);
        QCOMPARE(server.markedArticles.size(), 1);
        QTRY_VERIFY(update->isEnabled());
        mark->trigger();
        QTRY_COMPARE(server.markedArticles.size(), 2);
        QCOMPARE(server.markedArticles.last().second, u"two"_s);
        QTRY_VERIFY(update->isEnabled());
        QVERIFY(!list->currentItem()->font().bold());
        list->setCurrentRow(3);
        QVERIFY(!mark->isEnabled());
        widget.hide();
        QVERIFY(!timer->isActive());
        server.feeds = {};
        widget.show();
        QTRY_COMPARE(list->count(), 0);
        QTRY_VERIFY(timer->isActive());
        connection.disconnectFromServer();
        QTRY_VERIFY(!timer->isActive());
        QCOMPARE(server.markedArticles.size(), 2);
    }

    void articleLinks()
    {
        FakeRSS server;
        server.feeds = QJsonDocument::fromJson(R"({"Test":{"url":"https://example.test/rss","articles":[
            {"id":"one","title":"Hash","isRead":false,"link":"https://example.test/news/page",
             "torrentURL":"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA","description":"<a href='../detail'>Detail</a>"},
            {"id":"two","title":"Unsafe","isRead":true,"torrentURL":"https://user:pass@example.test/a.torrent"}]}})").object();
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        QSignalSpy downloads(&widget, &Remote::RSSWidget::downloadRequested);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *browser = widget.findChild<QTextBrowser *>();
        auto *download = widget.findChild<QAction *>("actionDownloadTorrent");
        QTRY_COMPARE(list->count(), 2);
        QTRY_VERIFY(browser->toPlainText().contains(u"<a href='../detail'>Detail</a>"_s));
        QVERIFY(!browser->toHtml().contains(u"<a href='../detail'>"_s));
        QTRY_VERIFY(download->isEnabled());
        download->trigger();
        QCOMPARE(downloads.size(), 1);
        QCOMPARE(downloads.first().first().toString(), u"magnet:?xt=urn:btih:"_s + QString(40,u'a'));
        QTRY_COMPARE(server.markedArticles.size(), 1);
        QTRY_VERIFY(widget.findChild<QPushButton *>("updateAllButton")->isEnabled());
        m_openedURLs.clear();
        QDesktopServices::setUrlHandler(u"https"_s, this, "captureURL");
        const auto click = [browser](const QString &url)
        {
            return QMetaObject::invokeMethod(browser, "anchorClicked", Qt::DirectConnection, Q_ARG(QUrl,QUrl(url)));
        };
        QVERIFY(click(u"../detail"_s));
        QCOMPARE(m_openedURLs, QList<QUrl>{QUrl(u"https://example.test/detail"_s)});
        QVERIFY(click(u"../file.torrent?token=test"_s));
        QCOMPARE(downloads.size(), 2);
        QCOMPARE(downloads.last().first().toString(), u"https://example.test/file.torrent?token=test"_s);
        QVERIFY(click(QString(40,u'b')));
        QCOMPARE(downloads.size(), 3);
        for (const QString &url : {u"file:///C:/secret"_s,u"javascript:alert(1)"_s,
            u"https://user:password@example.test/a.torrent"_s,u"data:text/html,test"_s})
            QVERIFY(click(url));
        QCOMPARE(downloads.size(), 3);
        QCOMPARE(m_openedURLs.size(), 1);
        QVERIFY(!browser->openLinks());
        QVERIFY(!browser->openExternalLinks());
        QDesktopServices::unsetUrlHandler(u"https"_s);
        list->setCurrentRow(1, QItemSelectionModel::ClearAndSelect);
        QVERIFY(!download->isEnabled());
    }

    void individualReadMustBeConfirmed()
    {
        FakeRSS server;
        server.ignoreMark = true;
        server.feeds = QJsonDocument::fromJson(R"({
            "A":{"url":"https://example.test/a","articles":[{"id":"same","title":"A","isRead":false}]},
            "B":{"url":"https://example.test/b","articles":[{"id":"same","title":"B","isRead":false}]}
        })").object();
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        auto *status = widget.findChild<QLabel *>("rssStatus");
        auto *timer = widget.findChild<QTimer *>("rssSyncTimer");
        auto *reload = widget.findChild<QPushButton *>("rssReload");
        QTRY_COMPARE(list->count(), 2);
        mark->trigger();
        QTRY_VERIFY(status->text().contains("did not confirm"));
        QCOMPARE(server.markedArticles,(QList<QPair<QString,QString>>{{u"A"_s,u"same"_s}}));
        QVERIFY(list->item(0)->font().bold());
        QVERIFY(list->item(1)->font().bold());
        QVERIFY(!mark->isEnabled());
        QVERIFY(!timer->isActive());
        server.ignoreMark = false;
        reload->click();
        QTRY_VERIFY(mark->isEnabled());
        QCOMPARE(server.markedArticles.size(),1); // Reload only reads; it cannot replay the failed write.
        mark->trigger();
        QTRY_VERIFY(status->text().contains("confirmed by"));
        QCOMPARE(server.markedArticles.size(),2);
        QVERIFY(!list->item(0)->font().bold());
        QVERIFY(list->item(1)->font().bold());
        list->setCurrentRow(1);
        QTRY_VERIFY(mark->isEnabled());
        mark->trigger();
        QTRY_COMPARE(server.markedArticles.size(),3);
        QCOMPARE(server.markedArticles.last(),(QPair<QString,QString>{u"B"_s,u"same"_s}));
        QTRY_VERIFY(!list->item(1)->font().bold());
    }

    void concurrentRuleSave_data()
    {
        QTest::addColumn<QString>("change");
        QTest::newRow("preserve-history") << u"history"_s;
        QTest::newRow("reject-config-conflict") << u"config"_s;
        QTest::newRow("reject-deleted-rule") << u"delete"_s;
        QTest::newRow("reject-new-name-collision") << u"collision"_s;
    }

    void concurrentRuleSave()
    {
        QFETCH(QString,change);
        FakeRSS server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        auto *edit = dialog.findChild<QPushButton *>("rssRuleEdit");
        auto *status = dialog.findChild<QLabel *>("rssRulesStatus");
        QTRY_VERIFY(edit->isEnabled());
        const bool collision = change == u"collision";
        QTimer::singleShot(30, &dialog, [&]
        {
            auto *editor = dialog.findChild<QDialog *>("remoteRSSRuleEditor");
            if (!editor) qFatal("Missing rule editor");
            editor->findChild<QLineEdit *>("rssRuleMustContain")->setText("user change");
            if (collision)
                editor->findChild<QLineEdit *>("rssRuleName")->setText("Created elsewhere");
            QJsonObject latest = server.rules.value(u"Example"_s).toObject();
            latest.insert(u"lastMatch"_s,u"Wed, 02 Dec 2026 12:00:00 +0000"_s);
            latest.insert(u"previouslyMatchedEpisodes"_s,QJsonArray{u"S1E1"_s,u"S1E2"_s});
            if (change == u"config") latest.insert(u"mustContain"_s,u"another client"_s);
            server.rules.insert(collision ? u"Created elsewhere"_s : u"Example"_s,latest);
            if (change == u"delete") server.rules.remove(u"Example"_s);
            QTimer::singleShot(30, &dialog, [&]
            {
                auto *confirm = dialog.findChild<QMessageBox *>();
                if (!confirm) qFatal("Missing save confirmation");
                confirm->button(QMessageBox::Save)->click();
            });
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        (collision ? dialog.findChild<QPushButton *>("rssRuleAdd") : edit)->click();
        if (change == u"history")
        {
            QTRY_VERIFY(status->text().contains("confirmed"));
            QCOMPARE(server.writes,QList<QByteArray>{"setRule"});
            const auto saved = server.rules.value(u"Example"_s).toObject();
            QCOMPARE(saved.value(u"mustContain"_s).toString(),u"user change"_s);
            QCOMPARE(saved.value(u"lastMatch"_s).toString(),u"Wed, 02 Dec 2026 12:00:00 +0000"_s);
            QCOMPARE(saved.value(u"previouslyMatchedEpisodes"_s).toArray(),(QJsonArray{u"S1E1"_s,u"S1E2"_s}));
        }
        else
        {
            QTRY_VERIFY(status->text().contains("changed on the server"));
            QVERIFY(server.writes.isEmpty());
            QCOMPARE(server.rules.contains(u"Example"_s),change != u"delete");
            if (change == u"config")
                QCOMPARE(server.rules.value(u"Example"_s).toObject().value(u"mustContain"_s).toString(),u"another client"_s);
        }
    }

    void ruleDraftRecovery_data()
    {
        QTest::addColumn<bool>("deleted");
        QTest::newRow("deleted-existing-rule") << true;
        QTest::newRow("new-rule-name-collision") << false;
    }

    void ruleDraftRecovery()
    {
        QFETCH(bool, deleted);
        FakeRSS server;
        const QJsonObject original = server.rules.value(u"Example"_s).toObject();
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        auto *edit = dialog.findChild<QPushButton *>("rssRuleEdit");
        auto *restore = dialog.findChild<QPushButton *>("rssRuleRestoreDraft");
        auto *status = dialog.findChild<QLabel *>("rssRulesStatus");
        QVERIFY(restore);
        QTRY_VERIFY(edit->isEnabled());
        QVERIFY(!restore->isVisible());

        const auto editorState = [](const QDialog *editor)
        {
            QJsonObject state;
            for (const auto *field : editor->findChildren<QLineEdit *>())
            {
                if (field->objectName().startsWith(u"rssRule"))
                    state.insert(field->objectName(), field->text());
            }
            QJsonArray choices;
            for (const auto *field : editor->findChildren<QComboBox *>())
                choices.append(QJsonValue::fromVariant(field->currentData()));
            state.insert(u"choices"_s, choices);
            QJsonArray checks;
            for (const auto *field : editor->findChildren<QCheckBox *>())
                checks.append(field->isChecked());
            state.insert(u"checks"_s, checks);
            QJsonArray limits;
            for (const auto *field : editor->findChildren<QSpinBox *>())
                limits.append(field->value());
            state.insert(u"limits"_s, limits);
            state.insert(u"ratio"_s, editor->findChild<QDoubleSpinBox *>()->value());
            state.insert(u"feeds"_s, editor->findChild<QPlainTextEdit *>("rssRuleAffectedFeeds")->toPlainText());
            return state;
        };
        const auto confirmSave = [&dialog]
        {
            QTimer::singleShot(30, &dialog, [&dialog]
            {
                auto *confirm = dialog.findChild<QMessageBox *>();
                if (!confirm) qFatal("Missing save confirmation");
                confirm->button(QMessageBox::Save)->click();
            });
        };
        QJsonObject drafted;
        QTimer::singleShot(30, &dialog, [&]
        {
            auto *editor = dialog.findChild<QDialog *>("remoteRSSRuleEditor");
            if (!editor) qFatal("Missing rule editor");
            if (!deleted)
                editor->findChild<QLineEdit *>("rssRuleName")->setText("Requested rule");
            editor->findChild<QLineEdit *>("rssRuleMustContain")->setText("user.*change");
            editor->findChild<QLineEdit *>("rssRuleMustNotContain")->setText("exclude");
            editor->findChild<QLineEdit *>("rssRuleEpisodeFilter")->setText("1x1;");
            editor->findChild<QPlainTextEdit *>("rssRuleAffectedFeeds")->setPlainText("https://example.test/a\nhttps://example.test/b");
            editor->findChild<QCheckBox *>("rssRuleEnabled")->setChecked(false);
            editor->findChild<QCheckBox *>("rssRuleUseRegex")->setChecked(true);
            editor->findChild<QCheckBox *>("rssRuleSmartFilter")->setChecked(true);
            editor->findChild<QSpinBox *>("rssRuleIgnoreDays")->setValue(12);
            editor->findChild<QSpinBox *>("rssRulePriority")->setValue(9);
            editor->findChild<QLineEdit *>("rssRuleCategory")->setText("draft category");
            editor->findChild<QLineEdit *>("rssRuleSavePath")->setText("/srv/draft");
            editor->findChild<QLineEdit *>("rssRuleDownloadPath")->setText("/srv/incomplete");
            editor->findChild<QLineEdit *>("rssRuleTags")->setText("draft, retained");
            for (auto *field : editor->findChildren<QComboBox *>())
                field->setCurrentIndex(field->count() - 1);
            editor->findChild<QCheckBox *>("rssRuleSeedMode")->setChecked(true);
            for (auto *field : editor->findChildren<QSpinBox *>())
            {
                if (field->objectName().isEmpty())
                    field->setValue(123);
            }
            editor->findChild<QDoubleSpinBox *>()->setValue(2.125);
            drafted = editorState(editor);
            if (deleted)
                server.rules.remove(u"Example"_s);
            else
                server.rules.insert(u"Requested rule"_s, original);
            confirmSave();
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        (deleted ? edit : dialog.findChild<QPushButton *>("rssRuleAdd"))->click();
        QTRY_VERIFY(status->text().contains("changed on the server"));
        QVERIFY(server.writes.isEmpty());
        QVERIFY(restore->isVisible());
        QVERIFY(restore->isEnabled());

        QJsonObject recovered;
        bool nameEditable = false;
        QTimer::singleShot(30, &dialog, [&]
        {
            auto *editor = dialog.findChild<QDialog *>("remoteRSSRuleEditor");
            if (!editor) qFatal("Missing recovered rule editor");
            recovered = editorState(editor);
            nameEditable = !editor->findChild<QLineEdit *>("rssRuleName")->isReadOnly();
            editor->reject();
        });
        restore->click();
        QCOMPARE(recovered, drafted);
        QVERIFY(nameEditable);
        QVERIFY(server.writes.isEmpty());
        QCOMPARE(server.rules.contains(u"Example"_s), !deleted);

        QTimer::singleShot(30, &dialog, [&]
        {
            auto *editor = dialog.findChild<QDialog *>("remoteRSSRuleEditor");
            if (!editor) qFatal("Missing recovered rule editor");
            editor->findChild<QLineEdit *>("rssRuleName")->setText("Recovered rule");
            confirmSave();
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        restore->click();
        QTRY_VERIFY(status->text().contains("confirmed"));
        QCOMPARE(server.writes, QList<QByteArray> {"setRule"});
        const QJsonObject saved = server.rules.value(u"Recovered rule"_s).toObject();
        QCOMPARE(saved.value(u"mustContain"_s).toString(), u"user.*change"_s);
        QCOMPARE(saved.value(u"ignoreDays"_s).toInt(), 12);
        QCOMPARE(saved.value(u"priority"_s).toInt(), 9);
        QCOMPARE(saved.value(u"affectedFeeds"_s).toArray(), (QJsonArray {u"https://example.test/a"_s, u"https://example.test/b"_s}));
        const QJsonObject params = saved.value(u"torrentParams"_s).toObject();
        QCOMPARE(params.value(u"tags"_s).toArray(), (QJsonArray {u"draft"_s, u"retained"_s}));
        QCOMPARE(params.value(u"save_path"_s).toString(), u"/srv/draft"_s);
        QCOMPARE(params.value(u"ratio_limit"_s).toDouble(), 2.125);
        if (deleted)
            QCOMPARE(params.value(u"unknown_field"_s).toString(), u"leave it"_s);
        else
            QCOMPARE(server.rules.value(u"Requested rule"_s).toObject(), original);
        QVERIFY(!saved.contains(u"lastMatch"_s));
        QVERIFY(!saved.contains(u"previouslyMatchedEpisodes"_s));
        QVERIFY(!restore->isVisible());
    }

    void feedSnapshot()
    {
        const auto ok = Remote::RSSData::fromJSON(QJsonDocument::fromJson(
            R"({"Old":{"url":"https://example.test/rss","articles":[]},"New":{"url":"https://example.test/other","articles":[],"refreshInterval":120}})").object());
        QVERIFY(ok);
        QCOMPARE(ok->feeds.value(u"Old"_s).refreshInterval, 0);
        QCOMPARE(ok->feeds.value(u"New"_s).refreshInterval, 120);
        const auto invalid = QJsonDocument::fromJson(R"({"Bad":{"url":"https://example.test/rss","articles":[],"refreshInterval":3.5}})").object();
        QVERIFY(!Remote::RSSData::fromJSON(invalid));
    }

    void feedEdits()
    {
        FakeRSS server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *add = widget.findChild<QPushButton *>("newFeedButton");
        auto *edit = widget.findChild<QAction *>("actionEditFeed");
        auto *tree = widget.findChild<QTreeWidget *>("feedListWidget");
        QVERIFY(add && edit && tree);
        QTRY_VERIFY(add->isEnabled());
        QTimer::singleShot(30, &widget, [&widget]
        {
            auto *dialog = widget.findChild<QDialog *>("remoteRSSSubscriptionDialog");
            if (!dialog) qFatal("Missing add dialog");
            dialog->findChild<QLineEdit *>("textFeedURL")->setText("https://example.test/rss");
            dialog->findChild<QLineEdit *>("rssFeedPath")->setText("Test");
            dialog->findChild<QSpinBox *>("spinRefreshInterval")->setValue(120);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        add->click();
        QTRY_VERIFY(add->isEnabled());
        QCOMPARE(server.writes, QList<QByteArray>{"addFeed:120"});
        QVERIFY(tree->topLevelItem(0)->childCount() > 0);
        tree->setCurrentItem(tree->topLevelItem(0)->child(0));
        QTRY_VERIFY(edit->isEnabled());
        QTimer::singleShot(30, &widget, [&widget]
        {
            auto *dialog = widget.findChild<QDialog *>("remoteRSSFeedEditor");
            if (!dialog) qFatal("Missing edit dialog");
            auto *interval = dialog->findChild<QSpinBox *>("spinRefreshInterval");
            if (interval->value() != 120) qFatal("Failed to seed interval");
            interval->setValue(0);
            dialog->findChild<QLineEdit *>("textFeedURL")->setText("https://example.test/new");
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        edit->trigger();
        QTRY_VERIFY(add->isEnabled());
        const QList<QByteArray> expected {"addFeed:120", "setFeedURL:https://example.test/new", "setFeedRefreshInterval:0"};
        QCOMPARE(server.writes, expected);
    }

    void rulesWorkflow()
    {
        FakeRSS server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        auto *clone = dialog.findChild<QPushButton *>("rssRuleClone");
        auto *preview = dialog.findChild<QPushButton *>("rssRuleMatchingArticles");
        auto *status = dialog.findChild<QLabel *>("rssRulesStatus");
        auto *lastMatch = dialog.findChild<QLabel *>("rssRuleLastMatch");
        QVERIFY(clone && preview && status && lastMatch);
        QTRY_VERIFY(clone->isEnabled());
        QVERIFY(!lastMatch->text().contains("Unknown"));
        preview->click();
        QTRY_VERIFY(dialog.findChild<QDialog *>("remoteRSSMatchingArticlesDialog"));
        auto *results = dialog.findChild<QDialog *>("remoteRSSMatchingArticlesDialog");
        QCOMPARE(results->findChild<QTreeWidget *>()->topLevelItem(0)->child(0)->text(0), u"Matching title"_s);
        QCOMPARE(server.requestedMatch, u"Example"_s);
        results->close();

        QTimer::singleShot(30, &dialog, [&dialog]
        {
            auto *box = dialog.findChild<QInputDialog *>("remoteRSSRuleCloneDialog");
            if (!box) qFatal("Missing clone dialog");
            box->setTextValue("Copy");
            box->accept();
        });
        qInfo() << "Cloning"; clone->click(); qInfo() << "Clone submitted";
        QTRY_VERIFY(clone->isEnabled());
        QCOMPARE(dialog.findChild<QListWidget *>()->currentItem()->text(), u"Copy"_s);
        const QJsonObject copy = server.rules.value(u"Copy"_s).toObject();
        QCOMPARE(copy.value(u"enabled"_s).toBool(true), false);
        QVERIFY(copy.value(u"lastMatch"_s).toString().isEmpty());

        QTimer::singleShot(30, &dialog, [&dialog]
        {
            auto *editor = dialog.findChild<QDialog *>("remoteRSSRuleEditor");
            if (!editor) qFatal("Missing rule editor");
            editor->findChild<QLineEdit *>("rssRuleTags")->setText("zeta, alpha, alpha");
            editor->findChild<QComboBox *>("rssRuleStopCondition")->setCurrentIndex(0);
            editor->findChild<QComboBox *>("rssRuleAddState")->setCurrentIndex(0);
            QTimer::singleShot(30, &dialog, [&dialog]
            {
                auto *confirm = dialog.findChild<QMessageBox *>();
                if (!confirm) qFatal("Missing save confirmation");
                confirm->button(QMessageBox::Save)->click();
            });
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        qInfo() << "Editing"; dialog.findChild<QPushButton *>("rssRuleEdit")->click(); qInfo() << "Edit submitted";
        QTRY_VERIFY(clone->isEnabled());
        const auto edited = server.rules.value(u"Copy"_s).toObject().value(u"torrentParams"_s).toObject();
        QCOMPARE(edited.value(u"tags"_s).toArray(), (QJsonArray{u"zeta"_s,u"alpha"_s}));
        QCOMPARE(edited.value(u"unknown_field"_s).toString(), u"leave it"_s);
        QVERIFY(!edited.contains(u"stop_condition"_s));
        QVERIFY(!edited.contains(u"stopped"_s));
        QVERIFY(status->text().contains("confirmed"));

        QTemporaryDir paths;
        QVERIFY(paths.isValid());
        const QString exportPath = paths.filePath("rules.json");
        auto selectFile = [](QWidget &parent, const QString &path)
        {
            QTimer::singleShot(50, &parent, [&parent, path]
            {
                auto *picker = parent.findChild<QFileDialog *>();
                if (!picker) qFatal("Missing file picker");
                auto *input = picker->findChild<QLineEdit *>("fileNameEdit");
                if (!input) qFatal("Missing file name input");
                input->setText(path);
                qInfo() << "File picker accepting" << path << picker->selectedFiles();
                if (!QMetaObject::invokeMethod(picker, "accept"))
                    qFatal("Cannot accept picker");
            });
        };
        selectFile(dialog, exportPath);
        qInfo() << "Exporting"; dialog.findChild<QPushButton *>("rssRulesExport")->click(); qInfo() << "Export submitted";
        QTRY_VERIFY(QFile::exists(exportPath));
        QFile exported(exportPath);
        QVERIFY(exported.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(exported.readAll()).object(), server.rules);
        const QString importPath = paths.filePath("import.json");
        QFile importing(importPath);
        QVERIFY(importing.open(QIODevice::WriteOnly));
        const QByteArray imported = R"({"Copy":{"enabled":false,"mustContain":"replacement"},"Imported":{"enabled":false}})";
        QCOMPARE(importing.write(imported), imported.size());
        importing.close();
        selectFile(dialog, importPath);
        QTimer::singleShot(150, &dialog, [&dialog]
        {
            auto *confirm = dialog.findChild<QMessageBox *>();
            if (!confirm || confirm->detailedText() != u"Copy")
                qFatal("Missing import conflict");
            confirm->button(QMessageBox::Yes)->click();
        });
        qInfo() << "Importing"; dialog.findChild<QPushButton *>("rssRulesImport")->click(); qInfo() << "Import submitted";
        QTRY_VERIFY(clone->isEnabled());
        QCOMPARE(server.imported, imported);
        QVERIFY(server.rules.contains(u"Example"_s));
        QVERIFY(server.rules.contains(u"Imported"_s));
        QCOMPARE(server.rules.value(u"Copy"_s).toObject().value(u"mustContain"_s).toString(), u"replacement"_s);
    }

    void legacyContentLayout_data()
    {
        QTest::addColumn<QByteArray>("api");
        QTest::addColumn<bool>("changeLayout");
        QTest::newRow("legacy-save") << QByteArray("2.15.3") << true;
        QTest::newRow("modern-save") << QByteArray("2.16.2") << true;
        QTest::newRow("modern-migrate") << QByteArray("2.16.2") << false;
    }

    void legacyContentLayout()
    {
        QFETCH(QByteArray, api);
        QFETCH(bool, changeLayout);
        FakeRSS server(api);
        server.rules = {{u"Example"_s, QJsonObject{{u"enabled"_s, false},
            {u"torrentContentLayout"_s, u"NoSubfolder"_s}}}};
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        auto *edit = dialog.findChild<QPushButton *>("rssRuleEdit");
        QTRY_VERIFY(edit->isEnabled());
        QString loadedLayout;
        QTimer::singleShot(30, &dialog, [&]
        {
            auto *editor = dialog.findChild<QDialog *>("remoteRSSRuleEditor");
            if (!editor) qFatal("Missing legacy editor");
            auto *layout = editor->findChild<QComboBox *>("rssRuleContentLayout");
            loadedLayout = layout->currentData().toString();
            if (changeLayout)
                layout->setCurrentIndex(layout->findData(u"Subfolder"_s));
            else
                editor->findChild<QLineEdit *>("rssRuleTags")->setText("migrated");
            QTimer::singleShot(30, &dialog, [&]
            {
                auto *confirm = dialog.findChild<QMessageBox *>();
                if (!confirm) qFatal("Missing legacy save confirmation");
                confirm->button(QMessageBox::Save)->click();
            });
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        edit->click();
        QTRY_VERIFY(edit->isEnabled());
        QCOMPARE(loadedLayout, u"NoSubfolder"_s);
        const auto saved = server.rules.value(u"Example"_s).toObject();
        const QString expected = changeLayout ? u"Subfolder"_s : u"NoSubfolder"_s;
        QCOMPARE(saved.value(u"torrentContentLayout"_s).toString(), expected);
        QVERIFY(!saved.contains(u"contentLayout"_s));
        if (api == "2.16.2")
            QCOMPARE(saved.value(u"torrentParams"_s).toObject().value(u"content_layout"_s).toString(), expected);
    }

    void importMustConfirmContent()
    {
        FakeRSS server;
        server.ignoreImport = true;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        auto *button = dialog.findChild<QPushButton *>("rssRulesImport");
        auto *status = dialog.findChild<QLabel *>("rssRulesStatus");
        QVERIFY(button && status);
        QTRY_VERIFY(button->isEnabled());
        QTemporaryDir dir;
        const QString path = dir.filePath("import.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"Example":{"enabled":false,"mustContain":"changed"}})");
        file.close();
        QTimer::singleShot(30, &dialog, [&]
        {
            auto *picker = dialog.findChild<QFileDialog *>();
            if (!picker) qFatal("Missing import picker");
            picker->findChild<QLineEdit *>("fileNameEdit")->setText(path);
            QMetaObject::invokeMethod(picker, "accept");
        });
        QTimer::singleShot(150, &dialog, [&]
        {
            auto *confirm = dialog.findChild<QMessageBox *>();
            if (!confirm) qFatal("Missing import confirmation");
            confirm->button(QMessageBox::Yes)->click();
        });
        button->click();
        QTRY_VERIFY(status->text().contains("did not confirm"));
        QVERIFY(!button->isEnabled());
    }

    void importNormalizesServerReadback()
    {
        FakeRSS server;
        server.normalizeImport = true;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        auto *button = dialog.findChild<QPushButton *>("rssRulesImport");
        auto *status = dialog.findChild<QLabel *>("rssRulesStatus");
        QTRY_VERIFY(button->isEnabled());
        QTemporaryDir dir;
        const QString path = dir.filePath("import.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"Example":{"enabled":false,"mustContain":"changed","torrentContentLayout":"NoSubfolder","affectedFeeds":"https://example.invalid/feed","lastMatch":"old","previouslyMatchedEpisodes":["old"]}})");
        file.close();
        QTimer::singleShot(30, &dialog, [&]
        {
            auto *picker = dialog.findChild<QFileDialog *>();
            if (!picker) qFatal("Missing import picker");
            picker->findChild<QLineEdit *>("fileNameEdit")->setText(path);
            QMetaObject::invokeMethod(picker, "accept");
        });
        QTimer::singleShot(150, &dialog, [&]
        {
            auto *confirm = dialog.findChild<QMessageBox *>();
            if (!confirm) qFatal("Missing import confirmation");
            confirm->button(QMessageBox::Yes)->click();
        });
        button->click();
        QTRY_VERIFY(status->text().contains("was confirmed"));
        QVERIFY(button->isEnabled());
        QCOMPARE(server.rules.value(u"Example"_s).toObject().value(u"mustContain"_s).toString(), u"changed"_s);
    }

    void olderServer()
    {
        FakeRSS server("2.15.3");
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSRulesDialog dialog(&connection);
        dialog.show();
        QTRY_VERIFY(dialog.findChild<QPushButton *>("rssRuleEdit")->isEnabled());
        QVERIFY(dialog.findChild<QPushButton *>("rssRuleMatchingArticles")->isEnabled());
        QVERIFY(!dialog.findChild<QPushButton *>("rssRuleClone")->isEnabled());
        QVERIFY(!dialog.findChild<QPushButton *>("rssRulesImport")->isEnabled());
        QVERIFY(!dialog.findChild<QPushButton *>("rssRulesExport")->isEnabled());
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *add = widget.findChild<QPushButton *>("newFeedButton");
        QTRY_VERIFY(add->isEnabled());
        QTimer::singleShot(30, &widget, [&widget]
        {
            auto *editor = widget.findChild<QDialog *>("remoteRSSSubscriptionDialog");
            if (!editor || editor->findChild<QSpinBox *>("spinRefreshInterval")->isVisible())
                qFatal("Unexpected interval on old API");
            editor->reject();
        });
        add->click();
    }
};

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    RSSChecks checks;
    return QTest::qExec(&checks, argc, argv);
}
#include "rss_checks.moc"
#endif


