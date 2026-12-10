// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connection.h"

#include <utility>
#include <algorithm>

#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkReply>
#include <QLockFile>
#include <QSaveFile>
#include <QUrl>

#include "resourceoperations.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString metadataSourceParameter(const QString &source, const std::optional<Remote::APIProfile> &profile)
    {
        // qBittorrent 5.3.1 stopped decoding the source a second time after
        // decoding the form body. Older servers retain the extra decode.
        return profile && (profile->applicationVersion() >= QVersionNumber(5, 3, 1))
            ? source : QString::fromLatin1(QUrl::toPercentEncoding(source));
    }
}

quint64 Remote::Connection::rejectResource(const QString &message)
{
    const quint64 id = ++m_nextCommandID;
    const quint64 generation = m_generation;
    QTimer::singleShot(0, this, [this, id, generation, message]
    {
        if (generation == m_generation)
            emit resourceFailed(id, Failure::Unsupported, message);
    });
    return id;
}

quint64 Remote::Connection::readResource(const Operation operation, const QMap<QString, QString> &parameters)
{
    return dispatchResource(operation, parameters, false, false);
}

quint64 Remote::Connection::postResource(const Operation operation, const QMap<QString, QString> &parameters)
{
    return dispatchResource(operation, parameters, true, false);
}

quint64 Remote::Connection::readBinaryResource(const Operation operation, const QMap<QString, QString> &parameters)
{
    if (operation == Operation::TorrentDownloadFile)
        return rejectResource(tr("Select a destination for the remote file."));
    if (operation == Operation::TorrentSaveMetadata)
    {
        auto encoded = parameters;
        if (encoded.contains(u"source"_s))
            encoded[u"source"_s] = metadataSourceParameter(encoded.value(u"source"_s), m_profile);
        return dispatchResource(operation, encoded, false, true);
    }
    return dispatchResource(operation, parameters, false, true);
}

quint64 Remote::Connection::dispatchResource(const Operation operation, const QMap<QString, QString> &parameters,
        const bool post, const bool binary, std::unique_ptr<QHttpMultiPart> multipart)
{
    const auto kind = resourceKind(operation);
    const auto endpoint = m_profile ? m_profile->endpoint(operation) : std::nullopt;
    const bool methodMatches = kind && (binary ? (*kind == ResourceKind::BinaryRead)
        : post ? ((*kind == ResourceKind::JSONPost) || (*kind == ResourceKind::Command))
        : (*kind == ResourceKind::JSONRead));
    if ((m_state != State::Connected) || !endpoint || !methodMatches
        || ((operation == Operation::ParseMetadata) && !multipart)
        || !validResourceParameters(operation, parameters, *m_profile))
    {
        return rejectResource(tr("This operation is unavailable or contains invalid parameters."));
    }
    const quint64 id = ++m_nextCommandID;
    request(*endpoint, post, parameters, [this, id, binary, operation, allowEmpty = (*kind == ResourceKind::Command)](const Response &response)
    {
        receiveResource(id, response, binary, allowEmpty, operation);
    }, std::move(multipart));
    return id;
}

void Remote::Connection::receiveResource(const quint64 id, const Response &response,
        const bool binary, const bool allowEmpty, const Operation operation)
{
    const bool success = (response.status >= 200) && (response.status < 300);
    if (success)
    {
        if (binary && (response.status == 200) && !response.data.isEmpty())
        {
            emit binaryResourceReceived(id, response.data);
            return;
        }
        if (!binary && allowEmpty && response.data.trimmed().isEmpty()
            && ((response.status == 200) || (response.status == 204)))
        {
            emit resourceReceived(id, QJsonValue(QJsonValue::Null), response.status);
            return;
        }
        if (operation == Operation::FreeSpaceAtPath)
        {
            bool ok = false;
            const qint64 available = response.data.trimmed().toLongLong(&ok);
            if (ok)
            {
                emit resourceReceived(id, QJsonValue(available), response.status);
                return;
            }
        }
        else if (!binary)
        {
            QJsonParseError error;
            const QJsonDocument document = QJsonDocument::fromJson(response.data, &error);
            if ((error.error == QJsonParseError::NoError) && (document.isObject() || document.isArray()))
            {
                emit resourceReceived(id, document.isObject() ? QJsonValue(document.object())
                    : QJsonValue(document.array()), response.status);
                return;
            }
        }
    }
    const quint64 generation = m_generation;
    const Failure failure = response.failure();
    emit resourceFailed(id, failure, response.failureMessage(success
        ? tr("The server returned an invalid response. Refresh before repeating the request.")
        : tr("The remote request failed and was not retried. Refresh before repeating it.")));
    if (generation != m_generation)
        return;
    if (failure == Failure::TLSCertificate)
        fail(failure, response.failureMessage(success
            ? tr("The server returned an invalid response. Refresh before repeating the request.")
            : tr("The remote request failed and was not retried. Refresh before repeating it.")));
    else if (failure == Failure::Authentication)
        fail(failure, tr("The session has expired. Reconnect to authenticate."));
}

