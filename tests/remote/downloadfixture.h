// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include "remote/connection.h"

namespace RemoteTests::DownloadFixture
{
    using namespace Qt::Literals::StringLiterals;

    inline const QString torrentID(40, u'a');
    constexpr int fileIndex = 17;
    constexpr qsizetype MiB = 1024 * 1024;
    constexpr qsizetype payloadSize = 24 * MiB + 37;
    constexpr qint64 reportedFreeSpace = 9007199254740993LL;
    inline const QByteArray original = QByteArray::fromHex("004f726967696e616c2064657374696e6174696f6e00ff");
    inline const QString remotePath = u"/srv/下载/library + archive & files"_s;
    inline const QByteArray rssRules = QByteArray::fromHex(
        "7b22e58aa8e794bbe8a784e58899223a7b22656e61626c6564223a747275652c226d757374436f6e7461696e223a2245503031227d7d0a");

    inline QByteArray makePayload(const qsizetype size)
    {
        QByteArray data(size, Qt::Uninitialized);
        uint32_t state = 123456789;
        for (char &byte : data)
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            byte = static_cast<char>(state & 0xff);
        }
        return data;
    }

    inline QByteArray readFile(const QString &name)
    {
        QFile file(name);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    inline bool seedFile(const QString &name)
    {
        QFile file(name);
        return file.open(QIODevice::WriteOnly) && (file.write(original) == original.size()) && file.flush();
    }

    inline qsizetype fileCount(const QDir &dir)
    {
        return dir.entryList(QDir::Files | QDir::Hidden | QDir::System).size();
    }

    struct Request
    {
        QByteArray method;
        QUrl url;
        QHash<QByteArray, QByteArray> headers;
        QByteArray body;
    };

    class Mock final : public QTcpServer
    {
    public:
        enum class Download { Stream, Conflict, Truncated };

        Mock()
        {
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (auto *socket = nextPendingConnection())
                {
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, this, [this, socket, input = QByteArray(), done = false]() mutable
                    {
                        input += socket->readAll();
                        const qsizetype end = input.indexOf("\r\n\r\n");
                        if (done || (end < 0))
                            return;
                        const auto lines = input.first(end).split('\n');
                        const auto first = lines.first().trimmed().split(' ');
                        Request request {first.value(0), QUrl::fromEncoded(first.value(1)), {}, {}};
                        for (qsizetype i = 1; i < lines.size(); ++i)
                        {
                            const auto &line = lines.at(i);
                            const qsizetype delimiter = line.indexOf(':');
                            if (delimiter >= 0)
                                request.headers.insert(line.first(delimiter).toLower(), line.sliced(delimiter + 1).trimmed());
                        }
                        const qsizetype bodySize = request.headers.value("content-length").toLongLong();
                        if (input.size() < (end + 4 + bodySize))
                            return;
                        done = true;
                        request.body = input.sliced(end + 4, bodySize);
                        handle(socket, request);
                    });
                }
            });
        }

        Remote::ConnectionOptions options() const
        {
            return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())), .apiKey = u"local-mock-token"_s,
                .requestTimeoutMs = 25000, .autoReconnect = false, .pollIntervalMs = 60000};
        }

        QPointer<QTcpSocket> stream;
        Download download = Download::Stream;
        qint64 contentLength = payloadSize;
        QByteArray initial;
        QByteArray apiVersion = "2.16.2";
        bool initialSent = false;
        QList<Request> resourceRequests;

    private:
        static void sendHeaders(QTcpSocket *socket, const QByteArray &status, const QByteArray &type, const qint64 size)
        {
            socket->write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: "
                + QByteArray::number(size) + "\r\nConnection: close\r\n\r\n");
        }

        static void respond(QTcpSocket *socket, const QByteArray &status, const QByteArray &body,
            const QByteArray &type = "text/plain")
        {
            sendHeaders(socket, status, type, body.size());
            socket->write(body);
            socket->disconnectFromHost();
        }

        void handle(QTcpSocket *socket, const Request &request)
        {
            const QString path = request.url.path();
            if (request.headers.value("authorization") != "Bearer local-mock-token")
            {
                respond(socket, "401 Unauthorized", "Missing test authorization");
                return;
            }
            if (path == u"/api/v2/app/version")
                respond(socket, "200 OK", "v5.3.0");
            else if (path == u"/api/v2/app/webapiVersion")
                respond(socket, "200 OK", apiVersion);
            else if (path == u"/api/v2/sync/maindata")
                respond(socket, "200 OK", R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})", "application/json");
            else
            {
                resourceRequests.append(request);
                if (path == u"/api/v2/torrents/downloadFile")
                {
                    if (download == Download::Conflict)
                    {
                        respond(socket, "409 Conflict", QByteArray(640 * 1024, '!'));
                        return;
                    }
                    sendHeaders(socket, "200 OK", "application/octet-stream", contentLength);
                    if (download == Download::Stream)
                    {
                        auto *pacer = new QTimer(socket);
                        connect(pacer, &QTimer::timeout, socket, [this, socket, pacer, offset = qsizetype{0}]() mutable
                        {
                            const qsizetype amount = (std::min)(qsizetype{128 * 1024}, initial.size() - offset);
                            socket->write(initial.constData() + offset, amount);
                            offset += amount;
                            if (offset == initial.size())
                            {
                                initialSent = true;
                                pacer->stop();
                            }
                        });
                        pacer->start(100);
                    }
                    else
                        socket->write(initial);
                    if (download == Download::Truncated)
                        socket->disconnectFromHost();
                    else
                        stream = socket;
                }
                else if (path == u"/api/v2/app/getFreeSpaceAtPath")
                    respond(socket, "200 OK", QByteArray::number(reportedFreeSpace));
                else if (path == u"/api/v2/rss/importRules")
                    respond(socket, "200 OK", {});
                else
                    respond(socket, "404 Not Found", "Unexpected route");
            }
        }
    };

    inline bool downloadRequestMatches(const Mock &mock)
    {
        if (mock.resourceRequests.size() != 1)
            return false;
        const auto &request = mock.resourceRequests.first();
        const QUrlQuery query(request.url);
        return (request.method == "GET") && (request.url.path() == u"/api/v2/torrents/downloadFile")
            && (query.queryItemValue(u"hash"_s, QUrl::FullyDecoded) == torrentID)
            && (query.queryItemValue(u"file"_s, QUrl::FullyDecoded) == QString::number(fileIndex))
            && request.body.isEmpty();
    }

    inline bool sawProgress(const QSignalSpy &progress, const quint64 id, const qint64 total)
    {
        return std::any_of(progress.cbegin(), progress.cend(), [id, total](const QList<QVariant> &args)
        {
            return (args.at(0).toULongLong() == id) && (args.at(1).toLongLong() > 0)
                && (args.at(1).toLongLong() < total) && (args.at(2).toLongLong() == total);
        });
    }
}
