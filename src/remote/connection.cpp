// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connection.h"

#include <QScopedValueRollback>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonParseError>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QSslError>
#include <QUrlQuery>

#include "connectionpreferences.h"
#include "queuepreferences.h"
#include "requestbuilder.h"
#include "resourceoperations.h"
#include "sensitiveinfo.h"
#include "sharingpreferences.h"
#include "serverpreferences.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool success(const int status)
    {
        return (status >= 200) && (status < 300);
    }

    bool isPermanentCertificateError(const QSslError &error)
    {
        switch (error.error())
        {
        case QSslError::UnableToGetIssuerCertificate:
        case QSslError::UnableToDecryptCertificateSignature:
        case QSslError::UnableToDecodeIssuerPublicKey:
        case QSslError::CertificateSignatureFailed:
        case QSslError::CertificateNotYetValid:
        case QSslError::CertificateExpired:
        case QSslError::InvalidNotBeforeField:
        case QSslError::InvalidNotAfterField:
        case QSslError::SelfSignedCertificate:
        case QSslError::SelfSignedCertificateInChain:
        case QSslError::UnableToGetLocalIssuerCertificate:
        case QSslError::UnableToVerifyFirstCertificate:
        case QSslError::CertificateRevoked:
        case QSslError::InvalidCaCertificate:
        case QSslError::PathLengthExceeded:
        case QSslError::InvalidPurpose:
        case QSslError::CertificateUntrusted:
        case QSslError::CertificateRejected:
        case QSslError::SubjectIssuerMismatch:
        case QSslError::AuthorityIssuerSerialNumberMismatch:
        case QSslError::NoPeerCertificate:
        case QSslError::HostNameMismatch:
        case QSslError::CertificateBlacklisted:
            return true;
        default:
            return false;
        }
    }

    QByteArray formData(const QMap<QString, QString> &parameters)
    {
        QByteArray result;
        for (auto it = parameters.begin(); it != parameters.end(); ++it)
        {
            if (!result.isEmpty())
                result += '&';
            result += QUrl::toPercentEncoding(it.key()) + '=' + QUrl::toPercentEncoding(it.value());
        }
        return result;
    }

    std::optional<QStringList> explicitTorrentIDs(const QStringList &ids)
    {
        if (ids.isEmpty() || std::any_of(ids.cbegin(), ids.cend(), [](const QString &id)
            {
                return id.trimmed().isEmpty() || (id == u"all") || id.contains(u'|');
            }))
        {
            return std::nullopt;
        }
        QStringList uniqueIDs = ids;
        uniqueIDs.removeDuplicates();
        return uniqueIDs;
    }

    bool validCategoryName(const QString &name)
    {
        // These path component rules match both fixed Legacy and current upstream sources.
        return !name.isEmpty() && (name == name.trimmed()) && !name.startsWith(u'/') && !name.endsWith(u'/')
            && !name.contains(u'\\') && !name.contains(u"//") && !name.contains(u'\r') && !name.contains(u'\n')
            && !name.contains(QChar::Null);
    }

    std::optional<QStringList> normalizedPeerEndpoints(const QStringList &endpoints)
    {
        if (endpoints.isEmpty())
            return std::nullopt;
        QStringList normalized;
        for (const QString &endpoint : endpoints)
        {
            const auto peer = Remote::Connection::normalizedPeerEndpoint(endpoint);
            if (!peer)
                return std::nullopt;
            if (!normalized.contains(*peer))
                normalized.append(*peer);
        }
        return normalized;
    }

    bool validTagName(const QString &name)
    {
        return !name.isEmpty() && (name == name.trimmed()) && !name.contains(u',')
            && !name.contains(u'\r') && !name.contains(u'\n') && !name.contains(QChar::Null);
    }

    bool validPreferencesParameters(const QMap<QString, QString> &parameters, const Remote::APIProfile &profile)
    {
        if ((parameters.size() != 1) || !parameters.contains(u"json"_s))
            return false;
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(parameters.value(u"json"_s).toUtf8(), &error);
        if ((error.error != QJsonParseError::NoError) || !document.isObject() || document.object().isEmpty())
            return false;
        const QJsonObject patch = document.object();
        if ((patch.contains(u"max_inactive_seeding_time_enabled"_s) || patch.contains(u"max_inactive_seeding_time"_s))
            && !profile.supports(Remote::Feature::InactiveSeedingLimit))
        {
            return false;
        }
        if (patch.contains(u"share_limits_mode"_s) && !profile.supports(Remote::Feature::SharingLimitMode))
            return false;
        QJsonObject sharingPatch;
        for (auto it = patch.begin(); it != patch.end(); ++it)
        {
            if ((it.key() == u"max_ratio_enabled") || (it.key() == u"max_ratio")
                || (it.key() == u"max_seeding_time_enabled") || (it.key() == u"max_seeding_time")
                || (it.key() == u"max_inactive_seeding_time_enabled") || (it.key() == u"max_inactive_seeding_time")
                || (it.key() == u"max_ratio_act") || (it.key() == u"share_limits_mode"))
            {
                sharingPatch.insert(it.key(), it.value());
                continue;
            }
            if ((it.key() == u"up_limit") || (it.key() == u"dl_limit")
                || (it.key() == u"alt_up_limit") || (it.key() == u"alt_dl_limit"))
            {
                const QJsonValue value = it.value();
                if (!value.isDouble() || (value.toDouble() < -1) || (value.toDouble() > std::numeric_limits<int>::max())
                    || (std::floor(value.toDouble()) != value.toDouble()))
                {
                    return false;
                }
            }
            else
            {
                const QStringList queueFields {u"queueing_enabled"_s, u"max_active_downloads"_s, u"max_active_uploads"_s,
                    u"max_active_torrents"_s, u"dont_count_slow_torrents"_s, u"slow_torrent_dl_rate_threshold"_s,
                    u"slow_torrent_ul_rate_threshold"_s, u"slow_torrent_inactive_timer"_s};
                const QStringList connectionFields {u"max_connec"_s, u"max_connec_per_torrent"_s, u"max_uploads"_s, u"max_uploads_per_torrent"_s};
                if (queueFields.contains(it.key()))
                { if (!Remote::QueuePreferences::isValidPatch({{it.key(), it.value()}})) return false; continue; }
                if (connectionFields.contains(it.key()))
                { if (!Remote::ConnectionPreferences::isValidPatch({{it.key(), it.value()}})) return false; continue; }
                if (!Remote::validServerPreference(it.key(), it.value()))
                    return false;
            }
        }
        return sharingPatch.isEmpty() || Remote::SharingPreferences::isValidPatch(sharingPatch);
    }

    std::optional<Remote::AddTorrentResult> structuredAddResult(const QByteArray &data, const int status)
    {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(data, &error);
        if ((error.error != QJsonParseError::NoError) || !document.isObject())
            return std::nullopt;
        const QJsonObject object = document.object();
        const auto count = [&object](const QString &name) -> std::optional<int>
        {
            const QJsonValue value = object.value(name);
            const int number = value.toInt(-1);
            if (!value.isDouble() || (number < 0) || (value.toDouble() != number))
                return std::nullopt;
            return number;
        };
        const auto succeeded = count(u"success_count"_s);
        const auto failed = count(u"failure_count"_s);
        const auto pending = count(u"pending_count"_s);
        const QJsonValue ids = object.value(u"added_torrent_ids"_s);
        if (!succeeded || !failed || !pending || !ids.isArray()
            || ((*succeeded == 0) && (*pending == 0))
            || ((status == 202) != (*pending > 0)) || (ids.toArray().size() != *succeeded))
        {
            return std::nullopt;
        }
        Remote::AddTorrentResult result;
        result.successCount = succeeded;
        result.failureCount = failed;
        result.pendingCount = pending;
        for (const QJsonValue &id : ids.toArray())
        {
            if (!id.isString() || id.toString().isEmpty())
                return std::nullopt;
            result.addedTorrentIDs.append(id.toString());
        }
        return result;
    }
}

Remote::Connection::Connection(QObject *parent)
    : QObject {parent}
    , m_store {this}
    , m_network {this}
{
    m_pollTimer.setSingleShot(true);
    m_retryTimer.setSingleShot(true);
    connect(&m_pollTimer, &QTimer::timeout, this, &Connection::refresh);
    connect(&m_retryTimer, &QTimer::timeout, this, &Connection::beginHandshake);
    connect(this, &Connection::errorOccurred, this, [this](const Failure, const QString &message)
    {
        // Keep one sanitized copy for every consumer: the panel, the
        // connection manager and any later diagnostic export.
        setErrorMessage(message);
    });
}

