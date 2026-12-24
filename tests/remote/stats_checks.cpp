// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>

#include <QAction>
#include <QGroupBox>
#include <QMenu>
#include <QPointer>
#include <QSpinBox>
#include <QSignalSpy>
#include <QTimer>
#include <QJsonDocument>
#include <QHostAddress>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkProxy>
#include <QSettings>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QMenuBar>
#include <QUrl>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "remote/connection.h"
#include "remote/localization.h"
#include "remote/mainwindow.h"
#include "remote/statsdialog.h"
#include "remote/speedlimitdialog.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;

namespace
{
    class Server final : public QTcpServer
    {
    public:
        QJsonObject statistics {
            {u"alltime_dl"_s, 1024},
            {u"alltime_ul"_s, 2048},
            {u"total_wasted_session"_s, 3},
            {u"total_buffers_size"_s, 4096},
            {u"total_queued_size"_s, 8192},
            {u"total_peer_connections"_s, 7},
            {u"queued_io_jobs"_s, 8},
            {u"queued_tracker_announces"_s, 9},
            {u"average_time_queue"_s, 1234},
            {u"request_latency"_s, 5678},
            {u"read_cache_hits"_s, u"12.50"_s},
            {u"write_cache_overload"_s, 25.0},
            {u"read_cache_overload"_s, 0.0},
            {u"global_ratio"_s, u"-"_s}
        };
        int responseID = 0;
        bool failSync = false;
        bool deferSync = false;
        bool requireLogin = false;
        bool authenticated = false;
        QList<QPointer<QTcpSocket>> pendingSync;
        QStringList requests;
        QJsonObject preferences {{u"up_limit"_s, 3072}, {u"dl_limit"_s, 5120},
            {u"alt_up_limit"_s, 7168}, {u"alt_dl_limit"_s, 9216}};

        QByteArray synchronization()
        {
            return QJsonDocument(QJsonObject {{u"rid"_s, ++responseID}, {u"full_update"_s, true},
                {u"torrents"_s, QJsonObject()}, {u"server_state"_s, statistics}}).toJson(QJsonDocument::Compact);
        }

        void finishSynchronization()
        {
            deferSync = false;
            for (const auto &socket : std::as_const(pendingSync))
            {
                if (!socket)
                    continue;
                const QByteArray body = synchronization();
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            }
            pendingSync.clear();
        }

        Server()
        {
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (auto *socket = nextPendingConnection())
                {
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, this, [this, socket, input = QByteArray {}]() mutable
                    {
                        input += socket->readAll();
                        const qsizetype headerEnd = input.indexOf("\r\n\r\n");
                        if ((headerEnd < 0) || socket->property("handled").toBool())
                            return;
                        socket->setProperty("handled", true);
                        const QByteArray requestLine = input.first(input.indexOf("\r\n"));
                        const QUrl url = QUrl::fromEncoded(requestLine.split(' ').value(1));
                        requests.append(url.path());
                        QByteArray body;
                        if (url.path().endsWith(u"/auth/login"_s))
                        {
                            authenticated = true;
                            body = "Ok.";
                        }
                        else if (url.path().endsWith(u"/app/preferences"_s))
                            body = QJsonDocument(preferences).toJson(QJsonDocument::Compact);
                        else if (url.path().endsWith(u"/app/version"_s))
                            body = "v5.3.1";
                        else if (url.path().endsWith(u"/app/webapiVersion"_s))
                            body = "2.16.2";
                        else if (url.path().endsWith(u"/sync/maindata"_s))
                        {
                            if (deferSync)
                            {
                                pendingSync.append(socket);
                                return;
                            }
                            body = synchronization();
                        }
                        else
                            body = "{}";
                        const QByteArray status = (requireLogin && !authenticated)
                            ? QByteArray("401 Unauthorized")
                            : (failSync && url.path().endsWith(u"/sync/maindata"_s))
                                ? QByteArray("500 Internal Server Error") : QByteArray("200 OK");
                        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                        socket->disconnectFromHost();
                    });
                }
            });
        }

        Remote::ConnectionOptions options() const
        {
            return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())),
                .autoReconnect = false, .pollIntervalMs = 60000};
        }
    };

    QAction *statisticsAction(Remote::MainWindow &window)
    {
        for (auto *action : window.findChildren<QAction *>())
            if (action->text().remove(u'&') == u"Statistics"_s)
                return action;
        return nullptr;
    }

    QString metric(const Remote::StatsDialog &dialog, const QString &name)
    {
        for (const auto *value : dialog.findChildren<QLabel *>())
            if (value->isVisible() && value->accessibleName() == name)
                return value->text();
        return {};
    }

    int captionCount(const Remote::StatsDialog &dialog, const QString &text)
    {
        int count = 0;
        for (const auto *value : dialog.findChildren<QLabel *>())
            if (value->isVisible() && value->text() == text)
                ++count;
        return count;
    }

    QLabel *label(Remote::StatsDialog &dialog, const QString &objectName)
    {
        return dialog.findChild<QLabel *>(objectName);
    }
}

