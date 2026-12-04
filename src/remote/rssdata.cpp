// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "rssdata.h"

#include <algorithm>
#include <functional>
#include <utility>

#include <QDateTime>
#include <QJsonArray>

using namespace Qt::Literals::StringLiterals;

QString Remote::RSSData::joinPath(const QString &parent, const QString &name)
{
    return parent.isEmpty() ? name : (parent + u'\\' + name);
}

bool Remote::RSSData::validPath(const QString &path)
{
    return !path.isEmpty() && !path.startsWith(u'\\') && !path.endsWith(u'\\')
        && !path.contains(u"\\\\") && !path.contains(QChar::Null)
        && !path.contains(u'\r') && !path.contains(u'\n');
}

std::optional<Remote::RSSData> Remote::RSSData::fromJSON(const QJsonObject &value)
{
    RSSData result;
    result.raw = value;
    int itemCount = 0;
    const std::function<bool(const QJsonObject &, const QString &, int)> readFolder
        = [&result, &itemCount, &readFolder](const QJsonObject &folder, const QString &parent, const int depth)
    {
        if (depth > 64)
            return false;
        for (auto it = folder.begin(); it != folder.end(); ++it)
        {
            if (++itemCount > 10000 || !it.value().isObject() || it.key().contains(u'\\') || it.key().isEmpty())
                return false;
            const QString path = joinPath(parent, it.key());
            if (!validPath(path))
                return false;
            const QJsonObject object = it.value().toObject();
            if (object.value(u"url"_s).isString())
            {
                const QJsonValue articles = object.value(u"articles"_s);
                const QJsonValue interval = object.value(u"refreshInterval"_s);
                if (object.value(u"url"_s).toString().isEmpty() || !articles.isArray()
                    || (!interval.isUndefined() && (interval.toInteger(-1) < 0))
                    || (object.contains(u"isLoading"_s) && !object.value(u"isLoading"_s).isBool())
                    || (object.contains(u"hasError"_s) && !object.value(u"hasError"_s).isBool()))
                {
                    return false;
                }
                RSSFeed feed {object.value(u"url"_s).toString(),
                    object.value(u"isLoading"_s).toBool(), object.value(u"hasError"_s).toBool(), {},
                    interval.toInteger()};
                for (const QJsonValue &article : articles.toArray())
                {
                    if (!article.isObject())
                        return false;
                    feed.articles.append(article.toObject());
                }
                result.feeds.insert(path, feed);
            }
            else
            {
                result.folders.append(path);
                if (!readFolder(object, path, depth + 1))
                    return false;
            }
        }
        return true;
    };
    if (!readFolder(value, {}, 0))
        return std::nullopt;
    return result;
}

bool Remote::RSSData::contains(const QString &path) const
{
    return path.isEmpty() || folders.contains(path) || feeds.contains(path);
}

QList<QJsonObject> Remote::RSSData::articles(const QString &path) const
{
    return articles(QStringList {path});
}

QList<QJsonObject> Remote::RSSData::articles(const QStringList &paths) const
{
    struct DatedArticle
    {
        QJsonObject article;
        QDateTime date;
        QString feedPath;
        QString id;
    };
    QList<DatedArticle> dated;
    for (auto it = feeds.begin(); it != feeds.end(); ++it)
    {
        if (std::any_of(paths.cbegin(), paths.cend(), [&it](const QString &path)
            { return path.isEmpty() || (it.key() == path) || it.key().startsWith(path + u'\\'); }))
        {
            for (QJsonObject article : it->articles)
            {
                article.insert(u"_qbitraFeedPath"_s, it.key());
                dated.append({article, QDateTime::fromString(article.value(u"date"_s).toString(), Qt::RFC2822Date),
                    it.key(), article.value(u"id"_s).toString()});
            }
        }
    }
    // Parse dates once, then sort the complete selection across all feeds.
    std::stable_sort(dated.begin(), dated.end(), [](const DatedArticle &left, const DatedArticle &right)
    {
        if (left.date.isValid() != right.date.isValid())
            return left.date.isValid();
        if (left.date != right.date)
            return left.date > right.date;
        if (left.feedPath != right.feedPath)
            return left.feedPath < right.feedPath;
        return left.id < right.id;
    });
    QList<QJsonObject> result;
    result.reserve(dated.size());
    for (const DatedArticle &entry : std::as_const(dated))
        result.append(entry.article);
    return result;
}