bool Remote::Connection::isAuthenticationFailure(const Failure failure)
{
    return (failure == Failure::Authentication) || (failure == Failure::InvalidCredentials)
        || (failure == Failure::SessionExpired);
}

Remote::Connection::Failure Remote::Connection::Response::failure() const
{
    if (!certificateError.isEmpty())
        return Failure::TLSCertificate;
    if (networkError == static_cast<int>(QNetworkReply::SslHandshakeFailedError))
        return Failure::TLSCertificate;
    if (status == 0)
        return Failure::Transport;
    if (status == 403)
        return Failure::AccessDenied;
    if (status == 401)
        return Failure::Authentication;
    return success(status) ? Failure::InvalidResponse : Failure::HTTP;
}

QString Remote::Connection::Response::failureMessage(const QString &fallback) const
{
    if (!certificateError.isEmpty())
        return certificateError;
    if (timedOut)
        return tr("The request timed out. Check the server address and network, then try again.");
    const auto error = static_cast<QNetworkReply::NetworkError>(networkError);
    if (error == QNetworkReply::SslHandshakeFailedError)
        return tr("The TLS handshake failed: %1 Check HTTPS and the server's TLS settings.").arg(networkErrorMessage);
    if (status == 403)
        return tr("The server denied access (HTTP 403). Check the server access rules.");
    if ((status == 401) && sessionEstablished)
        return tr("The session has expired. Reconnect to authenticate.");
    if (status == 401)
        return tr("The server rejected the request (HTTP 401). Check authentication and access settings.");
    if (status == 0)
    {
        switch (error)
        {
        case QNetworkReply::HostNotFoundError:
            return tr("Could not resolve the server host name. Check the host name and DNS settings.");
        case QNetworkReply::ConnectionRefusedError:
        case QNetworkReply::ProxyConnectionRefusedError:
            return tr("The connection was refused. Check the server address, port, and server status.");
        case QNetworkReply::TimeoutError:
        case QNetworkReply::ProxyTimeoutError:
            return tr("The request timed out. Check the server address and network, then try again.");
        case QNetworkReply::RemoteHostClosedError:
        case QNetworkReply::ProxyConnectionClosedError:
            return tr("The server closed the connection unexpectedly.");
        case QNetworkReply::ProxyNotFoundError:
            return tr("The proxy host could not be found. Check the proxy settings.");
        case QNetworkReply::NetworkSessionFailedError:
        case QNetworkReply::TemporaryNetworkFailureError:
            return tr("The network is temporarily unavailable. Check the connection and try again.");
        default:
            return networkErrorMessage.isEmpty() ? fallback
                : tr("Network error: %1").arg(networkErrorMessage);
        }
    }
    if ((status >= 400) && !fallback.contains(u"HTTP "_s))
        return tr("%1 (HTTP %2)").arg(fallback).arg(status);
    return fallback;
}

void Remote::Connection::connectToServer(ConnectionOptions options, const AttemptKind kind)
{
    if (canResumeSession(options))
    {
        cancelRequests();
        m_profile.reset();
        m_network.setCookieJar(new QNetworkCookieJar(&m_network));
        m_store.invalidateCursor();
    }
    else
    {
        const quint64 resetGeneration = m_generation + 1;
        disconnectFromServer();
        if (m_generation != resetGeneration)
            return;
    }
    m_runtime.retriesExhausted = false;
    m_runtime.attemptKind = kind;
    m_runtime.targetProfileId = options.profileId;
    m_runtime.errorMessage.clear();
    m_runtime.lastFailure.reset();
    m_options = std::move(options);
    const quint64 generation = m_generation;
    emit runtimeStateChanged();
    if (generation != m_generation)
        return;
    m_options.requestTimeoutMs = std::max(1, m_options.requestTimeoutMs);
    m_options.maxReconnectAttempts = std::max(0, m_options.maxReconnectAttempts);
    m_retryDelayMs = std::clamp(m_options.retryDelayMs, 1, 30000);
    m_reconnectAttempts = 0;
    if (!buildRequest(m_options.baseUrl, u"/api/v2/app/version"_s))
    {
        fail(Failure::Unsupported, tr("Enter a valid HTTP or HTTPS server address."));
        return;
    }
    beginHandshake();
}

void Remote::Connection::cancelRequests()
{
    ++m_generation;
    m_pollTimer.stop();
    m_retryTimer.stop();
    m_syncInFlight = false;
    if (!m_inFlightWrites.isEmpty())
    {
        // The session ended while these writes awaited a reply. The server may
        // or may not have executed them; keep that fact instead of claiming an
        // outcome, and never resend them automatically.
        m_runtime.unconfirmedOperations += m_inFlightWrites.size();
        m_inFlightWrites.clear();
    }
    const auto replies = m_replies;
    for (QNetworkReply *reply : replies)
        reply->abort();
}

void Remote::Connection::disconnectFromServer()
{
    cancelRequests();
    m_options = {};
    m_reconnectAttempts = 0;
    m_runtime.retriesExhausted = false;
    m_profile.reset();
    m_applicationVersion.clear();
    m_apiVersion.clear();
    m_network.setCookieJar(new QNetworkCookieJar(&m_network));
    m_runtime.lastSynchronized = {};
    if (!setDataReady(false))
        return;
    m_store.reset();
    if (setState(State::Disconnected))
    {
        const QScopedValueRollback notification(m_notificationGeneration, std::optional {m_generation});
        emit sessionReset();
    }
}

const Remote::Connection::RuntimeState &Remote::Connection::runtimeState() const
{
    return m_runtime;
}

void Remote::Connection::updateProfileAvailability(const std::optional<bool> hasProfiles, const QString &error,
    const QString &configurationError)
{
    if (m_runtime.hasProfiles == hasProfiles && m_runtime.profileLoadError == error
        && m_runtime.profileConfigurationError == configurationError)
        return;
    m_runtime.hasProfiles = hasProfiles;
    m_runtime.profileLoadError = error;
    m_runtime.profileConfigurationError = configurationError;
    emit runtimeStateChanged();
}

void Remote::Connection::clearTargetProfile()
{
    if (m_runtime.targetProfileId.isEmpty())
        return;
    m_runtime.targetProfileId.clear();
    // A deleted target cannot own a failed or still-pending session. Reset its
    // obsolete endpoint and failure facts, but preserve an actually usable
    // session until the user disconnects. ID-less direct connections never
    // enter this path, and an unreadable repository never proves deletion.
    if (m_state != State::Connected)
        disconnectFromServer();
    emit runtimeStateChanged();
}

Remote::Connection::State Remote::Connection::state() const
{
    return m_state;
}

bool Remote::Connection::currentNotification() const
{
    return !m_notificationGeneration || *m_notificationGeneration == m_generation;
}

bool Remote::Connection::reserveProfile()
{
    if (m_runtime.preparingProfile || attemptingConnection())
        return false;
    m_runtime.preparingProfile = true;
    emit runtimeStateChanged();
    return true;
}

void Remote::Connection::releaseProfile()
{
    if (!m_runtime.preparingProfile)
        return;
    m_runtime.preparingProfile = false;
    emit runtimeStateChanged();
}

bool Remote::Connection::canResumeSession(const ConnectionOptions &options) const
{
    return !options.baseUrl.isEmpty() && m_options.profileId == options.profileId
        && m_options.baseUrl == options.baseUrl && m_options.username == options.username
        && m_options.password == options.password && m_options.apiKey == options.apiKey;
}

bool Remote::Connection::dataReady() const
{
    return m_runtime.dataReady;
}

bool Remote::Connection::synchronizingData() const
{
    return m_state == State::Connected && !dataReady();
}

bool Remote::Connection::attemptingConnection() const
{
    // A connection attempt ends once the session is confirmed. First-sync
    // progress is a separate milestone (synchronizingData()) and must not keep
    // the user locked out of choosing another profile.
    return m_state == State::Connecting || m_state == State::Authenticating || m_state == State::Reconnecting;
}

void Remote::Connection::setErrorMessage(const QString &message)
{
    m_runtime.errorMessage = Remote::redactSensitiveInfo(message);
    emit runtimeStateChanged();
}

void Remote::Connection::dismissUnconfirmedOperations()
{
    if (m_runtime.unconfirmedOperations == 0)
        return;
    m_runtime.unconfirmedOperations = 0;
    emit runtimeStateChanged();
}

int Remote::Connection::reconnectAttempts() const
{
    return m_reconnectAttempts;
}

