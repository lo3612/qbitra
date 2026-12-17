// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <optional>

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include "addtorrentresult.h"
#include "apiprofile.h"
#include "syncstore.h"

class QHttpMultiPart;
class QNetworkReply;

namespace Remote
{
    struct ConnectionOptions
    {
        QUrl baseUrl;
        QString profileName;
        QString profileId;
        QString username;
        QString password;
        QString apiKey;
        int requestTimeoutMs = 10000;
        int retryDelayMs = 1000;
        // Automatic retries after the initial attempt; zero disables retries.
        int maxReconnectAttempts = 3;
        bool autoReconnect = true;
        // Zero follows the service's refresh_interval, or 1500 ms if absent.
        int pollIntervalMs = 0;
    };

    struct AddTorrentOptions
    {
        std::optional<bool> stopped;
        QString category;
        QStringList tags;
        std::optional<bool> automaticManagement;
        QString rename;
        QString downloader;
        QString contentLayout;
        QString stopCondition;
        QString downloadPath;
        std::optional<bool> useDownloadPath;
        bool sequentialDownload = false;
        bool firstLastPiecePriority = false;
        bool seedMode = false;
        std::optional<bool> rootFolder;
        bool addToTopOfQueue = false;
        bool forced = false;
        QList<int> filePriorities;
    };

    class Connection final : public QObject
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(Connection)

    public:
        enum class State
        {
            Disconnected,
            Connecting,
            Authenticating,
            Connected,
            Reconnecting,
            AuthenticationRequired,
            Failed
        };
        Q_ENUM(State)

        enum class Failure
        {
            Authentication,
            InvalidCredentials,
            SessionExpired,
            AccessDenied,
            Transport,
            HTTP,
            InvalidResponse,
            Unsupported,
            TLSCertificate
        };
        Q_ENUM(Failure)

        enum class AttemptKind { Initial, Retry, Switch };

        // Authentication failures recover through the existing credential flow.
        static bool isAuthenticationFailure(Failure failure);

        struct RuntimeState
        {
            QString targetProfileId;
            QString errorMessage;
            std::optional<bool> hasProfiles;
            QString profileLoadError;
            QString profileConfigurationError;
            AttemptKind attemptKind = AttemptKind::Initial;
            bool retriesExhausted = false;
            bool preparingProfile = false;
            bool dataReady = false;
            QDateTime lastSynchronized;
            // Shared failure classification for the summary and the panel; the
            // complete technical text stays in errorMessage.
            std::optional<Failure> lastFailure;
            // Writes that were sent without any definitive server reply. They
            // may or may not have executed; this memory fact survives recovery.
            int unconfirmedOperations = 0;
        };

        const RuntimeState &runtimeState() const;
        void updateProfileAvailability(std::optional<bool> hasProfiles, const QString &error = {},
            const QString &configurationError = {});
        // Forget a deleted next target without disturbing the current session or cache.
        void clearTargetProfile();

        explicit Connection(QObject *parent = nullptr);
        void connectToServer(ConnectionOptions options, AttemptKind kind = AttemptKind::Initial);
        void disconnectFromServer();
        State state() const;
        bool dataReady() const;
        // Shared presentation fact: a confirmed session is still awaiting data.
        bool synchronizingData() const;
        // Cache ownership includes profile, endpoint and authentication identity.
        bool canResumeSession(const ConnectionOptions &options) const;
        bool attemptingConnection() const;
        // A direct Qt slot can replace the session before other slots receive
        // the same notification. Ignore the rest of that old delivery.
        bool currentNotification() const;
        bool reserveProfile();
        void releaseProfile();
        // Publish a sanitized error for all shared runtime-state consumers.
        void setErrorMessage(const QString &message);
        // User confirmed the unconfirmed write results against the server state.
        void dismissUnconfirmedOperations();
        int reconnectAttempts() const;
        int maxReconnectAttempts() const;
        QString serverDisplayName() const;
        // Saved presentation metadata only; never apply endpoint or credentials
        // from an edited profile to the running session.
        void updateProfileDisplayName(const QString &id, const QString &name);
        // Profile identity of the usable session, never the retained target.
        QString connectedProfileId() const;
        QUrl serverUrl() const;
        const SyncStore *store() const;
        QString applicationVersion() const;
        QString apiVersion() const;
        const std::optional<APIProfile> &profile() const;
        int synchronizationIntervalMs() const;
        void refresh();
        // Caller supplies operation-specific form parameters. No write is retried.
        quint64 submit(Operation operation, const QMap<QString, QString> &parameters);
        quint64 addTorrents(const QStringList &urls, const QStringList &localFiles,
                            const QString &remoteSavePath = {}, const AddTorrentOptions &options = {});
        static std::optional<QString> normalizedPeerEndpoint(const QString &endpoint);
        quint64 addPeers(const QString &torrentID, const QStringList &endpoints);
        quint64 banPeers(const QStringList &endpoints);
        quint64 setTorrentCategory(const QStringList &ids, const QString &category);
        quint64 changeTorrentTags(const QStringList &ids, const QStringList &tags, bool add);
        quint64 createCategory(const QString &name, const std::optional<QString> &savePath = std::nullopt);
        bool canEditCategory(const QString &name) const;
        quint64 editCategory(const QString &name, const QString &savePath);
        quint64 removeCategories(const QStringList &names);
        quint64 createTags(const QStringList &tags);
        quint64 deleteTags(const QStringList &tags);
        quint64 readPreferences();
        quint64 readTorrentDetails(Operation operation, const QString &torrentID, int responseID = 0);
        // Extension pages share this authenticated transport, never a local engine.
        quint64 readResource(Operation operation, const QMap<QString, QString> &parameters = {});
        quint64 postResource(Operation operation, const QMap<QString, QString> &parameters = {});
        quint64 readBinaryResource(Operation operation, const QMap<QString, QString> &parameters = {});
        quint64 fetchTorrentMetadata(const QString &source, const QString &downloader = {});
        quint64 parseTorrentMetadata(const QString &localFile);
        quint64 importRSSRules(const QByteArray &data);
        quint64 downloadTorrentFile(const QString &torrentID, int fileIndex, const QString &localPath);
        void cancelFileDownload(quint64 requestID);

