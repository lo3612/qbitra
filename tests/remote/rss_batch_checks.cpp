// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAction>
#include <QAbstractItemModel>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUrl>
#include <QUrlQuery>

#include "remote/connection.h"
#include "remote/rsswidget.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;

namespace
{
    class BatchServer final : public QTcpServer
    {
    public:
        BatchServer()
        {
            if (!listen(QHostAddress::LocalHost))
                qFatal("Cannot bind loopback");
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (auto *socket = nextPendingConnection())
                {
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, this, [this, socket] { receive(socket); });
                }
            });
        }

        Remote::ConnectionOptions options() const
        {
            return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())),
                .apiKey = u"local-mock-token"_s, .requestTimeoutMs = 5000, .pollIntervalMs = 60000};
        }

        void setArticles(const int count)
        {
            feeds = {};
            for (const QString &path : {u"A"_s, u"B"_s})
            {
                QJsonArray articles;
                for (int i = path == u"A" ? 0 : 1; i < count; i += 2)
                {
                    articles.append(QJsonObject{{u"id"_s, QString::number(i / 2)},
                        {u"title"_s, u"Article %1"_s.arg(i)}, {u"isRead"_s, false}});
                }
                feeds.insert(path, QJsonObject{{u"url"_s, u"https://example.test/feed"_s},
                    {u"articles"_s, articles}});
            }
        }

        void releaseWrite()
        {
            if (m_heldWrite)
            {
                --m_activeWrites;
                reply(m_heldWrite, "Ok.");
                m_heldWrite.clear();
            }
        }

        QJsonObject feeds;
        QList<QPair<QString, QString>> writes;
        QPair<QString, QString> ignoredArticle;
        int holdWriteNumber = 0;
        bool failReadback = false;
        int failWriteNumber = 0;
        int itemReads = 0;
        int maxActiveWrites = 0;

    private:
        static void reply(QTcpSocket *socket, const QByteArray &body, const QByteArray &status = "200 OK")
        {
            socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size())
                + "\r\nConnection: close\r\n\r\n" + body);
            socket->disconnectFromHost();
        }

        void receive(QTcpSocket *socket)
        {
            const QByteArray input = socket->property("input").toByteArray() + socket->readAll();
            socket->setProperty("input", input);
            const qsizetype end = input.indexOf("\r\n\r\n");
            if (end < 0 || socket->property("handled").toBool())
                return;
            const auto length = QRegularExpression(u"^Content-Length: ([0-9]+)"_s,
                QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption)
                .match(QString::fromLatin1(input.first(end)));
            const qsizetype size = length.captured(1).toLongLong();
            if (input.size() < end + 4 + size)
                return;
            socket->setProperty("handled", true);
            const auto tokens = input.first(input.indexOf("\r\n")).split(' ');
            const QUrl url = QUrl::fromEncoded(tokens.value(1));
            const QString path = url.path();
            if (path == u"/api/v2/app/version")
                reply(socket, "v5.3.0");
            else if (path == u"/api/v2/app/webapiVersion")
                reply(socket, "2.16.2");
            else if (path == u"/api/v2/sync/maindata")
                reply(socket, R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})");
            else if (path == u"/api/v2/app/preferences")
                reply(socket, R"({"rss_processing_enabled":true})");
            else if (path == u"/api/v2/rss/items")
            {
                ++itemReads;
                if (failReadback && !writes.isEmpty())
                    reply(socket, "Read failed", "503 Service Unavailable");
                else
                    reply(socket, QJsonDocument(feeds).toJson(QJsonDocument::Compact));
            }
            else if (path == u"/api/v2/rss/markAsRead" && tokens.first() == "POST")
            {
                const QUrlQuery query(QString::fromLatin1(input.sliced(end + 4, size)));
                const QPair<QString, QString> article {query.queryItemValue(u"itemPath"_s, QUrl::FullyDecoded),
                    query.queryItemValue(u"articleId"_s, QUrl::FullyDecoded)};
                writes.append(article);
                maxActiveWrites = qMax(maxActiveWrites, ++m_activeWrites);
                if (writes.size() == failWriteNumber)
                {
                    --m_activeWrites;
                    reply(socket, "Write failed", "500 Internal Server Error");
                    return;
                }
                if (article != ignoredArticle)
                {
                    auto feed = feeds.value(article.first).toObject();
                    auto articles = feed.value(u"articles"_s).toArray();
                    for (qsizetype i = 0; i < articles.size(); ++i)
                    {
                        auto value = articles.at(i).toObject();
                        if (value.value(u"id"_s).toString() == article.second)
                        {
                            value.insert(u"isRead"_s, true);
                            articles[i] = value;
                        }
                    }
                    feed.insert(u"articles"_s, articles);
                    feeds.insert(article.first, feed);
                }
                if (writes.size() == holdWriteNumber)
                {
                    m_heldWrite = socket;
                }
                else
                {
                    --m_activeWrites;
                    reply(socket, "Ok.");
                }
            }
            else
                reply(socket, "Unknown route", "404 Not Found");
        }

        int m_activeWrites = 0;
        QPointer<QTcpSocket> m_heldWrite;
    };
}