int Remote::Connection::maxReconnectAttempts() const
{
    return m_options.maxReconnectAttempts;
}

QString Remote::Connection::serverDisplayName() const
{
    const QString name = m_options.profileName.trimmed();
    return name.isEmpty() ? serverUrl().toDisplayString() : name;
}

void Remote::Connection::updateProfileDisplayName(const QString &id, const QString &name)
{
    if (id.isEmpty() || name.trimmed().isEmpty())
        return;
    const bool changed = m_options.profileId == id && m_options.profileName != name;
    if (changed)
        m_options.profileName = name;
    // Retained targets also need the saved name, even after disconnect cleared
    // the live options. Publish before runtime consumers refresh their titles.
    emit profileDisplayNameChanged(id, name);
    if (changed)
        emit runtimeStateChanged();
}

QString Remote::Connection::connectedProfileId() const
{
    return m_state == State::Connected ? m_options.profileId : QString();
}

QUrl Remote::Connection::serverUrl() const
{
    return m_options.baseUrl.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
}

const Remote::SyncStore *Remote::Connection::store() const
{
    return &m_store;
}

QString Remote::Connection::applicationVersion() const
{
    return m_applicationVersion;
}

QString Remote::Connection::apiVersion() const
{
    return m_apiVersion;
}

const std::optional<Remote::APIProfile> &Remote::Connection::profile() const
{
    return m_profile;
}

int Remote::Connection::synchronizationIntervalMs() const
{
    return m_pollTimer.interval();
}

bool Remote::Connection::setState(const State state)
{
    if (m_state == state)
        return true;
    const quint64 generation = m_generation;
    m_state = state;
    // Hand off exclusivity before notifying listeners: canceling this handshake
    // must immediately allow another profile to start in the same event loop.
    if (state == State::Connecting)
        m_runtime.preparingProfile = false;
    if (state != State::Connected && !setDataReady(false))
        return false;
    if (state == State::Connected || state == State::Disconnected)
    {
        m_runtime.errorMessage.clear();
        m_runtime.lastFailure.reset();
    }
    const QScopedValueRollback notification(m_notificationGeneration, std::optional {generation});
    emit stateChanged(state);
    if (generation != m_generation)
        return false;
    emit runtimeStateChanged();
    return generation == m_generation;
}

bool Remote::Connection::setDataReady(const bool ready)
{
    if (m_runtime.dataReady == ready)
        return true;
    const quint64 generation = m_generation;
    m_runtime.dataReady = ready;
    const QScopedValueRollback notification(m_notificationGeneration, std::optional {generation});
    emit dataReadyChanged(ready);
    if (generation != m_generation)
        return false;
    emit runtimeStateChanged();
    return generation == m_generation;
}

QString Remote::Connection::path(const QString &v2, const QString &legacy) const
{
    return (m_family == APIFamily::V2) ? v2 : legacy;
}

void Remote::Connection::beginHandshake()
{
    cancelRequests();
    m_family = APIFamily::V2;
    m_authenticatedAttempt = false;
    m_profile.reset();
    // Keep the last known view visible during an outage, but request a new full view.
    m_store.invalidateCursor();
    if (setState(State::Connecting))
        readApplicationVersion();
}

QNetworkReply *Remote::Connection::request(const QString &endpoint, const bool post,
        const QMap<QString, QString> &parameters, std::function<void(Response)> callback,
        std::unique_ptr<QHttpMultiPart> multipart, std::function<bool(QNetworkReply *)> stream,
        const quint64 writeRequestID)
{
    auto networkRequest = buildRequest(m_options.baseUrl, endpoint);
    if (!networkRequest)
    {
        callback({0, {}, {}});
        return nullptr;
    }
    if (!m_options.apiKey.isEmpty())
        networkRequest->setRawHeader("Authorization", "Bearer " + m_options.apiKey.toUtf8());
    if (!post)
    {
        QUrl url = networkRequest->url();
        if (!parameters.isEmpty())
            url.setQuery(QString::fromLatin1(formData(parameters)), QUrl::StrictMode);
        networkRequest->setUrl(url);
    }
    else if (!multipart)
    {
        networkRequest->setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-www-form-urlencoded"_s);
    }

    QNetworkReply *reply = nullptr;
    if (multipart)
    {
        reply = m_network.post(*networkRequest, multipart.get());
        multipart.release()->setParent(reply);
    }
    else
    {
        reply = post ? m_network.post(*networkRequest, formData(parameters)) : m_network.get(*networkRequest);
    }
    const quint64 generation = m_generation;
    m_replies.insert(reply);
    if (writeRequestID)
        m_inFlightWrites.insert(writeRequestID);
    const auto certificateErrors = std::make_shared<QStringList>();
    connect(reply, &QNetworkReply::sslErrors, reply, [certificateErrors](const QList<QSslError> &errors)
    {
        for (const QSslError &error : errors)
        {
            if (isPermanentCertificateError(error))
                certificateErrors->append(error.errorString());
        }
        certificateErrors->removeDuplicates();
    });
    const auto timedOut = std::make_shared<bool>(false);
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    timeout->start(m_options.requestTimeoutMs);
    connect(timeout, &QTimer::timeout, reply, [reply, timedOut]
    {
        if (!reply->isFinished())
        {
            *timedOut = true;
            reply->abort();
        }
    });
    if (stream)
    {
        reply->setReadBufferSize(256 * 1024);
        connect(reply, &QNetworkReply::readyRead, reply, [reply, stream, timeout]
        {
            timeout->start();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 200)
            {
                if (!stream(reply))
                    reply->abort();
            }
            else
                reply->readAll();
        });
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, certificateErrors, timedOut,
        timeout, callback = std::move(callback), stream = std::move(stream), writeRequestID]
    {
        timeout->stop();
        int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if ((reply->error() != QNetworkReply::NoError) && success(status))
            status = 0;
        if (stream && (status == 200) && !stream(reply))
            status = 0;
        const QByteArray data = !stream && reply->isOpen() ? reply->readAll() : QByteArray();
        const QString certificateError = certificateErrors->isEmpty() ? QString()
            : tr("TLS certificate verification failed: %1 Check the server certificate and host name before reconnecting.")
                .arg(certificateErrors->join(u"; "_s));
        if (!certificateError.isEmpty())
            status = 0;
        const Response response {status, data, certificateError, static_cast<int>(reply->error()),
            reply->errorString(), *timedOut, m_state == State::Connected};
        m_replies.remove(reply);
        reply->deleteLater();
        const bool writeUnsettled = writeRequestID && m_inFlightWrites.remove(writeRequestID)
            && (status == 0) && certificateError.isEmpty();
        if (writeUnsettled && (generation == m_generation))
        {
            ++m_runtime.unconfirmedOperations;
            emit runtimeStateChanged();
        }
        if (generation == m_generation)
            callback(response);
    });
    return reply;
}

void Remote::Connection::readApplicationVersion()
{
    request(path(u"/api/v2/app/version"_s, u"/version/qbittorrent"_s), false, {}, [this](const Response &response)
    {
        if ((response.status == 404) && (m_family == APIFamily::V2) && m_options.apiKey.isEmpty())
        {
            m_family = APIFamily::Legacy;
            m_authenticatedAttempt = false;
            readApplicationVersion();
            return;
        }
        if ((response.status == 401) || (response.status == 403))
        {
            if (!m_authenticatedAttempt && m_options.apiKey.isEmpty())
                authenticate();
            else if ((response.status == 401) && !m_options.apiKey.isEmpty())
                fail(Failure::InvalidCredentials, tr("The server rejected the credentials. Enter updated credentials to reconnect."));
            else
                fail(Failure::AccessDenied, response.failureMessage(tr("The server rejected the request.")));
            return;
        }
        if (!success(response.status))
        {
            fail(response.failure(), response.failureMessage(tr("Cannot read the server version.")));
            return;
        }
        // Keep the raw value: it drives API capability decisions. Display
        // layers filter it before showing.
        m_applicationVersion = QString::fromUtf8(response.data).trimmed();
        readAPIVersion();
    });
}

