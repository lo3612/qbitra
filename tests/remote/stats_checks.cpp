// SPDX-License-Identifier: GPL-3.0-or-later

#include <QJsonDocument>
#include <QHostAddress>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkProxy>
#include <QUrl>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "remote/connection.h"
#include "remote/localization.h"
#include "remote/statsdialog.h"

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
                        QByteArray body;
                        if (url.path().endsWith(u"/app/version"_s))
                            body = "v5.3.1";
                        else if (url.path().endsWith(u"/app/webapiVersion"_s))
                            body = "2.16.2";
                        else if (url.path().endsWith(u"/sync/maindata"_s))
                        {
                            ++responseID;
                            body = QJsonDocument(QJsonObject {
                                {u"rid"_s, responseID}, {u"full_update"_s, true},
                                {u"torrents"_s, QJsonObject()}, {u"server_state"_s, statistics}
                            }).toJson(QJsonDocument::Compact);
                        }
                        else
                            body = "{}";
                        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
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
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        Remote::setNumberDateFormatMode(u"system"_s);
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
