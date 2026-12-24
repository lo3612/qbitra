// SPDX-License-Identifier: GPL-3.0-or-later


#include <algorithm>
#include <utility>
#include <QComboBox>
#include <QDialog>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QProgressBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUrlQuery>
#include "remote/connection.h"
#include "remote/searchwidget.h"
#include "remote/addtorrentdialog.h"
#include "remote/tagselector.h"
#include <QDialogButtonBox>
#include <QLabel>
#include <QTextEdit>
#include <QSignalSpy>

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;
using Remote::SearchWidget;

namespace
{
    struct Request { QString path; QUrlQuery form; QByteArray body; };
    QByteArray json(const QJsonValue &value)
    {
        return (value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject())).toJson(QJsonDocument::Compact);
    }

    struct Server : QTcpServer
    {
        QList<Request> requests;
        bool running = false;
        bool deleted = false;
        bool started = false;
        bool installed = false;
        bool enabled = true;
        bool inactive = false;
        int resultCount = 102;
        bool added = false;
        bool holdPluginResponses = false;
        QList<QTcpSocket *> heldPluginSockets;

        Server()
        {
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (auto *socket = nextPendingConnection())
                {
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer = QByteArray {}]() mutable
                    {
                        buffer.append(socket->readAll());
                        const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
                        if (headerEnd < 0) return;
                        const auto headers = buffer.first(headerEnd).split('\n');
                        int contentLength = 0;
                        for (const QByteArray &header : headers)
                            if (header.toLower().startsWith("content-length:"))
                                contentLength = header.mid(15).trimmed().toInt();
                        if (buffer.size() < headerEnd + 4 + contentLength) return;
                        const auto first = headers.first().split(' ');
                        const QUrl url = QUrl::fromEncoded(first.at(1));
                        const QUrlQuery query = (first.first() == "POST")
                            ? QUrlQuery(QString::fromLatin1(buffer.mid(headerEnd + 4, contentLength))) : QUrlQuery(url);
                        const Request req {url.path(), query, buffer.mid(headerEnd + 4, contentLength)};
                        requests.append(req);
                        const QByteArray response = run(req);
                        if (holdPluginResponses && req.path.endsWith(u"/search/plugins"_s))
                        {
                            heldPluginSockets.append(socket);
                            return;
                        }
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                            + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                        socket->disconnectFromHost();
                    });
                }
            });
        }

        QUrl address() const { return QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())); }
        int hits(const QString &method) const
        {
            return static_cast<int>(std::count_if(requests.begin(), requests.end(), [&method](const Request &request)
            {
                return request.path.endsWith(u"/search/"_s + method);
            }));
        }
        Request last(const QString &method) const
        {
            for (auto it = requests.crbegin(); it != requests.crend(); ++it)
                if (it->path.endsWith(u"/search/"_s + method))
                    return *it;
            return {};
        }

        void releasePluginResponses()
        {
            holdPluginResponses = false;
            const QByteArray response = json(QJsonArray {
                QJsonObject {{u"name"_s, u"demo"_s}, {u"fullName"_s, u"Demo"_s}, {u"enabled"_s, enabled}, {u"version"_s, u"1.0"_s}},
                QJsonObject {{u"name"_s, u"other"_s}, {u"fullName"_s, u"Other"_s}, {u"enabled"_s, true}}});
            const auto sockets = std::exchange(heldPluginSockets, {});
            for (auto *socket : sockets)
            {
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                socket->disconnectFromHost();
            }
        }

        QByteArray run(const Request &req)
        {
            const QString name = req.path.section(u'/', -1);
            if (name == u"version") return "v5.3.0";
            if (name == u"webapiVersion") return "2.16.2";
            if (name == u"maindata") return added
                ? R"({"rid":1,"full_update":true,"torrents":{"0123456789012345678901234567890123456789":{"name":"Example"}},"server_state":{},"tags":["reviewed","demo"]})"
                : R"({"rid":1,"full_update":true,"torrents":{},"server_state":{},"tags":["reviewed","demo"]})";
            if (name == u"preferences") return "{}";
            if (name == u"fetchMetadata") return R"({"infohash_v1":"0123456789012345678901234567890123456789","info":{"name":"Example","length":700,"files":[{"path":"example.bin","length":700}]}})";
            if (name == u"add") { added = true; return R"({"success_count":1,"failure_count":0,"pending_count":0,"added_torrent_ids":["0123456789012345678901234567890123456789"]})"; }
            if (name == u"plugins")
            {
                QJsonArray plugins;
                if (!inactive)
                    plugins.append(QJsonObject {{u"name"_s, u"demo"_s}, {u"fullName"_s, u"Demo"_s},
                        {u"enabled"_s, enabled}, {u"version"_s, u"1.0"_s},
                        {u"supportedCategories"_s, QJsonArray {QJsonObject {{u"id"_s, u"movies"_s}, {u"name"_s, u"Movies"_s}}}}});
                if (installed)
                    plugins.append(QJsonObject {{u"name"_s, u"other"_s}, {u"fullName"_s, u"Other"_s}, {u"enabled"_s, true}});
                return json(plugins);
            }
            if (name == u"status")
            {
                QJsonArray jobs;
                if (!deleted && !inactive)
                    jobs.append(QJsonObject {{u"id"_s, 20}, {u"pattern"_s, u"Restored search"_s},
                        {u"status"_s, u"Stopped"_s}, {u"total"_s, resultCount}});
                if (started)
                    jobs.append(QJsonObject {{u"id"_s, 13}, {u"pattern"_s, u"New cats"_s},
                        {u"status"_s, running ? u"Running"_s : u"Stopped"_s}, {u"total"_s, 0}});
                return json(jobs);
            }
            if (name == u"results")
            {
                const bool newJob = req.form.queryItemValue(u"id"_s) == u"13";
                const int total = newJob ? 0 : resultCount;
                const int offset = req.form.queryItemValue(u"offset"_s).toInt();
                const int limit = req.form.queryItemValue(u"limit"_s).toInt();
                QJsonArray results;
                for (int i = offset; i < std::min(total, offset + limit); ++i)
                {
                    QJsonObject result {{u"fileName"_s, u"Result %1"_s.arg(i + 1)},
                        {u"fileUrl"_s, u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789&dn=Example"_s},
                        {u"fileSize"_s, 700}, {u"nbSeeders"_s, 12}, {u"nbLeechers"_s, 3},
                        {u"engineName"_s, u"demo"_s}, {u"pubDate"_s, 1789913904}};
                    if (i != 0)
                        result.insert(u"engineFullName"_s, u"Demo Full"_s);
                    results.append(result);
                }
                return json(QJsonObject {{u"status"_s, (newJob && running) ? u"Running"_s : u"Stopped"_s},
                    {u"total"_s, total}, {u"results"_s, results}});
            }
            if (name == u"start") { started = running = true; return R"({"id":13})"; }
            if (name == u"stop") running = false;
            if (name == u"delete") deleted = true;
            if (name == u"installPlugin") installed = true;
            if (name == u"enablePlugin") enabled = req.form.queryItemValue(u"enable"_s) == u"true";
            if (name == u"uninstallPlugin") inactive = true;
            return {};
        }
    };

    QPushButton *button(const SearchWidget &widget, const QString &text)
    {
        for (auto *item : widget.findChildren<QPushButton *>())
            if (item->text() == text)
                return item;
        return nullptr;
    }

    void connectTo(Connection &connection, const Server &server)
    {
        Remote::ConnectionOptions options;
        options.baseUrl = server.address();
        options.pollIntervalMs = 5000;
        options.autoReconnect = false;
        connection.connectToServer(options);
    }
}