void Remote::Connection::authenticate()
{
    if (m_options.username.isEmpty())
    {
        fail(Failure::Authentication, tr("Enter a username and password, or an API key."));
        return;
    }
    m_authenticatedAttempt = true;
    if (!setState(State::Authenticating))
        return;
    request(path(u"/api/v2/auth/login"_s, u"/login"_s), true,
            {{u"username"_s, m_options.username}, {u"password"_s, m_options.password}}, [this](const Response &response)
    {
        if ((response.status == 404) && (m_family == APIFamily::V2))
        {
            m_family = APIFamily::Legacy;
            m_authenticatedAttempt = false;
            readApplicationVersion();
            return;
        }
        if (response.status == 0)
        {
            fail(response.failure(), response.failureMessage(tr("Cannot reach the server during login.")));
            return;
        }
        if (!success(response.status))
        {
            if ((response.status == 401) || (response.status == 403))
            {
                fail(Failure::AccessDenied, tr("The server rejected the login request (HTTP %1). Saved credentials were kept; check the server access rules.")
                    .arg(response.status));
            }
            else
            {
                fail(response.failure(), response.failureMessage(tr("Login failed.")));
            }
            return;
        }
        if (response.data.trimmed() == "Fails.")
        {
            fail(Failure::InvalidCredentials, tr("The server rejected the credentials. Enter updated credentials to reconnect."));
            return;
        }
        // Only the protocol's explicit login acknowledgement proves a session.
        // Public version routes (including Bearer requests) and ambiguous 204
        // replies are not evidence. Both API families use the same literal, so
        // a legacy /login "Ok." confirms the session before the first sync.
        // Keep the existing protected-sync validation either way.
        if (response.data.trimmed() == "Ok." && !setState(State::Connected))
            return;
        readApplicationVersion();
    });
}

void Remote::Connection::readAPIVersion()
{
    request(path(u"/api/v2/app/webapiVersion"_s, u"/version/api"_s), false, {}, [this](const Response &response)
    {
        if (!success(response.status))
        {
            fail(response.failure(), response.failureMessage(tr("Cannot read the WebAPI version.")));
            return;
        }
        m_apiVersion = QString::fromUtf8(response.data).trimmed();
        m_profile = APIProfile::fromVersions(m_applicationVersion, m_apiVersion);
        if (!m_profile || (m_profile->family() != m_family))
        {
            fail(Failure::Unsupported, tr("The server returned an unsupported API version."));
            return;
        }
        refresh();
    });
}

void Remote::Connection::fail(const Failure failure, const QString &message)
{
    cancelRequests();
    const Failure reportedFailure = (failure == Failure::Authentication && (m_state == State::Connected))
        ? Failure::SessionExpired : failure;
    m_runtime.lastFailure = reportedFailure;
    const bool autoReconnect = (reportedFailure == Failure::Transport) && m_options.autoReconnect;
    if (autoReconnect && (m_reconnectAttempts < m_options.maxReconnectAttempts))
    {
        ++m_reconnectAttempts;
        if (!setState(State::Reconnecting))
            return;
        m_retryTimer.start(m_retryDelayMs);
        m_retryDelayMs = std::min(m_retryDelayMs * 2, 30000);
    }
    else
    {
        m_runtime.retriesExhausted = autoReconnect && m_reconnectAttempts > 0;
        if (!setState(isAuthenticationFailure(reportedFailure) ? State::AuthenticationRequired : State::Failed))
            return;
    }
    const QScopedValueRollback notification(m_notificationGeneration, std::optional {m_generation});
    if (autoReconnect && (m_state == State::Reconnecting))
    {
        emit errorOccurred(reportedFailure, tr("Retrying (%1/%2)… %3")
            .arg(m_reconnectAttempts).arg(m_options.maxReconnectAttempts).arg(message));
        return;
    }
    emit errorOccurred(reportedFailure, (autoReconnect && (m_state == State::Failed))
        ? tr("%1 Automatic reconnection stopped (retry limit: %2). Connect again to retry.")
            .arg(message).arg(m_options.maxReconnectAttempts)
        : message);
}

void Remote::Connection::refresh()
{
    if (!m_profile || m_syncInFlight
        || ((m_state != State::Connected) && (m_state != State::Connecting) && (m_state != State::Authenticating)))
    {
        return;
    }
    m_pollTimer.stop();
    m_syncInFlight = true;
    if (!dataReady())
    {
        const quint64 generation = m_generation;
        const QScopedValueRollback notification(m_notificationGeneration, std::optional {generation});
        emit initialSyncStarted();
        if (generation != m_generation)
            return;
    }
    request(m_profile->endpoint(Operation::MainData).value(), false,
            {{u"rid"_s, QString::number(m_store.responseId())}}, [this](const Response &response)
    {
        m_syncInFlight = false;
        // Legacy servers expose version routes before login, while sync remains protected.
        if (((response.status == 401) || (response.status == 403)) && (m_state != State::Connected) && !m_authenticatedAttempt
            && m_options.apiKey.isEmpty())
        {
            authenticate();
            return;
        }
        if (!success(response.status))
        {
            fail(response.failure(), response.failureMessage(tr("Cannot synchronize remote tasks.")));
            return;
        }
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(response.data, &error);
        const quint64 generation = m_generation;
        if ((error.error != QJsonParseError::NoError) || !document.isObject() || !m_store.apply(document.object()))
        {
            fail(Failure::InvalidResponse, tr("The server returned invalid synchronization data."));
            return;
        }
        if (generation != m_generation)
            return;
        m_retryDelayMs = std::clamp(m_options.retryDelayMs, 1, 30000);
        m_reconnectAttempts = 0;
        setState(State::Connected);
        if (generation != m_generation)
            return;
        const int interval = (m_options.pollIntervalMs > 0) ? m_options.pollIntervalMs
            : m_store.serverState().value(u"refresh_interval"_s).toInt(1500);
        m_pollTimer.start(std::clamp(interval, (m_options.pollIntervalMs > 0) ? 10 : 250, 60000));
        m_runtime.lastSynchronized = QDateTime::currentDateTimeUtc();
        if (!setDataReady(true))
            return;
        const QScopedValueRollback notification(m_notificationGeneration, std::optional {generation});
        emit synchronized();
    });
}

quint64 Remote::Connection::submit(const Operation operation, const QMap<QString, QString> &parameters)
{
    const quint64 requestID = ++m_nextCommandID;
    if (resourceKind(operation) == ResourceKind::Command)
    {
        const auto endpoint = m_profile ? m_profile->endpoint(operation) : std::nullopt;
        if ((!dataReady()) || !endpoint || !validResourceParameters(operation, parameters, *m_profile))
        {
            const quint64 generation = m_generation;
            QTimer::singleShot(0, this, [this, requestID, generation]
            {
                if (generation == m_generation)
                    emit commandFailed(requestID, Failure::Unsupported, tr("This operation is unavailable or contains invalid parameters."));
            });
            return requestID;
        }
        sendCommand(requestID, *endpoint, parameters);
        return requestID;
    }
    const bool write = (operation == Operation::Start) || (operation == Operation::Stop)
        || (operation == Operation::Delete) || (operation == Operation::DeleteFiles) || (operation == Operation::Recheck)
        || (operation == Operation::QueueTop) || (operation == Operation::QueueUp)
        || (operation == Operation::QueueDown) || (operation == Operation::QueueBottom)
        || (operation == Operation::ToggleSpeedLimits) || (operation == Operation::SetPreferences)
        || (operation == Operation::FilePriority)
        || (operation == Operation::PauseSession) || (operation == Operation::ResumeSession)
        || (operation == Operation::AddTrackers) || (operation == Operation::EditTracker)
        || (operation == Operation::RemoveTrackers);
    const auto endpoint = m_profile ? m_profile->endpoint(operation) : std::nullopt;
    if ((!dataReady()) || !write || !endpoint)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("This operation is unavailable for the current connection."));
        return requestID;
    }
    if ((operation == Operation::SetPreferences) && !m_profile->supports(Feature::SparsePreferences))
    {
        emit commandFailed(requestID, Failure::Unsupported,
            tr("This server cannot safely apply partial settings updates. Use its WebUI to edit settings."));
        return requestID;
    }
    if ((operation == Operation::SetPreferences) && !validPreferencesParameters(parameters, *m_profile))
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Only valid, explicitly supported server settings can be updated."));
        return requestID;
    }
    if ((m_profile->family() == APIFamily::Legacy)
        && ((operation == Operation::Start) || (operation == Operation::Stop) || (operation == Operation::Recheck)))
    {
        QStringList hashes = parameters.value(u"hashes"_s).split(u'|', Qt::SkipEmptyParts);
        if (hashes == QStringList {u"all"_s})
            hashes = m_store.torrents().keys();
        if (hashes.isEmpty())
        {
            emit commandFailed(requestID, Failure::Unsupported, tr("Choose at least one torrent."));
            return requestID;
        }
        // These legacy routes accept one "hash" per request, unlike v2 batch routes.
        sendCommand(requestID, *endpoint, {{u"hash"_s, hashes.first()}}, hashes.sliced(1));
        return requestID;
    }
    sendCommand(requestID, *endpoint, parameters);
    return requestID;
}