class StatsChecks final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        Remote::setNumberDateFormatMode(u"system"_s);
    }

    void statisticsShortcutShowsRemoteMetricsAndSeparateTraffic()
    {
        Remote::setNumberDateInterfaceLanguage(u"en");
        Remote::setNumberDateFormatMode(u"interface");
        const auto restoreLocale = qScopeGuard([] { Remote::setNumberDateFormatMode(u"system"); });
        Server server;
        server.statistics.insert(u"last_external_address_v4"_s, u"203.0.113.24"_s);
        server.statistics.insert(u"last_external_address_v6"_s, u"2001:db8:1234:5678:abcd:ef01:2345:6789"_s);
        server.statistics.insert(u"free_space_on_disk"_s, 1073741824);
        server.statistics.insert(u"dht_nodes"_s, 321);
        server.statistics.insert(u"dl_info_data"_s, 3072);
        server.statistics.insert(u"up_info_data"_s, 5120);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"ui.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer(server.options());
        QTRY_VERIFY(connection.dataReady());
        auto *action = statisticsAction(window);
        QVERIFY(action);
        QVERIFY(action->isEnabled());
        QCOMPARE(action->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_I));
        window.activateWindow();
        window.setFocus();
        QTRY_VERIFY(window.isActiveWindow());
        QTest::keyClick(&window, Qt::Key_I, Qt::ControlModifier);
        QTRY_VERIFY(window.findChild<Remote::StatsDialog *>());
        const auto *dialog = window.findChild<Remote::StatsDialog *>();
        QTRY_VERIFY(dialog->isVisible());
        QCOMPARE(metric(*dialog, u"External IP (IPv4)"_s), u"203.0.113.24"_s);
        QCOMPARE(metric(*dialog, u"External IP (IPv6)"_s), u"2001:db8:1234:5678:abcd:ef01:2345:6789"_s);
        QCOMPARE(metric(*dialog, u"Remote free disk space"_s), u"1.00 GiB"_s);
        QCOMPARE(metric(*dialog, u"DHT nodes"_s), u"321"_s);
        QCOMPARE(metric(*dialog, u"Session download"_s), u"3.00 KiB"_s);
        QCOMPARE(metric(*dialog, u"Session upload"_s), u"5.00 KiB"_s);
        QCOMPARE(captionCount(*dialog, u"1.00 KiB"_s), 1); // alltime_dl, not session download
        QCOMPARE(captionCount(*dialog, u"2.00 KiB"_s), 1); // alltime_ul, not session upload
        for (const auto &name : {u"External IP (IPv4)"_s, u"External IP (IPv6)"_s,
                 u"Remote free disk space"_s, u"DHT nodes"_s, u"Session download"_s, u"Session upload"_s})
            QCOMPARE(captionCount(*dialog, name + u':'), 1);
        QCOMPARE(server.responseID, 1); // opening statistics does not request another snapshot
    }

    void unavailableRemoteMetricsAndLostReadinessThroughMenu()
    {
        Server server;
        server.statistics = {{u"last_external_address_v4"_s, u"0.0.0.0"_s},
            {u"last_external_address_v6"_s, u"::"_s}, {u"free_space_on_disk"_s, -1},
            {u"dht_nodes"_s, QJsonValue::Null}, {u"dl_info_data"_s, 1.5},
            {u"up_info_data"_s, u"unknown"_s}};
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"ui.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *action = statisticsAction(window);
        QVERIFY(action);
        QVERIFY(!action->isEnabled());
        connection.connectToServer(server.options());
        QTRY_VERIFY(connection.dataReady());
        action->trigger();
        auto *dialog = window.findChild<Remote::StatsDialog *>();
        QVERIFY(dialog && dialog->isVisible());
        const QStringList metrics {u"External IP (IPv4)"_s, u"External IP (IPv6)"_s,
            u"Remote free disk space"_s, u"DHT nodes"_s, u"Session download"_s, u"Session upload"_s};
        for (const auto &name : metrics)
            QCOMPARE(metric(*dialog, name), u"Not reported"_s);

        QSignalSpy synchronized(&connection, &Connection::synchronized);
        server.statistics = {};
        connection.refresh();
        QTRY_COMPARE(synchronized.count(), 1);
        QCOMPARE(server.responseID, 2);
        for (const auto &name : metrics)
            QTRY_COMPARE(metric(*dialog, name), u"Not reported"_s);

        // A reported zero is valid, unlike an absent or invalid counter.
        server.statistics = {{u"last_external_address_v4"_s, u"203.0.113.9"_s},
            {u"last_external_address_v6"_s, u"2001:db8::9"_s}, {u"free_space_on_disk"_s, 0},
            {u"dht_nodes"_s, 0}, {u"dl_info_data"_s, 0}, {u"up_info_data"_s, 0}};
        connection.refresh();
        QTRY_COMPARE(metric(*dialog, u"External IP (IPv4)"_s), u"203.0.113.9"_s);
        for (const auto &name : metrics)
            QVERIFY(metric(*dialog, name) != u"Not reported"_s);

        // Failure preserves the connection's task snapshot, but must not present
        // those remote statistics as current or reopen remote menu actions.
        server.failSync = true;
        connection.refresh();
        QTRY_VERIFY(!connection.dataReady());
        QVERIFY(!action->isEnabled());
        for (const auto &name : metrics)
            QTRY_COMPARE(metric(*dialog, name), u"Not reported"_s);
        QVERIFY(captionCount(*dialog, u"203.0.113.9"_s) == 0);
    }

    void longStatisticsRemainReadable_data()
    {
        QTest::addColumn<bool>("chinese");
        QTest::newRow("english") << false;
        QTest::newRow("chinese") << true;
    }

    void longStatisticsRemainReadable()
    {
        QFETCH(bool, chinese);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(chinese ? Remote::Localization::Language::SimplifiedChinese
                                            : Remote::Localization::Language::English));
        Remote::setNumberDateInterfaceLanguage(u"en");
        Remote::setNumberDateFormatMode(u"interface");
        const auto restoreLocale = qScopeGuard([] { Remote::setNumberDateFormatMode(u"system"); });
        Server server;
        const QString address = u"2001:db8:1234:5678:abcd:ef01:2345:6789"_s;
        server.statistics.insert(u"last_external_address_v6"_s, address);
        server.statistics.insert(u"free_space_on_disk"_s, qint64(9007199254740991));
        server.statistics.insert(u"dl_info_data"_s, qint64(9007199254740990));
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"ui.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer(server.options());
        QTRY_VERIFY(connection.dataReady());
        window.activateWindow();
        window.setFocus();
        QTRY_VERIFY(window.isActiveWindow());
        QTest::keyClick(&window, Qt::Key_I, Qt::ControlModifier);
        QTRY_VERIFY(window.findChild<Remote::StatsDialog *>());
        const auto *dialog = window.findChild<Remote::StatsDialog *>();
        QTRY_VERIFY(dialog->isVisible());
        const QString ipName = chinese ? u"外部 IP（IPv6）"_s : u"External IP (IPv6)"_s;
        const QString spaceName = chinese ? u"远程可用磁盘空间"_s : u"Remote free disk space"_s;
        const QString downloadName = chinese ? u"会话下载量"_s : u"Session download"_s;
        QCOMPARE(metric(*dialog, ipName), address);
        QCOMPARE(metric(*dialog, spaceName), u"8.00 PiB"_s);
        QCOMPARE(metric(*dialog, downloadName), u"8.00 PiB"_s);
        const QRect available = dialog->screen()->availableGeometry();
        qInfo("Statistics platform=%s DPR=%.2f", qPrintable(QGuiApplication::platformName()), dialog->devicePixelRatioF());
        QTRY_VERIFY(available.contains(dialog->frameGeometry()));
        auto *scroll = dialog->findChild<QScrollArea *>();
        QVERIFY(scroll);
        QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        for (auto *value : dialog->findChildren<QLabel *>())
        {
            if (value->accessibleName() != ipName && value->accessibleName() != spaceName
                && value->accessibleName() != downloadName)
                continue;
            scroll->ensureWidgetVisible(value);
            QTRY_VERIFY(!value->visibleRegion().isEmpty());
            QVERIFY(value->wordWrap());
            QVERIFY(value->height() >= value->fontMetrics().height());
        }
    }

    void initialReadinessGatesStatisticsAndKeyboardSpeedLimits()
    {
        Remote::setNumberDateInterfaceLanguage(u"en");
        Remote::setNumberDateFormatMode(u"interface");
        const auto restoreLocale = qScopeGuard([] { Remote::setNumberDateFormatMode(u"system"); });
        Server server;
        server.deferSync = true;
        server.requireLogin = true;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"ui.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto options = server.options();
        options.username = u"user"_s;
        options.password = u"password"_s;
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QTRY_VERIFY(!server.pendingSync.isEmpty());
        QVERIFY(!connection.dataReady());
        auto *statistics = statisticsAction(window);
        QVERIFY(statistics && !statistics->isEnabled());
        QAction *limits = nullptr;
        QMenu *limitsMenu = nullptr;
        for (auto *menu : window.findChildren<QMenu *>())
            for (auto *action : menu->actions())
                if (action->text().remove(u'&') == u"Set Global Speed Limits..."_s)
                {
                    limits = action;
                    limitsMenu = menu;
                }
        QVERIFY(limits && limitsMenu);
        QVERIFY(!limits->isEnabled());
        window.activateWindow();
        window.setFocus();
        QTRY_VERIFY(window.isActiveWindow());
        QTest::keyClick(&window, Qt::Key_I, Qt::ControlModifier);
        QVERIFY(!window.findChild<Remote::StatsDialog *>());
        QVERIFY(!window.findChild<Remote::SpeedLimitDialog *>());
        server.finishSynchronization();
        QTRY_VERIFY(connection.dataReady());
        QTRY_VERIFY(statistics->isEnabled());
        QTRY_VERIFY(limits->isEnabled());

        // Enter on the existing menu item opens the real modal dialog. Inspect
        // its displayed values asynchronously, then Escape closes without a write.
        QList<int> regular, alternative;
        bool inspected = false;
        bool unitsCorrect = true;
        QTimer inspect;
        connect(&inspect, &QTimer::timeout, &window, [&]
        {
            auto *dialog = window.findChild<Remote::SpeedLimitDialog *>();
            if (!dialog || !dialog->isVisible() || dialog->windowTitle() != u"Global Speed Limits"_s)
                return;
            for (auto *group : dialog->findChildren<QGroupBox *>())
                for (auto *spin : group->findChildren<QSpinBox *>())
                {
                    unitsCorrect = unitsCorrect && (spin->suffix() == u" KiB/s"_s);
                    if (group->title() == u"Speed limits"_s)
                        regular.append(spin->value());
                    else if (group->title() == u"Alternative speed limits"_s)
                        alternative.append(spin->value());
                }
            inspected = true;
            inspect.stop();
            QTest::keyClick(dialog, Qt::Key_Escape);
        });
        QTimer deadline;
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, &window, [&]
        {
            if (auto *dialog = window.findChild<Remote::SpeedLimitDialog *>())
                dialog->reject();
            limitsMenu->close();
        });
        inspect.start(10);
        deadline.start(5000);
        limitsMenu->popup(window.menuBar()->mapToGlobal(window.menuBar()->rect().bottomLeft()));
        QTRY_VERIFY(limitsMenu->isVisible());
        for (int i = 0; i <= limitsMenu->actions().size() && limitsMenu->activeAction() != limits; ++i)
            QTest::keyClick(limitsMenu, Qt::Key_Down);
        QCOMPARE(limitsMenu->activeAction(), limits);
        QTest::keyClick(limitsMenu, Qt::Key_Return);
        QTRY_VERIFY(inspected);
        std::sort(regular.begin(), regular.end());
        std::sort(alternative.begin(), alternative.end());
        QVERIFY(unitsCorrect);
        QCOMPARE(regular, QList<int>({3, 5}));
        QCOMPARE(alternative, QList<int>({7, 9}));
        QVERIFY(!window.findChild<Remote::SpeedLimitDialog *>());
        QCOMPARE(server.responseID, 1);
        QVERIFY(!server.requests.contains(u"/api/v2/app/setPreferences"_s));
    }

    void displaysMicrosecondsAndRefreshes()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);

        Remote::StatsDialog dialog(&connection);
        dialog.show();
        auto *jobsTime = label(dialog, u"labelJobsTime"_s);
        auto *requestLatency = label(dialog, u"labelRequestLatency"_s);
        auto *cacheHits = label(dialog, u"labelCacheHits"_s);
        auto *globalRatio = label(dialog, u"labelGlobalRatio"_s);
        auto *alltimeDownload = label(dialog, u"labelAlltimeDL"_s);
        auto *status = label(dialog, u"remoteStatsStatus"_s);
        QVERIFY(jobsTime && requestLatency && cacheHits && globalRatio && alltimeDownload && status);

        const auto microseconds = [](const qint64 value)
        {
            return Remote::numberDateLocale().toString(value) + u" μs"_s;
        };
        QTRY_COMPARE(jobsTime->text(), microseconds(1234));
        QTRY_COMPARE(requestLatency->text(), microseconds(5678));
        QVERIFY(!jobsTime->text().contains(u"ms"_s));
        QVERIFY(!requestLatency->text().contains(u"ms"_s));
        QTRY_COMPARE(cacheHits->text(), Remote::numberDateLocale().toString(12.50, 'f', 2) + u'%');
        QCOMPARE(globalRatio->text(), u"-"_s);
        QVERIFY(alltimeDownload->text() != u"Not reported"_s);
        QVERIFY(status->text().contains(u"Statistics reported"_s));

        server.statistics.insert(u"average_time_queue"_s, 77);
        server.statistics.insert(u"request_latency"_s, 88);
        server.statistics.insert(u"global_ratio"_s, 1.25);
        connection.refresh();
        QTRY_COMPARE(jobsTime->text(), microseconds(77));
        QTRY_COMPARE(requestLatency->text(), microseconds(88));
        QTRY_COMPARE(globalRatio->text(), Remote::numberDateLocale().toString(1.25, 'f', 2));
    }

    void invalidAndMissingValuesAreNotReported()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::StatsDialog dialog(&connection);
        dialog.show();
        auto *jobsTime = label(dialog, u"labelJobsTime"_s);
        auto *requestLatency = label(dialog, u"labelRequestLatency"_s);
        auto *cacheHits = label(dialog, u"labelCacheHits"_s);
        auto *globalRatio = label(dialog, u"labelGlobalRatio"_s);
        auto *alltimeDownload = label(dialog, u"labelAlltimeDL"_s);
        auto *status = label(dialog, u"remoteStatsStatus"_s);
        QVERIFY(jobsTime && requestLatency && cacheHits && globalRatio && alltimeDownload && status);

        server.statistics = {
            {u"average_time_queue"_s, -1},
            {u"request_latency"_s, 1.5},
            {u"read_cache_hits"_s, u"nan"_s},
            {u"global_ratio"_s, u"invalid"_s}
        };
        connection.refresh();
        QTRY_COMPARE(jobsTime->text(), u"Not reported"_s);
        QTRY_COMPARE(requestLatency->text(), u"Not reported"_s);
        QTRY_COMPARE(cacheHits->text(), u"Not reported"_s);
        QTRY_COMPARE(globalRatio->text(), u"Not reported"_s);
        QTRY_COMPARE(alltimeDownload->text(), u"Not reported"_s);
        QVERIFY(status->text().contains(u"Statistics reported"_s));

        connection.disconnectFromServer();
        QTRY_VERIFY(status->text().contains(u"Disconnected"_s));
        QCOMPARE(jobsTime->text(), u"Not reported"_s);
        QCOMPARE(requestLatency->text(), u"Not reported"_s);
    }
};

QTEST_MAIN(StatsChecks)
#include "stats_checks.moc"