class RSSBatchChecks final : public QObject
{
    Q_OBJECT

private slots:
    void readbacksAreBatchedAndDuplicateArticlesAreNotQueued()
    {
        BatchServer server;
        server.setArticles(130);
        server.holdWriteNumber = 1;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        auto *status = widget.findChild<QLabel *>("rssStatus");
        QTRY_COMPARE(list->count(), 130);
        QSignalSpy resets(list->model(), &QAbstractItemModel::modelReset);
        list->selectAll();
        mark->trigger();
        mark->trigger();
        QTRY_COMPARE(server.writes.size(), 1);
        mark->trigger(); // Repeat while the first command is awaiting its response.
        server.releaseWrite();
        QTRY_COMPARE_WITH_TIMEOUT(server.writes.size(), 130, 15000);
        QTRY_VERIFY(status->text().contains("confirmed by"));
        QCOMPARE(server.itemReads, 4); // Initial snapshot plus three batches, not 130 readbacks.
        QCOMPARE(resets.size(), 3);
        QCOMPARE(server.maxActiveWrites, 1);
        const QSet<QPair<QString, QString>> unique(server.writes.cbegin(), server.writes.cend());
        QCOMPARE(unique.size(), 130); // Equal IDs in different feeds remain distinct.
        for (int i = 0; i < list->count(); ++i)
            QVERIFY(!list->item(i)->font().bold());
    }

    void everyArticleInTheBatchMustBeConfirmed()
    {
        BatchServer server;
        server.setArticles(4);
        server.ignoredArticle = {u"B"_s, u"0"_s};
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        auto *status = widget.findChild<QLabel *>("rssStatus");
        auto *reload = widget.findChild<QPushButton *>("rssReload");
        QTRY_COMPARE(list->count(), 4);
        list->selectAll();
        mark->trigger();
        QTRY_VERIFY(status->text().contains("did not confirm"));
        QCOMPARE(server.writes.size(), 4);
        QCOMPARE(server.itemReads, 2);
        QVERIFY(!mark->isEnabled());
        server.ignoredArticle = {};
        reload->click();
        QTRY_VERIFY(mark->isEnabled());
        QCOMPARE(server.writes.size(), 4); // Reload never replays the unconfirmed batch.
        mark->trigger();
        QTRY_VERIFY(status->text().contains("confirmed by"));
        QCOMPARE(server.writes.size(), 5);
        QCOMPARE(server.writes.last(), (QPair<QString, QString>{u"B"_s, u"0"_s}));
    }

    void writeFailureStopsTheRemainingBatchWithoutReplay()
    {
        BatchServer server;
        server.setArticles(75);
        server.failWriteNumber = 3;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        auto *status = widget.findChild<QLabel *>("rssStatus");
        auto *reload = widget.findChild<QPushButton *>("rssReload");
        QTRY_COMPARE(list->count(), 75);
        list->selectAll();
        mark->trigger();
        QTRY_VERIFY(status->text().contains("was not retried"));
        QCOMPARE(server.writes.size(), 3);
        QVERIFY(!mark->isEnabled());
        reload->click();
        QTRY_VERIFY(mark->isEnabled());
        QCOMPARE(server.writes.size(), 3);
        QCOMPARE(server.itemReads, 2);
    }

    void failedReadbackStopsTheNextBatchWithoutReplay()
    {
        BatchServer server;
        server.setArticles(75);
        server.failReadback = true;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        auto *status = widget.findChild<QLabel *>("rssStatus");
        auto *reload = widget.findChild<QPushButton *>("rssReload");
        QTRY_COMPARE(list->count(), 75);
        list->selectAll();
        mark->trigger();
        QTRY_VERIFY(status->text().contains("Unable to read RSS data"));
        QCOMPARE(server.writes.size(), 64);
        QVERIFY(!mark->isEnabled());
        server.failReadback = false;
        reload->click();
        QTRY_VERIFY(mark->isEnabled());
        QCOMPARE(server.writes.size(), 64);
        QCOMPARE(server.itemReads, 3);
    }

    void switchingServersDiscardsQueuedAndUnconfirmedArticles()
    {
        BatchServer first;
        first.setArticles(75);
        first.holdWriteNumber = 2;
        BatchServer second;
        second.setArticles(1);
        Connection connection;
        connection.connectToServer(first.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::RSSWidget widget(&connection);
        widget.show();
        auto *list = widget.findChild<QListWidget *>("articleListWidget");
        auto *mark = widget.findChild<QAction *>("rssMarkArticlesRead");
        auto *status = widget.findChild<QLabel *>("rssStatus");
        QTRY_COMPARE(list->count(), 75);
        list->selectAll();
        mark->trigger();
        QTRY_COMPARE(first.writes.size(), 2);
        connection.connectToServer(second.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QTRY_COMPARE(list->count(), 1);
        first.releaseWrite();
        QCOMPARE(first.writes.size(), 2);
        QCOMPARE(second.writes.size(), 0);
        mark->trigger(); // The same feed/ID in a new session must not remain deduplicated.
        QTRY_VERIFY(status->text().contains("confirmed by"));
        QCOMPARE(second.writes.size(), 1);
        QVERIFY(!list->item(0)->font().bold());
    }
};

QTEST_MAIN(RSSBatchChecks)
#include "rss_batch_checks.moc"