void Remote::Connection::sendCommand(const quint64 requestID, const QString &endpoint, const QMap<QString, QString> &parameters,
                                    const QStringList &remainingLegacyHashes, std::unique_ptr<QHttpMultiPart> multipart)
{
    request(endpoint, true, parameters, [this, requestID, endpoint, remainingLegacyHashes](const Response &response)
    {
        const quint64 generation = m_generation;
        if (success(response.status))
        {
            if (!remainingLegacyHashes.isEmpty())
            {
                sendCommand(requestID, endpoint, {{u"hash"_s, remainingLegacyHashes.first()}}, remainingLegacyHashes.sliced(1));
                return;
            }
            emit commandFinished(requestID);
            if (generation == m_generation)
                refresh();
        }
        else
        {
            const Failure failure = response.failure();
            const QString message = response.failureMessage(
                tr("The command failed; it was not retried. Refresh the server state before repeating it."));
            const bool unconfirmed = (response.status == 0) && response.certificateError.isEmpty();
            emit commandFailed(requestID, failure, unconfirmed
                ? tr("%1 The command result is unconfirmed; verify it after the connection recovers.").arg(message)
                : message);
            if (generation != m_generation)
                return;
            if (failure == Failure::TLSCertificate)
                fail(failure, message);
            else if (failure == Failure::Authentication)
                fail(failure, tr("The session has expired. Reconnect to authenticate."));
            else
                refresh();
        }
    }, std::move(multipart), {}, requestID);
}

std::optional<QString> Remote::Connection::normalizedPeerEndpoint(const QString &endpoint)
{
    const QString text = endpoint.trimmed();
    const bool ipv6 = text.startsWith(u'[');
    const qsizetype separator = ipv6 ? text.indexOf(u"]:") : text.indexOf(u':');
    if (separator <= (ipv6 ? 1 : 0))
        return std::nullopt;
    const QString address = ipv6 ? text.sliced(1, separator - 1) : text.first(separator);
    const QString portText = text.sliced(separator + (ipv6 ? 2 : 1));
    bool validPort = false;
    const uint port = portText.toUInt(&validPort);
    const QHostAddress ip(address);
    if (ip.isNull() || !validPort || (port == 0) || (port > 65535)
        || (ipv6 != (ip.protocol() == QAbstractSocket::IPv6Protocol))
        || portText.isEmpty() || std::any_of(portText.cbegin(), portText.cend(), [](const auto ch)
            { return (ch < u'0') || (ch > u'9'); }))
    {
        return std::nullopt;
    }
    return ipv6 ? u"[%1]:%2"_s.arg(ip.toString()).arg(port) : u"%1:%2"_s.arg(ip.toString()).arg(port);
}

quint64 Remote::Connection::addPeers(const QString &torrentID, const QStringList &endpoints)
{
    const quint64 requestID = ++m_nextCommandID;
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::AddPeers) : std::nullopt;
    const auto ids = explicitTorrentIDs({torrentID});
    const auto peers = normalizedPeerEndpoints(endpoints);
    if ((!dataReady()) || !endpoint || !ids || !peers)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Select a torrent and enter valid IP:port peers on a supported connection."));
        return requestID;
    }
    request(*endpoint, true, {{u"hashes"_s, torrentID}, {u"peers"_s, peers->join(u'|')}},
        [this, requestID, torrentID, count = peers->size()](const Response &response)
    {
        const quint64 generation = m_generation;
        if (success(response.status))
        {
            const QJsonDocument document = QJsonDocument::fromJson(response.data);
            const QJsonValue result = document.object().value(torrentID);
            const QJsonValue added = result.toObject().value(u"added"_s);
            const QJsonValue failed = result.toObject().value(u"failed"_s);
            if (!document.isObject() || !result.isObject() || !added.isDouble() || !failed.isDouble()
                || (added.toInt(-1) < 0) || (failed.toInt(-1) < 0)
                || (added.toDouble() != added.toInt()) || (failed.toDouble() != failed.toInt())
                || ((qint64(added.toInt()) + failed.toInt()) != count))
            {
                emit commandFailed(requestID, Failure::InvalidResponse,
                    tr("The server returned an invalid peer result. The request was not retried; refresh before repeating it."));
            }
            else
                emit peerAddFinished(requestID, added.toInt(), failed.toInt());
        }
        else
        {
            const Failure failure = response.failure();
            const QString message = response.failureMessage(
                tr("The command failed; it was not retried. Refresh the server state before repeating it."));
            const bool unconfirmed = (response.status == 0) && response.certificateError.isEmpty();
            emit commandFailed(requestID, failure, unconfirmed
                ? tr("%1 The command result is unconfirmed; verify it after the connection recovers.").arg(message)
                : message);
            if (generation != m_generation)
                return;
            if (failure == Failure::TLSCertificate)
            {
                fail(failure, message);
                return;
            }
            if (failure == Failure::Authentication)
            {
                fail(failure, tr("The session has expired. Reconnect to authenticate."));
                return;
            }
        }
        if (generation == m_generation)
            refresh();
    }, {}, {}, requestID);
    return requestID;
}

quint64 Remote::Connection::banPeers(const QStringList &endpoints)
{
    const quint64 requestID = ++m_nextCommandID;
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::BanPeers) : std::nullopt;
    const auto peers = normalizedPeerEndpoints(endpoints);
    if ((!dataReady()) || !endpoint || !peers)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Select valid IP:port peers on a supported connection before banning."));
        return requestID;
    }
    sendCommand(requestID, *endpoint, {{u"peers"_s, peers->join(u'|')}});
    return requestID;
}

quint64 Remote::Connection::setTorrentCategory(const QStringList &ids, const QString &category)
{
    const quint64 requestID = ++m_nextCommandID;
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::SetCategory) : std::nullopt;
    if ((!dataReady()) || !endpoint)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Category assignment is unavailable for the current connection."));
        return requestID;
    }
    const auto uniqueIDs = explicitTorrentIDs(ids);
    if (!uniqueIDs)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Select explicit torrent IDs before changing labels."));
        return requestID;
    }
    // Legacy and early v2 trim category names; this slice only accepts names that round-trip on both.
    if (!category.isEmpty() && ((category != category.trimmed()) || !m_store.categories().contains(category)))
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Choose an existing category, or clear the category."));
        return requestID;
    }
    const QString categoryParameter = m_profile->supportsLegacy(LegacyFeature::SetLabel) ? u"label"_s : u"category"_s;
    sendCommand(requestID, *endpoint, {{u"hashes"_s, uniqueIDs->join(u'|')}, {categoryParameter, category}});
    return requestID;
}

quint64 Remote::Connection::changeTorrentTags(const QStringList &ids, const QStringList &tags, const bool add)
{
    const quint64 requestID = ++m_nextCommandID;
    const Operation operation = add ? Operation::AddTags : Operation::RemoveTags;
    const auto endpoint = m_profile ? m_profile->endpoint(operation) : std::nullopt;
    if ((!dataReady()) || !endpoint)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Tag assignment is unavailable for the current connection."));
        return requestID;
    }
    const auto uniqueIDs = explicitTorrentIDs(ids);
    if (!uniqueIDs)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Select explicit torrent IDs before changing labels."));
        return requestID;
    }
    if (tags.isEmpty() || std::any_of(tags.cbegin(), tags.cend(), [this](const QString &tag)
        {
            return tag.isEmpty() || (tag != tag.trimmed()) || tag.contains(u',') || !m_store.tags().contains(tag);
        }))
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Choose at least one existing tag without commas or surrounding whitespace."));
        return requestID;
    }
    QStringList uniqueTags = tags;
    uniqueTags.removeDuplicates();
    sendCommand(requestID, *endpoint, {{u"hashes"_s, uniqueIDs->join(u'|')}, {u"tags"_s, uniqueTags.join(u',')}});
    return requestID;
}

quint64 Remote::Connection::createCategory(const QString &name, const std::optional<QString> &savePath)
{
    const quint64 requestID = ++m_nextCommandID;
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::CreateCategory) : std::nullopt;
    if ((!dataReady()) || !endpoint)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Category creation is unavailable for the current connection."));
        return requestID;
    }
    if (!validCategoryName(name) || m_store.categories().contains(name))
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Enter a new category without backslashes, empty path components, line breaks or surrounding whitespace."));
        return requestID;
    }
    if (savePath && !m_profile->supports(Feature::CategorySavePath))
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("This server does not support a category save path."));
        return requestID;
    }
    QMap<QString, QString> parameters {{u"category"_s, name}};
    if (savePath)
        parameters.insert(u"savePath"_s, *savePath);
    sendCommand(requestID, *endpoint, parameters);
    return requestID;
}

