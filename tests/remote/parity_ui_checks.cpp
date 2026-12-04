// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>
#include <QAction>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTreeView>
#include <QTreeWidget>
#include <QUrl>
#include "remote/mainwindow.h"
#include "remote/localization.h"
#include "remote/searchwidget.h"
#include "remote/rssrulesdialog.h"
#include "remote/statusbar.h"
#include "remote/torrentcreatordialog.h"

using namespace Qt::Literals::StringLiterals;

class Server : public QTcpServer
{
public:
    const QByteArray first = QByteArray(40, 'a');
    const QByteArray second = QByteArray(40, 'b');
    QByteArray toggled;
    bool deferPreferences = false;
    QList<QPointer<QTcpSocket>> pendingPreferences;

    bool respondPreferences(const qsizetype index, const QByteArray &reply)
    {
        auto *socket = pendingPreferences.value(index).data();
        if (!socket)
            return false;
        respond(socket, reply);
        return true;
    }

    Server()
    {
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (auto *socket = nextPendingConnection())
            {
                auto data = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, data]
                {
                    *data += socket->readAll();
                    const auto end = data->indexOf("\r\n\r\n");
                    if (end < 0) return;
                    int length = 0;
                    const auto headers = data->first(end).split('\n');
                    for (const auto &header : headers)
                        if (header.toLower().startsWith("content-length:")) length = header.sliced(15).trimmed().toInt();
                    if (data->size() < end + 4 + length) return;
                    const auto path = headers.first().split(' ').at(1).split('?').first();
                    QByteArray reply = "[]";
                    if (path.endsWith("/app/version")) reply = "v5.3.0";
                    if (path.endsWith("/app/webapiVersion")) reply = "2.16.2";
                    if (path.endsWith("/app/preferences"))
                    {
                        if (deferPreferences)
                        {
                            pendingPreferences.append(socket);
                            return;
                        }
                        reply = R"({"dht":true})";
                    }
                    if (path.endsWith("/sync/maindata")) reply = QByteArray(R"({"rid":1,"full_update":true,"torrents":{"%1":{"name":"Enabled","state":"downloading","seq_dl":true},"%2":{"name":"Disabled","state":"downloading","seq_dl":false}},"server_state":{}})").replace("%1", first).replace("%2", second);
                    if (path.endsWith("/torrents/toggleSequentialDownload"))
                    {
                        toggled = data->sliced(end + 4, length);
                        reply = {};
                    }
                    if (path.endsWith("/search/status")) reply = R"([{"id":4,"pattern":"existing","category":"all","plugins":["fixture"],"status":"Stopped","total":1}])";
                    if (path.endsWith("/search/plugins")) reply = R"([{"name":"fixture","fullName":"Fixture","enabled":true,"version":"1.0","supportedCategories":[{"id":"all","name":"All"}]}])";
                    if (path.endsWith("/search/results")) reply = R"({"results":[{"fileName":"Result","fileSize":100,"nbSeeders":3,"nbLeechers":1,"fileUrl":"magnet:?xt=urn:btih:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","descrLink":"https://example.invalid/","siteUrl":"https://example.invalid/","pluginName":"fixture"}],"status":"Stopped","total":1})";
                    if (path.endsWith("/rss/rules")) reply = R"({"Rule":{"enabled":true,"mustContain":"demo","affectedFeeds":[]}})";
                    if (path.endsWith("/torrentcreator/status")) reply = R"([{"taskID":"job-1","sourcePath":"/srv/sample","status":"Running","progress":45},{"taskID":"job-2","sourcePath":"/srv/other","status":"Finished"}])";
                    respond(socket, reply);
                });
            }
        });
    }

private:
    static void respond(QTcpSocket *socket, const QByteArray &reply)
    {
        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(reply.size()) + "\r\n\r\n" + reply);
        socket->disconnectFromHost();
    }
};

class ParityChecks : public QObject
{
    Q_OBJECT

private slots:
    void localePack()
    {
        Remote::Localization locale(*QCoreApplication::instance());
        QVERIFY(Remote::Localization::installedLanguageKeys().contains(u"fr_FR"_s));
        QVERIFY(locale.installSavedLanguage(u"fr_FR"));
        QCOMPARE(locale.effectiveLanguageKey(), u"fr_FR"_s);
        QCOMPARE(QCoreApplication::translate("ParityFixture", "Ready"), u"Prêt"_s);
        QVERIFY(locale.installSavedLanguage(u"system", QLocale(u"fr_FR"_s)));
        QCOMPARE(locale.effectiveLanguageKey(), u"fr_FR"_s);
        QVERIFY(locale.installSavedLanguage(u"en"));
        QCOMPARE(QCoreApplication::translate("ParityFixture", "Ready"), u"Ready"_s);
    }

