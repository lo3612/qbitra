// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <functional>
#include <utility>

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_MACOS
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace Remote
{
    class TorrentActivation final : public QObject
    {
    public:
        enum class ForwardResult { Primary, Accepted, Unavailable, Unconfirmed };

        TorrentActivation(const QString &settingsPath, std::function<void(QStringList)> enqueue)
            : m_serverName {QStringLiteral("Qbitra-open-v1-") + QString::fromLatin1(
                QCryptographicHash::hash(settingsPath.toUtf8(), QCryptographicHash::Sha256).toHex().left(24))}
            , m_enqueue {std::move(enqueue)}
            , m_lock {QFileInfo(settingsPath).absolutePath() + QStringLiteral("/torrent-activation.lock")}
        {
            QDir().mkpath(QFileInfo(settingsPath).absolutePath());
            m_lock.setStaleLockTime(0);
            m_server.setSocketOptions(QLocalServer::UserAccessOption);
            connect(&m_server, &QLocalServer::newConnection, this, &TorrentActivation::acceptConnections);
        }

        static QString normalizeSource(const QString &source)
        {
            if (source.startsWith(QLatin1StringView("magnet:"), Qt::CaseInsensitive))
                return source;
            const QString path = source.startsWith(QLatin1StringView("file:"), Qt::CaseInsensitive)
                ? QUrl(source).toLocalFile() : source;
            const QFileInfo file(path);
            if (path.endsWith(QLatin1StringView(".torrent"), Qt::CaseInsensitive) && file.isFile())
                return file.absoluteFilePath();
            return {};
        }

        ForwardResult routeStartupSources(const QStringList &sources)
        {
            const QByteArray message = QJsonDocument(QJsonArray::fromStringList(sources)).toJson(QJsonDocument::Compact) + '\n';
            if (message.size() > maxMessageSize)
                return ForwardResult::Unavailable;

            // The other process may hold the lock just before listening or
            // release it while we are connecting.
            QDeadlineTimer deadline(5000);
            while (!deadline.hasExpired())
            {
                if (listen())
                    return ForwardResult::Primary;
                QLocalSocket socket;
                socket.connectToServer(m_serverName);
                if ((socket.state() == QLocalSocket::ConnectedState) || socket.waitForConnected(150))
                {
#ifdef Q_OS_WIN
                    qint64 pid = 0;
                    if (m_lock.getLockInfo(&pid, nullptr, nullptr) && (pid > 0))
                        AllowSetForegroundWindow(static_cast<DWORD>(pid));
#endif
                    return send(socket, message);
                }
                QThread::msleep(40);
            }
            return ForwardResult::Unavailable;
        }

    private:
        static constexpr qsizetype maxMessageSize = 1024 * 1024;

        bool listen()
        {
            if (m_server.isListening())
                return true;
            if (!m_lock.tryLock())
                return false;
            // The lock ensures that only its owner can remove a stale socket.
            QLocalServer::removeServer(m_serverName);
            if (!m_server.listen(m_serverName))
            {
                m_lock.unlock();
                return false;
            }
            return true;
        }

        static bool sameUser(const QLocalSocket &socket)
        {
#ifdef Q_OS_MACOS
            // macOS does not enforce Unix socket file permissions.
            uid_t user = 0;
            gid_t group = 0;
            return (getpeereid(static_cast<int>(socket.socketDescriptor()), &user, &group) == 0)
                && (user == geteuid());
#else
            Q_UNUSED(socket);
            return true;
#endif
        }

        static ForwardResult send(QLocalSocket &socket, const QByteArray &message)
        {
            if (!sameUser(socket))
                return ForwardResult::Unconfirmed;
            QDeadlineTimer deadline(3000);
            if (socket.write(message) != message.size())
                return ForwardResult::Unconfirmed;
            while (socket.bytesToWrite() > 0)
            {
                if (!socket.waitForBytesWritten(static_cast<int>(deadline.remainingTime())))
                    return ForwardResult::Unconfirmed;
            }
            if ((socket.bytesAvailable() == 0) && !socket.waitForReadyRead(static_cast<int>(deadline.remainingTime())))
                return ForwardResult::Unconfirmed;
            return (socket.read(1) == "1") ? ForwardResult::Accepted : ForwardResult::Unconfirmed;
        }

        void acceptConnections()
        {
            while (auto *socket = m_server.nextPendingConnection())
            {
                if (!sameUser(*socket))
                {
                    socket->deleteLater();
                    continue;
                }
                socket->setReadBufferSize(maxMessageSize);
                connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                const auto readRequest = [this, socket]
                {
                    if (!socket->canReadLine())
                    {
                        if (socket->bytesAvailable() >= maxMessageSize)
                            socket->abort();
                        return;
                    }
                    QObject::disconnect(socket, nullptr, this, nullptr);
                    const auto request = QJsonDocument::fromJson(socket->readLine());
                    if (!request.isArray())
                    {
                        socket->abort();
                        return;
                    }
                    QStringList sources;
                    for (const auto &value : request.array())
                    {
                        const QString source = normalizeSource(value.toString());
                        if (source.isEmpty())
                        {
                            socket->abort();
                            return;
                        }
                        sources.append(source);
                    }
                    // An empty list brings the existing window forward.
                    // The sender closes the pipe after reading the acknowledgment.
                    socket->write("1", 1);
                    m_enqueue(std::move(sources));
                };
                connect(socket, &QLocalSocket::readyRead, this, readRequest);
                QTimer::singleShot(5000, socket, &QLocalSocket::abort);
                readRequest();
            }
        }

        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() == QEvent::FileOpen)
            {
                const auto *openEvent = static_cast<QFileOpenEvent *>(event);
                const QString source = normalizeSource(openEvent->file().isEmpty()
                    ? openEvent->url().toString(QUrl::FullyEncoded) : openEvent->file());
                if (!source.isEmpty())
                {
                    m_enqueue({source});
                    return true;
                }
            }
            return QObject::eventFilter(watched, event);
        }

        const QString m_serverName;
        std::function<void(QStringList)> m_enqueue;
        QLockFile m_lock;
        QLocalServer m_server;
    };
}