bool Remote::Connection::canEditCategory(const QString &name) const
{
    if ((!dataReady()) || !m_profile || !m_profile->supports(Feature::EditCategory)
        || !validCategoryName(name) || !m_store.categories().contains(name))
    {
        return false;
    }
    const QJsonObject category = m_store.categories().value(name).toObject();
    if (!category.value(u"savePath"_s).isString())
        return false;
    if (m_profile->supports(Feature::PartialCategoryEditing))
        return true;
    const QJsonObject defaultSharing {{u"ratio_limit"_s, -2}, {u"seeding_time_limit"_s, -2},
        {u"inactive_seeding_time_limit"_s, -2}, {u"share_limit_action"_s, u"Default"_s}};
    bool hasSharingOptions = false;
    // Older editCategory replaces options. Preserve its complete known schema.
    for (auto it = category.cbegin(); it != category.cend(); ++it)
    {
        if ((it.key() == u"savePath") || (it.key() == u"name") || (it.key() == u"download_path"))
            continue;
        // 5.2 publishes category sharing limits but its edit route cannot preserve
        // custom limits. Default limits survive the route's reconstruction.
        if (!m_profile->supports(Feature::TorrentShareLimitAction) || !defaultSharing.contains(it.key())
            || (it.value() != defaultSharing.value(it.key())))
        {
            return false;
        }
        hasSharingOptions = true;
    }
    if (hasSharingOptions)
    {
        for (auto it = defaultSharing.cbegin(); it != defaultSharing.cend(); ++it)
        {
            if (category.value(it.key()) != it.value())
                return false;
        }
    }
    const QJsonValue downloadPath = category.value(u"download_path"_s);
    return downloadPath.isUndefined() || downloadPath.isNull()
        || ((m_profile->applicationVersion() >= QVersionNumber(4, 4, 0)) && (downloadPath.isBool() || downloadPath.isString()));
}

quint64 Remote::Connection::editCategory(const QString &name, const QString &savePath)
{
    const quint64 requestID = ++m_nextCommandID;
    if (!canEditCategory(name))
    {
        emit commandFailed(requestID, Failure::Unsupported,
            tr("This category cannot be edited safely. Its save path is unknown, the server does not support editing, or an older server would reset advanced category options."));
        return requestID;
    }
    QMap<QString, QString> parameters {{u"category"_s, name}, {u"savePath"_s, savePath}};
    if (!m_profile->supports(Feature::PartialCategoryEditing))
    {
        const QJsonValue downloadPath = m_store.categories().value(name).toObject().value(u"download_path"_s);
        if (downloadPath.isString() || downloadPath.isBool())
        {
            parameters.insert(u"downloadPathEnabled"_s, (downloadPath.isString() || downloadPath.toBool()) ? u"true"_s : u"false"_s);
            parameters.insert(u"downloadPath"_s, downloadPath.isString() ? downloadPath.toString() : QString());
        }
    }
    sendCommand(requestID, *m_profile->endpoint(Operation::EditCategory), parameters);
    return requestID;
}

quint64 Remote::Connection::removeCategories(const QStringList &names)
{
    const quint64 requestID = ++m_nextCommandID;
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::RemoveCategories) : std::nullopt;
    if ((!dataReady()) || !endpoint)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Category deletion is unavailable for the current connection."));
        return requestID;
    }
    if (names.isEmpty() || std::any_of(names.cbegin(), names.cend(), [this](const QString &name)
        {
            return !validCategoryName(name) || !m_store.categories().contains(name);
        }))
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Choose at least one existing category without line breaks or surrounding whitespace."));
        return requestID;
    }
    QStringList uniqueNames = names;
    uniqueNames.removeDuplicates();
    sendCommand(requestID, *endpoint, {{u"categories"_s, uniqueNames.join(u'\n')}});
    return requestID;
}

quint64 Remote::Connection::createTags(const QStringList &tags)
{
    return changeGlobalTags(tags, true);
}

quint64 Remote::Connection::deleteTags(const QStringList &tags)
{
    return changeGlobalTags(tags, false);
}

quint64 Remote::Connection::changeGlobalTags(const QStringList &tags, const bool create)
{
    const quint64 requestID = ++m_nextCommandID;
    const auto endpoint = m_profile ? m_profile->endpoint(create ? Operation::CreateTags : Operation::DeleteTags) : std::nullopt;
    if ((!dataReady()) || !endpoint)
    {
        emit commandFailed(requestID, Failure::Unsupported, tr("Global tag management is unavailable for the current connection."));
        return requestID;
    }
    if (tags.isEmpty() || std::any_of(tags.cbegin(), tags.cend(), [this, create](const QString &tag)
        {
            return !validTagName(tag) || (m_store.tags().contains(tag) == create);
        }))
    {
        emit commandFailed(requestID, Failure::Unsupported,
            create ? tr("Enter new tags without commas, line breaks or surrounding whitespace.")
                : tr("Choose existing tags without commas, line breaks or surrounding whitespace."));
        return requestID;
    }
    QStringList uniqueTags = tags;
    uniqueTags.removeDuplicates();
    sendCommand(requestID, *endpoint, {{u"tags"_s, uniqueTags.join(u',')}});
    return requestID;
}