    void statusBarTracksCurrentPreferenceSnapshots()
    {
        Server server;
        server.deferPreferences = true;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Remote::Connection connection;
        Remote::StatusBar statusBar(&connection);
        auto *dht = statusBar.findChild<QLabel *>(u"serverDHT"_s);
        QVERIFY(dht);
        QSignalSpy received(&connection, &Remote::Connection::preferencesReceived);
        const Remote::ConnectionOptions options {
            .baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())), .pollIntervalMs = 60000};
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        QTRY_COMPARE(server.pendingPreferences.size(), 1);
        QVERIFY(server.respondPreferences(0, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), 1);
        QVERIFY(dht->isHidden());

        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), 2);
        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), 3);
        QVERIFY(server.respondPreferences(2, R"({"dht":true})"));
        QTRY_COMPARE(received.size(), 2);
        QVERIFY(!dht->isHidden());
        QVERIFY(server.respondPreferences(1, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), 3);
        QVERIFY(!dht->isHidden());

        for (const QByteArray &invalid : {QByteArray("{}"), QByteArray(R"({"dht":"false"})")})
        {
            const qsizetype index = server.pendingPreferences.size();
            const qsizetype previousReplies = received.size();
            connection.readPreferences();
            QTRY_COMPARE(server.pendingPreferences.size(), index + 1);
            QVERIFY(server.respondPreferences(index, invalid));
            QTRY_COMPARE(received.size(), previousReplies + 1);
            QVERIFY(!dht->isHidden());
        }

        const qsizetype disabledRequest = server.pendingPreferences.size();
        const qsizetype repliesBeforeDisable = received.size();
        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), disabledRequest + 1);
        QVERIFY(server.respondPreferences(disabledRequest, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), repliesBeforeDisable + 1);
        QVERIFY(dht->isHidden());

        const qsizetype previousReplies = received.size();
        const qsizetype oldSessionRequest = server.pendingPreferences.size();
        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), oldSessionRequest + 1);
        connection.disconnectFromServer();
        QTRY_VERIFY(server.pendingPreferences.at(oldSessionRequest).isNull());
        QCOMPARE(received.size(), previousReplies);
        QVERIFY(!dht->isHidden());
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        QTRY_COMPARE(server.pendingPreferences.size(), oldSessionRequest + 2);
        QVERIFY(server.respondPreferences(oldSessionRequest + 1, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), previousReplies + 1);
        QVERIFY(dht->isHidden());
    }

    void desktopWorkflows()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Remote::Connection connection;
        Remote::MainWindow window(&connection);
        window.resize(1150, 820);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())), .pollIntervalMs = 200});
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        auto *view = window.taskView();
        QTRY_COMPARE(view->model()->rowCount(), 2);
        view->selectAll();
        bool actionSeen = false;
        QTimer::singleShot(100, &window, [&]
        {
            for (auto *menu : window.findChildren<QMenu *>())
            {
                if (!menu->isVisible()) continue;
                for (auto *action : menu->actions())
                {
                    if (action->text() == u"Sequential download")
                    {
                        actionSeen = action->isEnabled() && !action->isChecked();
                        action->trigger();
                        menu->close();
                        return;
                    }
                }
                menu->close();
            }
        });
        const auto index = view->model()->index(0, 0);
        emit view->customContextMenuRequested(view->visualRect(index).center());
        QVERIFY(actionSeen);
        QTRY_COMPARE(server.toggled, QByteArray("hashes=") + server.second);

        auto *search = window.findChild<QAction *>(u"actionRemoteSearchEngine"_s);
        QVERIFY(search && search->isEnabled());
        search->setChecked(true);
        QTRY_VERIFY(window.findChild<Remote::SearchWidget *>());

        Remote::RSSRulesDialog rules(&connection, &window);
        rules.show();
        auto *ruleList = rules.findChild<QListWidget *>(u"rssRulesList"_s);
        QVERIFY(ruleList);
        QTRY_COMPARE(ruleList->count(), 1);
        QCOMPARE(ruleList->item(0)->text(), u"Rule"_s);

        for (int opening = 0; opening < 2; ++opening)
        {
            Remote::TorrentCreatorDialog creator(&connection, &window);
            creator.show();
            auto *tasks = creator.findChild<QTreeWidget *>(u"remoteCreatorTasks"_s);
            QVERIFY(tasks);
            QTRY_COMPARE(tasks->topLevelItemCount(), 2);
            creator.close();
        }
    }
};

QTEST_MAIN(ParityChecks)
#include "parity_ui_checks.moc"
