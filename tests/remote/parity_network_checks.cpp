// SPDX-License-Identifier: GPL-3.0-or-later

#include <memory>

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonValue>
#include <QNetworkProxy>
#include <QTemporaryDir>
#include <QTest>

#include "downloadfixture.h"

using Remote::Connection;
using Remote::Operation;
using namespace Qt::Literals::StringLiterals;
using namespace RemoteTests::DownloadFixture;

class ParityNetworkChecks final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    }

    void streamedDownloadWritesBeforeCompletionAndCommitsExactBytes()
    {
        Mock mock;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath(u"payload.bin"_s);
        QVERIFY(seedFile(destination));
        const QByteArray expected = makePayload(payloadSize);
        mock.initial = expected.first(2 * MiB);
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy progress(&client, &Connection::fileDownloadProgress);
        QSignalSpy finished(&client, &Connection::fileDownloadFinished);
        QSignalSpy failed(&client, &Connection::resourceFailed);
        QSignalSpy binary(&client, &Connection::binaryResourceReceived);

        const quint64 id = client.downloadTorrentFile(torrentID, fileIndex, destination);
        QVERIFY(id != 0);
        QTRY_VERIFY(!mock.stream.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(sawProgress(progress, id, payloadSize), 17000);
        QTRY_VERIFY(mock.initialSent);
        QTRY_VERIFY(QFileInfo(destination + u".qbitra-part").size() > 0);
        const QByteArray staged = readFile(destination + u".qbitra-part");
        QVERIFY(!staged.isEmpty());
        QVERIFY(mock.initial.startsWith(staged));
        QCOMPARE(readFile(destination), original);
        QVERIFY(finished.isEmpty());
        QVERIFY(failed.isEmpty());

        constexpr qsizetype chunk = 256 * 1024;
        for (qsizetype offset = mock.initial.size(); offset < expected.size(); offset += chunk)
        {
            QVERIFY(!mock.stream.isNull());
            const auto bytes = QByteArrayView(expected).sliced(offset, (std::min)(chunk, expected.size() - offset));
            QCOMPARE(mock.stream->write(bytes.data(), bytes.size()), bytes.size());
            if (mock.stream->bytesToWrite() >= MiB)
                QTRY_VERIFY(!mock.stream.isNull() && (mock.stream->bytesToWrite() < MiB));
        }
        mock.stream->disconnectFromHost();

        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toULongLong(), id);
        QVERIFY(failed.isEmpty());
        QVERIFY(binary.isEmpty());
        QVERIFY(downloadRequestMatches(mock));
        const QByteArray actual = readFile(destination);
        QCOMPARE(actual.size(), payloadSize);
        QVERIFY(actual == expected);
        QCOMPARE(fileCount(temporary.path()), 1);
        const QByteArray digest = QCryptographicHash::hash(actual, QCryptographicHash::Sha256).toHex();
        qInfo("received=%lld progress_events=%lld SHA256=%s",
            static_cast<long long>(actual.size()),
            static_cast<long long>(progress.size()), digest.constData());
    }

    void cancellationPreservesExistingDestination()
    {
        Mock mock;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath(u"cancelled.bin"_s);
        QVERIFY(seedFile(destination));
        mock.initial = makePayload(2 * MiB);
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy progress(&client, &Connection::fileDownloadProgress);
        QSignalSpy finished(&client, &Connection::fileDownloadFinished);
        QSignalSpy failed(&client, &Connection::resourceFailed);
        const auto id = client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_VERIFY_WITH_TIMEOUT(!mock.stream.isNull() && sawProgress(progress, id, payloadSize), 17000);
        QTRY_VERIFY(mock.initialSent);
        client.cancelFileDownload(id);
        QTRY_VERIFY(mock.stream.isNull());
        QTRY_VERIFY(QFileInfo(destination + u".qbitra-part").size() > 0);
        QVERIFY(QFileInfo::exists(destination + u".qbitra-part.json"));
        QVERIFY(!QFileInfo::exists(destination + u".qbitra-part.lock"));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).toULongLong(), id);
        QCOMPARE(failed.first().at(1).value<Connection::Failure>(), Connection::Failure::Transport);
        QVERIFY(finished.isEmpty());
        QCOMPARE(readFile(destination), original);
        QCOMPARE(client.state(), Connection::State::Connected);
        QVERIFY(downloadRequestMatches(mock));
        qInfo("cancelled_after_progress_events=%lld preserved_destination=%lld partial_retained=1",
            static_cast<long long>(progress.size()), static_cast<long long>(original.size()));
    }

    void destroyingConnectionDuringDownloadPreservesExistingDestination()
    {
        Mock mock;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath(u"connection-closed.bin"_s);
        QVERIFY(seedFile(destination));
        mock.initial = makePayload(2 * MiB);
        QVERIFY(mock.listen(QHostAddress::LocalHost));

        auto client = std::make_unique<Connection>();
        client->connectToServer(mock.options());
        QTRY_COMPARE(client->state(), Connection::State::Connected);
        QSignalSpy finished(client.get(), &Connection::fileDownloadFinished);
        QSignalSpy failed(client.get(), &Connection::resourceFailed);
        QVERIFY(client->downloadTorrentFile(torrentID, fileIndex, destination) != 0);
        QTRY_VERIFY(!mock.stream.isNull());
        client.reset();

        QTRY_VERIFY(mock.stream.isNull());
        QVERIFY(finished.isEmpty());
        QVERIFY(failed.isEmpty());
        QCOMPARE(readFile(destination), original);
        QVERIFY(!QFileInfo::exists(destination + u".qbitra-part.lock"));
    }

    void http409PreservesExistingDestination()
    {
        Mock mock;
        mock.download = Mock::Download::Conflict;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath(u"conflict.bin"_s);
        QVERIFY(seedFile(destination));
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy finished(&client, &Connection::fileDownloadFinished);
        QSignalSpy failed(&client, &Connection::resourceFailed);
        const auto id = client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).toULongLong(), id);
        QCOMPARE(failed.first().at(1).value<Connection::Failure>(), Connection::Failure::HTTP);
        QVERIFY(failed.first().at(2).toString().contains(u"HTTP 409"_s));
        QVERIFY(finished.isEmpty());
        QCOMPARE(readFile(destination), original);
        QTRY_COMPARE(fileCount(temporary.path()), 1);
        QCOMPARE(client.state(), Connection::State::Connected);
        QVERIFY(downloadRequestMatches(mock));
        qInfo("HTTP 409 with 655360-byte body preserved existing destination and left no staging file");
    }

    void truncatedHttp200PreservesExistingDestination()
    {
        Mock mock;
        mock.download = Mock::Download::Truncated;
        mock.initial = makePayload(768 * 1024);
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString destination = temporary.filePath(u"truncated.bin"_s);
        QVERIFY(seedFile(destination));
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy finished(&client, &Connection::fileDownloadFinished);
        QSignalSpy failed(&client, &Connection::resourceFailed);
        const auto id = client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).toULongLong(), id);
        QCOMPARE(failed.first().at(1).value<Connection::Failure>(), Connection::Failure::Transport);
        QVERIFY(finished.isEmpty());
        QCOMPARE(readFile(destination), original);
        QTRY_VERIFY(QFileInfo(destination + u".qbitra-part").size() > 0);
        QVERIFY(QFileInfo::exists(destination + u".qbitra-part.json"));
        QVERIFY(!QFileInfo::exists(destination + u".qbitra-part.lock"));
        QVERIFY(downloadRequestMatches(mock));
        qInfo("truncated_200 sent=%lld advertised=%lld preserved_destination=%lld",
            static_cast<long long>(mock.initial.size()), static_cast<long long>(payloadSize),
            static_cast<long long>(original.size()));
    }

    void interruptedDownloadResumesAndRejectsCorruptPrefix()
    {
        Mock mock;
        mock.download = Mock::Download::Truncated;
        const QByteArray payload = makePayload(256 * 1024);
        mock.contentLength = payload.size();
        mock.initial = payload.first(64 * 1024);
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        const QString destination = temporary.filePath(u"resume.bin"_s);
        QVERIFY(seedFile(destination));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy failed(&client, &Connection::resourceFailed);
        QSignalSpy finished(&client, &Connection::fileDownloadFinished);
        client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(readFile(destination), original);
        QVERIFY(readFile(destination + u".qbitra-part") == mock.initial);
        // A different file must never consume the partial destination.
        client.downloadTorrentFile(torrentID, fileIndex + 1, destination);
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(mock.resourceRequests.size(), 1);
        mock.initial = payload;
        client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(readFile(destination), payload);
        QCOMPARE(fileCount(temporary.path()), 1);
        // A corrupt local prefix is rejected before replacing the destination.
        mock.initial = payload.first(64 * 1024);
        client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(failed.size(), 3);
        QFile partial(destination + u".qbitra-part");
        QVERIFY(partial.open(QIODevice::ReadWrite));
        QVERIFY(partial.write("corrupt") > 0);
        partial.close();
        mock.initial = payload;
        client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(failed.size(), 4);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(readFile(destination), payload);
        QVERIFY(!QFileInfo::exists(destination + u".qbitra-part"));
        client.downloadTorrentFile(torrentID, fileIndex, destination);
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(readFile(destination), payload);
    }

    void freeSpace200PlainNumericPreservesQint64()
    {
        Mock mock;
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy received(&client, &Connection::resourceReceived);
        QSignalSpy failed(&client, &Connection::resourceFailed);
        const auto id = client.readResource(Operation::FreeSpaceAtPath, {{u"path"_s, remotePath}});
        QTRY_COMPARE(received.size(), 1);
        QVERIFY(failed.isEmpty());
        const auto result = received.first();
        QCOMPARE(result.at(0).toULongLong(), id);
        const auto value = result.at(1).value<QJsonValue>();
        QVERIFY(value.isDouble());
        QCOMPARE(value.toInteger(-1), reportedFreeSpace);
        QCOMPARE(result.at(2).toInt(), 200);
        QCOMPARE(mock.resourceRequests.size(), 1);
        const auto &request = mock.resourceRequests.first();
        QCOMPARE(request.method, "GET");
        QCOMPARE(request.url.path(), u"/api/v2/app/getFreeSpaceAtPath"_s);
        QCOMPARE(QUrlQuery(request.url).queryItemValue(u"path"_s, QUrl::FullyDecoded), remotePath);
        QVERIFY(request.body.isEmpty());
        qInfo("HTTP 200 plain decimal decoded to exact qint64=%lld with Unicode and reserved characters in path",
            static_cast<long long>(value.toInteger(-1)));
    }

    void rssImportPostsOneMultipartJsonFile()
    {
        Mock mock;
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection client;
        client.connectToServer(mock.options());
        QTRY_COMPARE(client.state(), Connection::State::Connected);
        QSignalSpy finished(&client, &Connection::commandFinished);
        QSignalSpy failed(&client, &Connection::commandFailed);
        const auto id = client.importRSSRules(rssRules);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toULongLong(), id);
        QVERIFY(failed.isEmpty());
        QCOMPARE(mock.resourceRequests.size(), 1);
        const auto &request = mock.resourceRequests.first();
        QCOMPARE(request.method, "POST");
        QCOMPARE(request.url.path(), u"/api/v2/rss/importRules"_s);
        const auto type = request.headers.value("content-type");
        QVERIFY(type.startsWith("multipart/form-data;"));
        const qsizetype boundaryIndex = type.indexOf("boundary=");
        QVERIFY(boundaryIndex >= 0);
        QByteArray boundary = type.sliced(boundaryIndex + 9).trimmed();
        if (boundary.startsWith('"') && boundary.endsWith('"'))
            boundary = boundary.sliced(1, boundary.size() - 2);
        QVERIFY(!boundary.isEmpty());
        const QByteArray delimiter = "--" + boundary;
        QVERIFY(request.body.startsWith(delimiter + "\r\n"));
        const qsizetype headersEnd = request.body.indexOf("\r\n\r\n");
        QVERIFY(headersEnd > 0);
        const QByteArray headers = request.body.first(headersEnd).toLower();
        QVERIFY(headers.contains("content-disposition: form-data; name=\"rules\"; filename=\"rules.json\""));
        QVERIFY(headers.contains("content-type: application/json"));
        QCOMPARE(request.body.sliced(headersEnd + 4), rssRules + "\r\n" + delimiter + "--\r\n");
        qInfo("POST multipart boundary, one rules.json application/json part, and %lld exact payload bytes",
            static_cast<long long>(rssRules.size()));
    }
};

QTEST_GUILESS_MAIN(ParityNetworkChecks)
#include "parity_network_checks.moc"