quint64 Remote::Connection::addTorrents(const QStringList &urls, const QStringList &localFiles,
        const QString &remoteSavePath, const AddTorrentOptions &options)
{
    const quint64 requestID = ++m_nextCommandID;
    if ((!dataReady()) || !m_profile)
    {
        emit torrentAddFailed(requestID, Failure::Unsupported, tr("Connect before adding torrents."));
        return requestID;
    }
    if (!urls.isEmpty() && !localFiles.isEmpty())
    {
        emit torrentAddFailed(requestID, Failure::Unsupported, tr("Add torrent links and local files separately."));
        return requestID;
    }

    QStringList sources;
    for (const QString &url : urls)
    {
        const QString source = url.trimmed();
        if (!source.isEmpty())
            sources.append(source);
    }
    if (sources.isEmpty() && localFiles.isEmpty())
    {
        emit torrentAddFailed(requestID, Failure::Unsupported, tr("Choose at least one torrent link or local file."));
        return requestID;
    }

    const bool files = !localFiles.isEmpty();
    if (!options.filePriorities.isEmpty())
    {
        const QString source = sources.value(0);
        const bool cachedHash = ((source.size() == 40) || (source.size() == 64))
            && std::all_of(source.cbegin(), source.cend(), [](const QChar character)
            {
                return ((character >= u'0') && (character <= u'9'))
                    || ((character >= u'a') && (character <= u'f'))
                    || ((character >= u'A') && (character <= u'F'));
            });
        const QUrl url(source, QUrl::StrictMode);
        const bool previewSource = cachedHash || (url.isValid()
            && ((((url.scheme() == u"http") || (url.scheme() == u"https")) && !url.host().isEmpty())
                || ((url.scheme() == u"magnet") && !QUrlQuery(url).queryItemValue(u"xt"_s).isEmpty())));
        if (files || (sources.size() != 1) || !previewSource || !m_profile->supports(Feature::TorrentMetadata)
            || std::any_of(options.filePriorities.cbegin(), options.filePriorities.cend(), [](const int priority)
            {
                return (priority != 0) && (priority != 1) && (priority != 6) && (priority != 7);
            }))
        {
            emit torrentAddFailed(requestID, Failure::Unsupported,
                tr("File selection requires one previewed source and valid priorities on WebAPI 2.11.9 or later."));
            return requestID;
        }
    }
    const auto endpoint = m_profile->endpoint(files ? Operation::AddTorrentFiles : Operation::AddTorrentURLs);
    if (!endpoint)
    {
        emit torrentAddFailed(requestID, Failure::Unsupported, tr("Adding torrents is unavailable for this server."));
        return requestID;
    }

    const QString savePath = remoteSavePath.trimmed();
    if (!savePath.isEmpty() && !m_profile->supports(Feature::ExplicitAddSavePath))
    {
        emit torrentAddFailed(requestID, Failure::Unsupported,
            tr("This server cannot reliably apply an explicit save path. Leave it blank to use the server default."));
        return requestID;
    }

    const bool v2 = m_profile->family() == APIFamily::V2;
    const auto api = m_profile->apiVersion();
    const bool legacy = !v2;
    const bool legacyPaused = legacy && m_profile->supportsLegacy(LegacyFeature::AddPaused);
    const bool legacySkipChecking = legacy && m_profile->supportsLegacy(LegacyFeature::AddSkipChecking);
    const bool legacyCategory = legacy && m_profile->supports(Feature::AddCategory);
    const bool unsupportedOptions = ((!options.category.isEmpty() && !m_profile->supports(Feature::AddCategory))
        || ((!v2) && (options.sequentialDownload || options.firstLastPiecePriority))
        || (!options.tags.isEmpty() && !m_profile->supports(Feature::AddTorrentTags))
        || (options.automaticManagement.has_value() && !m_profile->supports(Feature::ExplicitAddSavePath))
        || ((!options.rename.isEmpty() && !m_profile->supports(Feature::AddRename))
            || (!options.stopCondition.isEmpty() && !m_profile->supports(Feature::AddStopCondition))
            || (options.forced && !m_profile->supports(Feature::AddForced)))
        || (!options.contentLayout.isEmpty() && (!v2 || api < QVersionNumber(2, 7, 0)))
        || (options.addToTopOfQueue && (!v2 || m_profile->applicationVersion() < QVersionNumber(4, 6, 0)))
        || (options.seedMode && !(v2 || legacySkipChecking))
        || (options.rootFolder.has_value() && !m_profile->supportsLegacy(LegacyFeature::AddRootFolder))
        || (!options.downloader.isEmpty() && (!v2 || api < QVersionNumber(2, 16, 0)))
        || ((options.useDownloadPath.has_value() || !options.downloadPath.isEmpty())
            && !m_profile->supports(Feature::ExplicitTorrentDownloadPath))
        || (options.stopped.has_value() && legacy && !legacyPaused));
    const bool invalidOptions = (!options.contentLayout.isEmpty() && !QStringList {u"Original"_s, u"Subfolder"_s, u"NoSubfolder"_s}.contains(options.contentLayout))
        || (!options.stopCondition.isEmpty() && !QStringList {u"None"_s, u"MetadataReceived"_s, u"FilesChecked"_s}.contains(options.stopCondition))
        || options.rename.contains(QChar::Null) || options.category.contains(QChar::Null)
        || (options.useDownloadPath.value_or(false) != !options.downloadPath.trimmed().isEmpty())
        || (options.useDownloadPath.has_value() && options.automaticManagement.value_or(false))
        || std::any_of(options.tags.cbegin(), options.tags.cend(), [](const QString &tag) { return tag.trimmed().isEmpty() || tag.contains(u',') || tag.contains(QChar::Null); });
    if (unsupportedOptions || invalidOptions)
    {
        emit torrentAddFailed(requestID, Failure::Unsupported, tr("The selected add options are invalid or unavailable for this server."));
        return requestID;
    }
    if (legacy && !files && !m_profile->supportsLegacy(LegacyFeature::DownloadMultipart))
    {
        QMap<QString, QString> parameters {{u"urls"_s, sources.join(u'\n')}};
        if (options.stopped && legacyPaused)
            parameters.insert(u"paused"_s, *options.stopped ? u"true"_s : u"false"_s);
        if (!options.category.isEmpty() && legacyCategory)
            parameters.insert(m_profile->supportsLegacy(LegacyFeature::SetLabel) ? u"label"_s : u"category"_s, options.category);
        if (options.seedMode && legacySkipChecking)
            parameters.insert(u"skip_checking"_s, u"true"_s);
        if (options.rootFolder && m_profile->supportsLegacy(LegacyFeature::AddRootFolder))
            parameters.insert(u"root_folder"_s, *options.rootFolder ? u"true"_s : u"false"_s);
        sendLegacyURLAdd(requestID, *endpoint, parameters);
        return requestID;
    }
    auto multipart = std::make_unique<QHttpMultiPart>(QHttpMultiPart::FormDataType);
    QList<QHttpPart> textParts;
    const auto textPart = [&multipart, &textParts](const QByteArray &name, const QString &value)
    {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader, u"form-data; name=\"%1\""_s.arg(QString::fromLatin1(name)));
        part.setBody(value.toUtf8());
        multipart->append(part);
        textParts.append(part);
    };
    if (!sources.isEmpty())
        textPart("urls", sources.join(u'\n'));
    if (!savePath.isEmpty())
    {
        textPart("savepath", savePath);
        if (!options.automaticManagement.has_value()) textPart("autoTMM", u"false"_s);
    }

    if (options.stopped)
        textPart(m_profile->stoppedParameter().toLatin1(), *options.stopped ? u"true"_s : u"false"_s);
    if (!options.category.isEmpty()) textPart(m_profile->supportsLegacy(LegacyFeature::SetLabel) ? "label" : "category", options.category);
    if (!options.tags.isEmpty()) textPart("tags", options.tags.join(u','));
    if (options.automaticManagement) textPart("autoTMM", *options.automaticManagement ? u"true"_s : u"false"_s);
    if (options.useDownloadPath.has_value())
    {
        textPart("useDownloadPath", *options.useDownloadPath ? u"true"_s : u"false"_s);
        if (*options.useDownloadPath)
            textPart("downloadPath", options.downloadPath.trimmed());
        if (savePath.isEmpty() && !options.automaticManagement.has_value())
            textPart("autoTMM", u"false"_s);
    }
    if (!options.downloader.isEmpty()) textPart("downloader", options.downloader);
    if (!options.rename.isEmpty()) textPart("rename", options.rename);
    if (!options.contentLayout.isEmpty()) textPart("contentLayout", options.contentLayout);
    if (!options.stopCondition.isEmpty()) textPart("stopCondition", options.stopCondition);
    if (options.sequentialDownload) textPart("sequentialDownload", u"true"_s);
    if (options.firstLastPiecePriority) textPart("firstLastPiecePrio", u"true"_s);
    if (options.seedMode) textPart(v2 ? (api >= QVersionNumber(2, 16, 0) ? "seedMode" : "skip_checking") : "skip_checking", u"true"_s);
    if (options.rootFolder && m_profile->supportsLegacy(LegacyFeature::AddRootFolder)) textPart("root_folder", *options.rootFolder ? u"true"_s : u"false"_s);
    if (options.addToTopOfQueue) textPart("addToTopOfQueue", u"true"_s);
    if (options.forced) textPart("forced", u"true"_s);
    if (!options.filePriorities.isEmpty())
    {
        QStringList priorities;
        for (const int priority : options.filePriorities)
            priorities.append(QString::number(priority));
        textPart("filePriorities", priorities.join(u','));
    }

    // 4.1.0's parser gives every upload the literal filename "filename", so its
    // API map retains only the last part. Send one file per request on that release.
    const auto uploads = ((m_profile->applicationVersion() == QVersionNumber(4, 1, 0)) && (localFiles.size() > 1))
        ? std::make_shared<TorrentUploads>() : nullptr;
    for (qsizetype index = 0; index < localFiles.size(); ++index)
    {
        const QString &path = localFiles.at(index);
        QHttpMultiPart *upload = multipart.get();
        if (uploads)
        {
            uploads->push_back(std::make_unique<QHttpMultiPart>(QHttpMultiPart::FormDataType));
            upload = uploads->back().get();
            for (const QHttpPart &part : textParts)
                upload->append(part);
        }
        auto *file = new QFile(path, upload);
        if (!QFileInfo(path).isFile() || !file->open(QIODevice::ReadOnly))
        {
            emit torrentAddFailed(requestID, Failure::Unsupported,
                tr("Cannot read local torrent file: %1. No files were submitted.").arg(QFileInfo(path).fileName()));
            return requestID;
        }
        QString filename = QFileInfo(path).fileName();
        filename.replace(u'"', u'_').replace(u'\\', u'_').replace(u'\r', u'_').replace(u'\n', u'_').replace(u';', u'_');
        // The server keys uploads by filename, so repeated basenames must remain distinct.
        filename.prepend(QString::number(index + 1) + u'-');
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader, u"form-data; name=\"torrents\"; filename=\"%1\""_s.arg(filename));
        part.setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-bittorrent"_s);
        part.setBodyDevice(file);
        upload->append(part);
    }

    const bool structured = m_profile->supports(Feature::StructuredAddResult);
    const bool legacyUpload = files && (m_profile->family() == APIFamily::Legacy);
    const bool unreliableHTTP = !files && !m_profile->supports(Feature::ReliableHTTPAddAcceptance)
        && std::any_of(sources.cbegin(), sources.cend(), [](const QString &source)
        {
            const QString scheme = QUrl(source).scheme();
            return (scheme.compare(u"http"_s, Qt::CaseInsensitive) == 0)
                || (scheme.compare(u"https"_s, Qt::CaseInsensitive) == 0);
        });
    if (uploads)
    {
        multipart = std::move(uploads->front());
        uploads->pop_front();
    }
    sendTorrentAdd(requestID, *endpoint, std::move(multipart), structured, legacyUpload, unreliableHTTP, uploads);
    return requestID;
}