class SearchChecks : public QObject
{
    Q_OBJECT
private slots:
    void historyResultsAndSession();
    void cancelTaggedSearchAdd();
    void plugins();
    void pluginWaitingFeedback();
};

void SearchChecks::historyResultsAndSession()
{
    Server first;
    Server second;
    second.inactive = true;
    QVERIFY(first.listen(QHostAddress::LocalHost));
    QVERIFY(second.listen(QHostAddress::LocalHost));
    Connection connection;
    SearchWidget widget(&connection);
    widget.show();
    auto *history = widget.findChild<QComboBox *>(u"remoteSearchHistory"_s);
    auto *table = widget.findChild<QTableWidget *>(u"remoteSearchResults"_s);
    connectTo(connection, first);
    QTRY_COMPARE(history->count(), 1);
    QCOMPARE(history->currentText(), u"Restored search"_s);
    QTRY_COMPARE(table->rowCount(), 100);
    QCOMPARE(table->item(0, 4)->text(), u"demo"_s);
    QCOMPARE(table->item(1, 4)->text(), u"Demo Full"_s);
    QCOMPARE(first.last(u"results"_s).form.queryItemValue(u"offset"_s), u"0"_s);
    QCOMPARE(first.last(u"results"_s).form.queryItemValue(u"limit"_s), u"100"_s);
    button(widget, u"Next page"_s)->click();
    QTRY_COMPARE(table->rowCount(), 2);
    QCOMPARE(table->item(0, 0)->text(), u"Result 101"_s);
    QCOMPARE(first.last(u"results"_s).form.queryItemValue(u"offset"_s), u"100"_s);
    table->selectRow(0);
    QCOMPARE(first.hits(u"downloadTorrent"_s), 0);
    button(widget, u"Add selected result on server"_s)->click();
    auto *add = widget.findChild<Remote::AddTorrentDialog *>();
    QVERIFY(add && add->isVisible());
    QCOMPARE(first.hits(u"downloadTorrent"_s), 0);
    auto *path = add->findChild<QLineEdit *>(u"remoteSavePath"_s);
    QVERIFY(path);
    path->setText(u"/srv/search-selection"_s);
    auto *tags = add->findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
    QVERIFY(tags);
    tags->setTags({u" reviewed "_s, u"demo"_s, u"reviewed"_s, u" "_s});
    QCOMPARE(tags->tags(), (QStringList {u"reviewed"_s, u"demo"_s}));
    auto *urls = add->findChild<QTextEdit *>(u"textUrls"_s);
    QVERIFY(urls && urls->isReadOnly());
    // Wait until the plugin metadata preview is complete, then submit.
    auto *ok = add->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    QTRY_VERIFY(ok->isEnabled());
    const QString capture = qEnvironmentVariable("QBITRA_FIX_CAPTURE_DIR");
    if (!capture.isEmpty()) add->grab().save(capture + u"/search-add.png");
    ok->click();
    QTRY_VERIFY(first.added);
    const auto addedRequest = std::find_if(first.requests.crbegin(), first.requests.crend(), [](const Request &req) { return req.path.endsWith(u"/torrents/add"); });
    QVERIFY(addedRequest != first.requests.crend());
    QVERIFY(addedRequest->body.contains("name=\"downloader\"\r\n\r\ndemo"));
    QVERIFY(addedRequest->body.contains("/srv/search-selection"));
    QCOMPARE(addedRequest->body.count("name=\"tags\"\r\n\r\n"), 1);
    QVERIFY(addedRequest->body.contains("name=\"tags\"\r\n\r\nreviewed,demo\r\n"));
    QVERIFY(std::none_of(first.requests.cbegin(), first.requests.cend(), [](const Request &req)
    {
        return req.path.endsWith(u"/torrents/createTags");
    }));
    connection.refresh();
    auto *locate = add->findChild<QPushButton *>(u"showAddedTorrents"_s);
    QTRY_VERIFY(locate->isVisible());
    QSignalSpy located(add, &Remote::AddTorrentDialog::locateRequested);
    locate->click();
    QCOMPARE(located.size(), 1);
    QCOMPARE(located.first().first().toStringList(), QStringList {u"0123456789012345678901234567890123456789"_s});
    add->reject();

    auto *pattern = widget.findChild<QLineEdit *>(u"remoteSearchPattern"_s);
    pattern->setText(u"  New cats  "_s);
    const QList<QComboBox *> filters = widget.findChildren<QComboBox *>();
    const auto category = std::find_if(filters.begin(), filters.end(),
        [](const QComboBox *item) { return item->findData(u"movies"_s) >= 0; });
    QVERIFY(category != filters.end());
    (*category)->setCurrentIndex((*category)->findData(u"movies"_s));
    button(widget, u"Search"_s)->click();
    QTRY_COMPARE(history->count(), 2);
    QCOMPARE(history->currentData().toInt(), 13);
    QCOMPARE(first.last(u"start"_s).form.queryItemValue(u"pattern"_s, QUrl::FullyDecoded), u"New cats"_s);
    QCOMPARE(first.last(u"start"_s).form.queryItemValue(u"category"_s), u"movies"_s);
    QCOMPARE(first.last(u"start"_s).form.queryItemValue(u"plugins"_s), u"enabled"_s);
    QTRY_VERIFY(button(widget, u"Stop search"_s)->isEnabled());
    const int beforePoll = first.hits(u"status"_s);
    QTRY_VERIFY(first.hits(u"status"_s) > beforePoll);
    button(widget, u"Stop search"_s)->click();
    QTRY_COMPARE(first.hits(u"stop"_s), 1);
    QTRY_VERIFY(!button(widget, u"Stop search"_s)->isEnabled());

    history->setCurrentIndex(history->findData(20));
    QTRY_COMPARE(table->rowCount(), 100);
    button(widget, u"Delete search"_s)->click();
    QTRY_COMPARE(history->count(), 1);
    QCOMPARE(first.last(u"delete"_s).form.queryItemValue(u"id"_s), u"20"_s);
    connectTo(connection, second);
    QCOMPARE(history->count(), 0);
    QCOMPARE(table->rowCount(), 0);
    QCOMPARE(pattern->text(), QString());
    QTRY_COMPARE(connection.state(), Connection::State::Connected);
    QTRY_COMPARE(second.hits(u"status"_s), 1);
    QCOMPARE(history->count(), 0);
}