    signals:
        void runtimeStateChanged();
        void profileDisplayNameChanged(const QString &id, const QString &name);
        void stateChanged(Remote::Connection::State state);
        void dataReadyChanged(bool ready);
        void errorOccurred(Remote::Connection::Failure failure, const QString &message);
        // Sent before requesting the first sync of a handshake, not for steady-state polling.
        void initialSyncStarted();
        void synchronized();
        // Explicit disconnect or a different server; automatic and same-server reconnects retain history.
        void sessionReset();
        void commandFinished(quint64 requestID);
        void commandFailed(quint64 requestID, Remote::Connection::Failure failure, const QString &message);
        void peerAddFinished(quint64 requestID, int added, int failed);
        void torrentAddFinished(quint64 requestID, const Remote::AddTorrentResult &result);
        void torrentAddFailed(quint64 requestID, Remote::Connection::Failure failure, const QString &message);
        void preferencesReceived(quint64 requestID, const QJsonObject &preferences);
        void preferencesFailed(quint64 requestID, const QString &message);
        void torrentDetailsReceived(quint64 requestID, const QJsonValue &value);
        void torrentDetailsFailed(quint64 requestID, Remote::Connection::Failure failure, const QString &message);
        void resourceReceived(quint64 requestID, const QJsonValue &value, int httpStatus);
        void binaryResourceReceived(quint64 requestID, const QByteArray &data);
        void resourceFailed(quint64 requestID, Remote::Connection::Failure failure, const QString &message);
        void fileDownloadProgress(quint64 requestID, qint64 bytesReceived, qint64 bytesTotal);
        void fileDownloadFinished(quint64 requestID);

    private:
        struct Response
        {
            int status;
            QByteArray data;
            QString certificateError;
            int networkError = 0;
            QString networkErrorMessage;
            bool timedOut = false;
            bool sessionEstablished = false;

            Failure failure() const;
            QString failureMessage(const QString &fallback) const;
        };

        // False when a direct signal handler canceled or replaced this generation.
        bool setState(State state);
        bool setDataReady(bool ready);
        void cancelRequests();
        void beginHandshake();
        void readApplicationVersion();
        void authenticate();
        void readAPIVersion();
        void fail(Failure failure, const QString &message);
        void sendCommand(quint64 requestID, const QString &endpoint, const QMap<QString, QString> &parameters,
                         const QStringList &remainingLegacyHashes = {}, std::unique_ptr<QHttpMultiPart> multipart = {});
        using TorrentUploads = std::deque<std::unique_ptr<QHttpMultiPart>>;
        void sendTorrentAdd(quint64 requestID, const QString &endpoint, std::unique_ptr<QHttpMultiPart> multipart,
                            bool structured, bool legacyUpload, bool unreliableHTTP,
                            std::shared_ptr<TorrentUploads> remainingUploads = {});
        void sendLegacyURLAdd(quint64 requestID, const QString &endpoint, const QMap<QString, QString> &parameters);
        quint64 rejectResource(const QString &message);
        quint64 dispatchResource(Operation operation, const QMap<QString, QString> &parameters,
                                 bool post, bool binary, std::unique_ptr<QHttpMultiPart> multipart = {});
        void receiveResource(quint64 requestID, const Response &response, bool binary, bool allowEmpty, Operation operation);
        quint64 changeGlobalTags(const QStringList &tags, bool create);
        QNetworkReply *request(const QString &endpoint, bool post, const QMap<QString, QString> &parameters,
                               std::function<void(Response)> callback, std::unique_ptr<QHttpMultiPart> multipart = {},
                               std::function<bool(QNetworkReply *)> stream = {}, quint64 writeRequestID = 0);
        QString path(const QString &v2, const QString &legacy) const;

        RuntimeState m_runtime;
        ConnectionOptions m_options;
        SyncStore m_store;
        QTimer m_pollTimer;
        QTimer m_retryTimer;
        QSet<QNetworkReply *> m_replies;
        QHash<quint64, QNetworkReply *> m_fileDownloads;
        std::optional<APIProfile> m_profile;
        QString m_applicationVersion;
        QString m_apiVersion;
        State m_state = State::Disconnected;
        APIFamily m_family = APIFamily::V2;
        quint64 m_generation = 0;
        std::optional<quint64> m_notificationGeneration;
        quint64 m_nextCommandID = 0;
        int m_retryDelayMs = 1000;
        int m_reconnectAttempts = 0;
        bool m_authenticatedAttempt = false;
        bool m_syncInFlight = false;
        // Write commands with a request that has been dispatched but has no
        // definitive reply yet. They become unconfirmed when the attempt ends.
        QSet<quint64> m_inFlightWrites;
        // Destroy replies while their callbacks can still access the connection state.
        QNetworkAccessManager m_network;
    };
}