quint64 Remote::Connection::importRSSRules(const QByteArray &data)
{
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::RSSImportRules) : std::nullopt;
    const quint64 id = ++m_nextCommandID;
    if ((m_state != State::Connected) || !endpoint || !QJsonDocument::fromJson(data).isObject())
    {
        const quint64 generation = m_generation;
        QTimer::singleShot(0, this, [this, generation, id]
        {
            if (generation == m_generation)
                emit commandFailed(id, Failure::Unsupported, tr("RSS rule import is unavailable or the file is invalid."));
        });
        return id;
    }
    auto multipart = std::make_unique<QHttpMultiPart>(QHttpMultiPart::FormDataType);
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentDispositionHeader, u"form-data; name=\"rules\"; filename=\"rules.json\""_s);
    part.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    part.setBody(data);
    multipart->append(part);
    sendCommand(id, *endpoint, {}, {}, std::move(multipart));
    return id;
}

quint64 Remote::Connection::downloadTorrentFile(const QString &torrentID, const int fileIndex, const QString &localPath)
{
    const auto endpoint = m_profile ? m_profile->endpoint(Operation::TorrentDownloadFile) : std::nullopt;
    const QMap<QString, QString> parameters {{u"hash"_s, torrentID}, {u"file"_s, QString::number(fileIndex)}};
    if ((m_state != State::Connected) || !endpoint || localPath.isEmpty()
        || !validResourceParameters(Operation::TorrentDownloadFile, parameters, *m_profile))
        return rejectResource(tr("Downloading this remote file is unavailable."));

    // Keep an identified partial file across cancellation or transport failures.
    // The WebAPI does not guarantee HTTP Range support. Replaying and comparing
    // the saved prefix resumes local writes without ever appending unchecked data.
    const QString partialPath = localPath + u".qbitra-part";
    const QString identityPath = partialPath + u".json";
    auto lock = std::make_shared<QLockFile>(partialPath + u".lock");
    if (!lock->tryLock())
        return rejectResource(tr("This destination already has an active download."));
    const QJsonObject identity {{u"server"_s, serverUrl().toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment)},
        {u"hash"_s, torrentID}, {u"file"_s, fileIndex}};
    QFile identityFile(identityPath);
    if (QFileInfo::exists(partialPath))
    {
        if (!identityFile.open(QIODevice::ReadOnly)
            || QJsonDocument::fromJson(identityFile.readAll()).object() != identity)
            return rejectResource(tr("The partial download belongs to another file. Choose another destination."));
        identityFile.close();
    }
    QSaveFile identityOutput(identityPath);
    const QByteArray identityData = QJsonDocument(identity).toJson(QJsonDocument::Compact);
    if (!identityOutput.open(QIODevice::WriteOnly) || identityOutput.write(identityData) != identityData.size()
        || !identityOutput.commit())
        return rejectResource(tr("Cannot save the partial download information."));
    auto file = std::shared_ptr<QFile>(new QFile(partialPath), [partialPath, identityPath, lock](QFile *partial)
    {
        const bool wasOpen = partial->isOpen();
        partial->close();
        if (wasOpen && QFileInfo(partialPath).size() == 0)
        {
            QFile::remove(partialPath);
            QFile::remove(identityPath);
        }
        delete partial;
    });
    if (!file->open(QIODevice::ReadWrite))
        return rejectResource(tr("Cannot open the destination: %1").arg(file->errorString()));
    auto output = std::make_shared<QSaveFile>(localPath);
    if (!output->open(QIODevice::WriteOnly))
        return rejectResource(tr("Cannot open the destination: %1").arg(output->errorString()));
    const qint64 savedSize = file->size();
    const auto replayed = std::make_shared<qint64>(0);
    const quint64 id = ++m_nextCommandID;
    const quint64 generation = m_generation;
    const auto writeError = std::make_shared<QString>();
    auto *reply = request(*endpoint, false, parameters,
        [this, file, output, lock, partialPath, identityPath, id, generation, writeError, savedSize, replayed](const Response &response)
    {
        m_fileDownloads.remove(id);
        bool committed = false;
        if ((response.status == 200) && writeError->isEmpty() && (*replayed >= savedSize))
        {
            committed = file->flush() && output->commit();
            if (!committed)
                *writeError = tr("Cannot save the downloaded file: %1").arg(output->errorString());
        }
        file->close();
        if (committed)
        {
            QFile::remove(partialPath);
            QFile::remove(identityPath);
        }
        if (QFileInfo(partialPath).size() == 0)
        {
            QFile::remove(partialPath);
            QFile::remove(identityPath);
        }
        lock->unlock();
        if (committed)
        {
            emit fileDownloadFinished(id);
            return;
        }
        const Failure failure = response.failure();
        const QString message = !writeError->isEmpty() ? *writeError
            : response.failureMessage(tr("The remote file download did not complete. Retry the same destination to resume."));
        emit resourceFailed(id, failure, message);
        if (generation == m_generation && ((failure == Failure::Authentication) || (failure == Failure::TLSCertificate)))
            fail(failure, message);
    }, {}, [file, output, writeError, replayed, savedSize, this](QNetworkReply *reply)
    {
        const QByteArray data = reply->readAll();
        const qint64 compareSize = (std::min)(savedSize - *replayed, static_cast<qint64>(data.size()));
        if (compareSize > 0)
        {
            if (file->read(compareSize) != data.first(compareSize))
            {
                file->resize(0);
                *writeError = tr("The partial file does not match the server. Retry to download it again.");
                return false;
            }
            *replayed += compareSize;
        }
        const QByteArrayView remaining = QByteArrayView(data).sliced(compareSize);
        if (!remaining.isEmpty() && file->write(remaining.data(), remaining.size()) != remaining.size())
        {
            *writeError = tr("Cannot write the downloaded file: %1").arg(file->errorString());
            return false;
        }
        if (output->write(data) != data.size())
        {
            *writeError = tr("Cannot write the downloaded file: %1").arg(output->errorString());
            return false;
        }
        return true;
    });
    if (reply)
    {
        m_fileDownloads.insert(id, reply);
        connect(reply, &QObject::destroyed, this, [this, id] { m_fileDownloads.remove(id); });
        connect(reply, &QNetworkReply::downloadProgress, this, [this, id, generation](const qint64 received, const qint64 total)
        {
            if (generation == m_generation && m_fileDownloads.contains(id))
                emit fileDownloadProgress(id, received, total);
        });
    }
    return id;
}