void SearchChecks::cancelTaggedSearchAdd()
{
    Server server;
    server.resultCount = 1;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    Connection connection;
    SearchWidget widget(&connection);
    widget.show();
    connectTo(connection, server);
    auto *table = widget.findChild<QTableWidget *>(u"remoteSearchResults"_s);
    QVERIFY(table);
    QTRY_COMPARE(table->rowCount(), 1);
    table->selectRow(0);
    button(widget, u"Add selected result on server"_s)->click();
    auto *add = widget.findChild<Remote::AddTorrentDialog *>();
    QVERIFY(add && add->isVisible());
    auto *tags = add->findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
    QVERIFY(tags);
    tags->setTags({u"reviewed"_s, u"new-local"_s});
    auto *ok = add->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    QTRY_VERIFY(ok->isEnabled());
    add->reject();
    QTest::qWait(100);
    QVERIFY(!server.added);
    QCOMPARE(server.hits(u"downloadTorrent"_s), 0);
    QVERIFY(std::none_of(server.requests.cbegin(), server.requests.cend(), [](const Request &req)
    {
        return req.path.endsWith(u"/torrents/add") || req.path.endsWith(u"/torrents/createTags");
    }));
}

void SearchChecks::pluginWaitingFeedback()
{
    Server server;
    server.holdPluginResponses = true;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    Connection connection;
    SearchWidget widget(&connection);
    widget.show();
    connectTo(connection, server);
    auto *mainProgress = widget.findChild<QProgressBar *>(u"remoteSearchProgress"_s);
    QVERIFY(mainProgress);
    QTRY_VERIFY(mainProgress->isVisible());
    button(widget, u"Search plugins…"_s)->click();
    auto *progress = widget.findChild<QProgressBar *>(u"remoteSearchPluginProgress"_s);
    auto *feedback = widget.findChild<QLabel *>(u"remoteSearchPluginFeedback"_s);
    QVERIFY(progress && feedback);
    QTRY_VERIFY(progress->isVisible());
    QVERIFY(feedback->text().contains(u"plugin list"_s, Qt::CaseInsensitive));
    server.releasePluginResponses();
    QTRY_VERIFY(!progress->isVisible());
}

