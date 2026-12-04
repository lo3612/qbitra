// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "torrentmetadata.h"

#include <limits>

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

using namespace Qt::Literals::StringLiterals;

QString Remote::normalizeTorrentSource(const QString &input)
{
    static const QRegularExpression hexV1 {u"\\A[0-9A-Fa-f]{40}\\z"_s};
    static const QRegularExpression base32V1 {u"\\A[A-Za-z2-7]{32}\\z"_s};
    static const QRegularExpression hexV2 {u"\\A[0-9A-Fa-f]{64}\\z"_s};
    if (hexV1.match(input).hasMatch())
        return u"magnet:?xt=urn:btih:"_s + input.toLower();
    if (base32V1.match(input).hasMatch())
        return u"magnet:?xt=urn:btih:"_s + input.toUpper();
    // v2 torrent support depends on the server's libtorrent build as well as its version.
    if (hexV2.match(input).hasMatch())
        return u"magnet:?xt=urn:btmh:1220"_s + input.toLower();
    const QUrl url(input, QUrl::StrictMode);
    if (!url.isValid())
        return {};
    if (((url.scheme() == u"http") || (url.scheme() == u"https")) && !url.host().isEmpty())
        return input;
    if ((url.scheme() == u"magnet") && !QUrlQuery(url).queryItemValue(u"xt"_s).isEmpty())
        return input;
    return {};
}

namespace
{
    std::optional<qint64> nonnegativeInteger(const QJsonValue &value)
    {
        if (!value.isDouble())
            return std::nullopt;
        const qint64 integer = value.toInteger(-1);
        if ((integer < 0) || (QJsonValue(integer) != value))
            return std::nullopt;
        return integer;
    }
}

std::optional<Remote::TorrentMetadata> Remote::TorrentMetadata::fromResponse(const QJsonValue &value, const bool uploadedFile)
{
    QJsonObject metadata;
    if (uploadedFile && value.isArray())
    {
        const QJsonArray array = value.toArray();
        if ((array.size() != 1) || !array.first().isObject())
            return std::nullopt;
        metadata = array.first().toObject();
    }
    else if (uploadedFile && value.isObject())
    {
        const QJsonObject object = value.toObject();
        if ((object.size() != 1) || !object.constBegin().value().isObject())
            return std::nullopt;
        metadata = object.constBegin().value().toObject();
    }
    else if (value.isObject())
        metadata = value.toObject();
    else
        return std::nullopt;

    static const QRegularExpression hashV1 {u"\\A[0-9a-fA-F]{40}\\z"_s};
    static const QRegularExpression hashV2 {u"\\A[0-9a-fA-F]{64}\\z"_s};
    TorrentMetadata result;
    for (const QString &key : {u"infohash_v1"_s, u"infohash_v2"_s})
    {
        if (metadata.contains(key) && !metadata.value(key).isString())
            return std::nullopt;
    }
    result.infoHashV1 = metadata.value(u"infohash_v1"_s).toString();
    result.infoHashV2 = metadata.value(u"infohash_v2"_s).toString();
    if ((!result.infoHashV1.isEmpty() && !hashV1.match(result.infoHashV1).hasMatch())
        || (!result.infoHashV2.isEmpty() && !hashV2.match(result.infoHashV2).hasMatch())
        || (result.infoHashV1.isEmpty() && result.infoHashV2.isEmpty()))
        return std::nullopt;
    if (!metadata.value(u"info"_s).isObject())
        return std::nullopt;
    const QJsonObject info = metadata.value(u"info"_s).toObject();
    if (!info.value(u"name"_s).isString() || !info.value(u"files"_s).isArray())
        return std::nullopt;
    result.name = info.value(u"name"_s).toString();
    result.comment = metadata.value(u"comment"_s).toString();
    result.creationDate = nonnegativeInteger(metadata.value(u"creation_date"_s)).value_or(0);
    const auto total = nonnegativeInteger(info.value(u"length"_s));
    if (!total)
        return std::nullopt;
    result.totalSize = *total;
    qint64 filesSize = 0;
    const QJsonArray files = info.value(u"files"_s).toArray();
    if (files.isEmpty())
        return std::nullopt;
    for (const QJsonValue &fileValue : files)
    {
        if (!fileValue.isObject())
            return std::nullopt;
        const QJsonObject file = fileValue.toObject();
        const auto size = nonnegativeInteger(file.value(u"length"_s));
        if (!file.value(u"path"_s).isString() || !size
            || (*size > ((std::numeric_limits<qint64>::max)() - filesSize)))
            return std::nullopt;
        filesSize += *size;
        result.files.append({file.value(u"path"_s).toString(), *size});
    }
    if (filesSize != result.totalSize)
        return std::nullopt;
    return result;
}