void Remote::Connection::cancelFileDownload(const quint64 id)
{
    if (auto *reply = m_fileDownloads.take(id))
        reply->abort();
}

quint64 Remote::Connection::fetchTorrentMetadata(const QString &source, const QString &downloader)
{
    QMap<QString, QString> parameters {{u"source"_s, metadataSourceParameter(source, m_profile)}};
    if (!downloader.isEmpty())
        parameters.insert(u"downloader"_s, downloader);
    return postResource(Operation::FetchMetadata, parameters);
}

quint64 Remote::Connection::parseTorrentMetadata(const QString &localFile)
{
    if ((m_state != State::Connected) || !m_profile || !m_profile->supports(Feature::TorrentMetadata))
        return rejectResource(tr("Metadata preview is unavailable for this connection."));
    auto multipart = std::make_unique<QHttpMultiPart>(QHttpMultiPart::FormDataType);
    auto *file = new QFile(localFile, multipart.get());
    if (!QFileInfo(localFile).isFile() || !file->open(QIODevice::ReadOnly))
        return rejectResource(tr("Cannot read the local torrent file for metadata preview."));
    QString filename = QFileInfo(localFile).fileName();
    filename.replace(u'"', u'_').replace(u'\\', u'_').replace(u'\r', u'_').replace(u'\n', u'_').replace(u';', u'_');
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentDispositionHeader, u"form-data; name=\"torrents\"; filename=\"%1\""_s.arg(filename));
    part.setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-bittorrent"_s);
    part.setBodyDevice(file);
    multipart->append(part);
    return dispatchResource(Operation::ParseMetadata, {}, true, false, std::move(multipart));
}