void SearchChecks::plugins()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    Connection connection;
    SearchWidget widget(&connection);
    widget.show();
    connectTo(connection, server);
    QTRY_VERIFY(button(widget, u"Search plugins…"_s)->isEnabled());
    button(widget, u"Search plugins…"_s)->click();
    auto *dialog = widget.findChild<QDialog *>();
    QVERIFY(dialog);
    auto *table = dialog->findChild<QTableWidget *>();
    auto *source = dialog->findChild<QLineEdit *>();
    QVERIFY(table);
    QVERIFY(source);
    QTRY_COMPARE(table->rowCount(), 1);
    table->selectRow(0);
    button(widget, u"Disable"_s)->click();
    QTRY_COMPARE(table->item(0, 2)->text(), u"Disabled"_s);
    QCOMPARE(server.last(u"enablePlugin"_s).form.queryItemValue(u"enable"_s), u"false"_s);
    button(widget, u"Enable"_s)->click();
    QTRY_COMPARE(table->item(0, 2)->text(), u"Enabled"_s);

    source->setText(u"https://example.test/demo.py"_s);
    button(widget, u"Install"_s)->click();
    QTRY_COMPARE(table->rowCount(), 2);
    QCOMPARE(server.last(u"installPlugin"_s).form.queryItemValue(u"sources"_s, QUrl::FullyDecoded), u"https://example.test/demo.py"_s);
    button(widget, u"Check for updates"_s)->click();
    QTRY_COMPARE(server.hits(u"updatePlugins"_s), 1);
    QTRY_VERIFY(button(widget, u"Uninstall"_s)->isEnabled());
    button(widget, u"Uninstall"_s)->click();
    QTRY_COMPARE(table->rowCount(), 1);
    QCOMPARE(server.last(u"uninstallPlugin"_s).form.queryItemValue(u"names"_s), u"demo"_s);
}

QTEST_MAIN(SearchChecks)
#include "search_checks.moc"