void Remote::Connection::sendLegacyURLAdd(const quint64 requestID, const QString &endpoint,
                                            const QMap<QString, QString> &parameters)
{
    const QStringList sources = parameters.value(u"urls"_s).split(u'\n');
    const bool unreliableHTTP = std::any_of(sources.cbegin(), sources.cend(), [](const QString &source)
        {
            return source.startsWith(u"http://", Qt::CaseInsensitive)
                || source.startsWith(u"https://", Qt::CaseInsensitive);
        });
    request(endpoint, true, parameters, [this, requestID, unreliableHTTP](const Response &response)
    {
        const quint64 generation = m_generation;
        const QByteArray text = response.data.trimmed();
        if ((response.status == 200) && (text == "Ok."))
            emit torrentAddFinished(requestID, AddTorrentResult {});
        else if ((response.status == 200) && (text == "Fails.") && unreliableHTTP)
            emit torrentAddFinished(requestID, AddTorrentResult {.disposition = AddTorrentResult::Disposition::Unconfirmed});
        else if ((response.status == 200) && (text == "Fails."))
            emit torrentAddFailed(requestID, Failure::HTTP,
                tr("The server did not accept the torrent sources."));
        else
            emit torrentAddFailed(requestID, response.failure(), response.failureMessage(
                tr("The add request failed and was not retried. Check the remote task list before submitting again.")));
        if (generation == m_generation)
            refresh();
    }, {}, {}, requestID);
}

void Remote::Connection::sendTorrentAdd(const quint64 requestID, const QString &endpoint, std::unique_ptr<QHttpMultiPart> multipart,
                                       const bool structured, const bool legacyUpload, const bool unreliableHTTP,
                                       std::shared_ptr<TorrentUploads> remainingUploads)
{
    request(endpoint, true, {}, [this, requestID, endpoint, structured, legacyUpload, unreliableHTTP, remainingUploads](const Response &response)
    {
        const quint64 generation = m_generation;
        if ((response.status == 200) || (response.status == 202))
        {
            std::optional<AddTorrentResult> result;
            const QByteArray text = response.data.trimmed();
            if (structured)
            {
                result = structuredAddResult(response.data, response.status);
            }
            else if ((response.status == 200) && ((text == "Ok.") || (legacyUpload && response.data.isEmpty())))
            {
                result = AddTorrentResult {};
            }
            else if ((response.status == 200) && (text == "Fails.") && unreliableHTTP)
            {
                result = AddTorrentResult {.disposition = AddTorrentResult::Disposition::Unconfirmed};
            }
            if (result)
            {
                if (remainingUploads && !remainingUploads->empty())
                {
                    auto upload = std::move(remainingUploads->front());
                    remainingUploads->pop_front();
                    sendTorrentAdd(requestID, endpoint, std::move(upload), structured, legacyUpload, unreliableHTTP, remainingUploads);
                    return;
                }
                emit torrentAddFinished(requestID, *result);
            }
            else if (!structured && !legacyUpload && (response.status == 200) && (text == "Fails."))
            {
                emit torrentAddFailed(requestID, Failure::HTTP, remainingUploads
                    ? tr("The add request failed and was not retried. Its outcome may be incomplete or unknown; refresh before retrying.")
                    : tr("The server did not accept the torrent sources."));
            }
            else
            {
                emit torrentAddFailed(requestID, Failure::InvalidResponse,
                    tr("The server returned an invalid add-torrent result. Some torrents may already have been added; refresh before retrying."));
            }
        }
        else
        {
            const Failure failure = response.failure();
            const QString message = (structured && (response.status == 409))
                ? tr("The server reported that all torrent sources failed to be added (HTTP 409).")
                : (failure == Failure::HTTP)
                ? tr("The add request failed (HTTP %1) and was not retried. Its outcome may be incomplete or unknown; refresh before retrying.").arg(response.status)
                : tr("The add request failed and was not retried. Its outcome may be incomplete or unknown; refresh before retrying.");
            emit torrentAddFailed(requestID, failure, response.failureMessage(message));
            if ((generation == m_generation) && (failure == Failure::TLSCertificate))
            {
                fail(failure, response.failureMessage(message));
                return;
            }
            if ((generation == m_generation) && (failure == Failure::Authentication))
            {
                fail(failure, tr("The session has expired. Reconnect to authenticate."));
                return;
            }
        }
        // Reconcile accepted, asynchronous and possibly partial outcomes without replaying a write.
        if (generation == m_generation)
            refresh();
    }, std::move(multipart), {}, requestID);
}

quint64 Remote::Connection::readPreferences()
{
    const quint64 requestID = ++m_nextCommandID;
    if ((!dataReady()) || !m_profile)
    {
        emit preferencesFailed(requestID, tr("Connect before reading server settings."));
        return requestID;
    }
    request(m_profile->endpoint(Operation::Preferences).value(), false, {}, [this, requestID](const Response &response)
    {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(response.data, &error);
        if (success(response.status) && (error.error == QJsonParseError::NoError) && document.isObject())
        {
            emit preferencesReceived(requestID, document.object());
        }
        else
        {
            const quint64 generation = m_generation;
            emit preferencesFailed(requestID, response.failureMessage(tr("Cannot read server settings. Reopen the dialog to try again.")));
            if (generation != m_generation)
                return;
            if (!response.certificateError.isEmpty())
                fail(Failure::TLSCertificate, response.failureMessage(
                    tr("Cannot read server settings. Reopen the dialog to try again.")));
            else if (response.status == 401)
                fail(Failure::Authentication, tr("The session has expired. Reconnect to authenticate."));
            else if (response.status == 403)
                fail(Failure::AccessDenied, response.failureMessage(tr("The server denied access.")));
        }
    });
    return requestID;
}

quint64 Remote::Connection::readTorrentDetails(const Operation operation, const QString &torrentID, const int responseID)
{
    const quint64 requestID = ++m_nextCommandID;
    const bool peers = operation == Operation::TorrentPeers;
    const bool objectReply = (operation == Operation::TorrentProperties) || peers;
    const bool readable = objectReply || (operation == Operation::TorrentTrackers)
        || (operation == Operation::TorrentWebSeeds) || (operation == Operation::TorrentFiles)
        || (operation == Operation::TorrentPieceStates) || (operation == Operation::TorrentPieceAvailability);
    const std::optional<QString> endpointPath = m_profile ? m_profile->endpoint(operation) : std::nullopt;
    if ((!dataReady()) || !m_profile || !readable || !endpointPath || torrentID.isEmpty())
    {
        emit torrentDetailsFailed(requestID, Failure::Unsupported, tr("Torrent details are unavailable for the current connection."));
        return requestID;
    }
    QString endpoint = *endpointPath;
    QMap<QString, QString> parameters;
    if ((m_profile->family() == APIFamily::Legacy) && !peers)
        endpoint += u'/' + QString::fromLatin1(QUrl::toPercentEncoding(torrentID));
    else
        parameters.insert(u"hash"_s, torrentID);
    if (peers)
        parameters.insert(u"rid"_s, QString::number(responseID));
    request(endpoint, false, parameters, [this, requestID, objectReply](const Response &response)
    {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(response.data, &error);
        if (success(response.status) && (error.error == QJsonParseError::NoError)
            && (objectReply ? document.isObject() : document.isArray()))
        {
            emit torrentDetailsReceived(requestID, objectReply ? QJsonValue(document.object()) : QJsonValue(document.array()));
            return;
        }
        const Failure failure = response.failure();
        const quint64 generation = m_generation;
        emit torrentDetailsFailed(requestID, failure, response.failureMessage(
            tr("Cannot read torrent details. Refresh or select the task again to retry.")));
        if (generation != m_generation)
            return;
        if (failure == Failure::TLSCertificate)
            fail(failure, response.failureMessage(
                tr("Cannot read torrent details. Refresh or select the task again to retry.")));
        else if (failure == Failure::Authentication)
            fail(failure, tr("The session has expired. Reconnect to authenticate."));
    });
    return requestID;
}
