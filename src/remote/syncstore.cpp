// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "syncstore.h"

#include <QJsonArray>
#include <QSet>

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool isStringArray(const QJsonValue &value)
    {
        if (!value.isArray())
            return false;
        const QJsonArray items = value.toArray();
        for (const QJsonValue &item : items)
        {
            if (!item.isString())
                return false;
        }
        return true;
    }

    void merge(QJsonObject &target, const QJsonObject &patch)
    {
        // A complete snapshot can share Qt's JSON storage directly. Preserve
        // fields omitted by partial updates, including unknown server fields.
        if (patch.size() >= target.size())
        {
            bool complete = true;
            for (auto it = target.constBegin(); it != target.constEnd(); ++it)
            {
                if (!patch.contains(it.key()))
                {
                    complete = false;
                    break;
                }
            }
            if (complete)
            {
                target = patch;
                return;
            }
        }
        for (auto it = patch.begin(); it != patch.end(); ++it)
            target.insert(it.key(), it.value());
    }
}

Remote::SyncStore::SyncStore(QObject *parent)
    : QObject {parent}
{
}

int Remote::SyncStore::responseId() const
{
    return m_responseId;
}

const QHash<QString, QJsonObject> &Remote::SyncStore::torrents() const
{
    return m_torrents;
}

const QJsonObject &Remote::SyncStore::serverState() const
{
    return m_serverState;
}

const QJsonObject &Remote::SyncStore::categories() const
{
    return m_categories;
}

const QStringList &Remote::SyncStore::tags() const
{
    return m_tags;
}

const QJsonObject &Remote::SyncStore::trackers() const
{
    return m_trackers;
}

bool Remote::SyncStore::hasTrackerMap() const
{
    return m_hasTrackerMap;
}

bool Remote::SyncStore::apply(const QJsonObject &response)
{
    if (response.contains(u"labels"_s) || response.contains(u"labels_removed"_s))
    {
        QJsonObject normalized = response;
        if (!normalized.contains(u"categories"_s) && normalized.contains(u"labels"_s))
            normalized.insert(u"categories"_s, normalized.value(u"labels"_s));
        if (!normalized.contains(u"categories_removed"_s) && normalized.contains(u"labels_removed"_s))
            normalized.insert(u"categories_removed"_s, normalized.value(u"labels_removed"_s));
        normalized.remove(u"labels"_s);
        normalized.remove(u"labels_removed"_s);
        return apply(normalized);
    }
    const QJsonValue rid = response.value(u"rid"_s);
    const int responseId = rid.toInt(-1);
    if (!rid.isDouble() || (responseId < 0) || (rid.toDouble() != responseId))
        return false;
    const QJsonValue fullUpdateValue = response.value(u"full_update"_s);
    if (!fullUpdateValue.isUndefined() && !fullUpdateValue.isBool())
        return false;
    const bool fullUpdate = fullUpdateValue.toBool();
    if (!m_hasFullUpdate && !fullUpdate)
        return false;

    const QJsonValue torrentValue = response.value(u"torrents"_s);
    if (!torrentValue.isUndefined() && !torrentValue.isObject())
        return false;
    const QJsonObject incoming = torrentValue.toObject();
    for (auto it = incoming.begin(); it != incoming.end(); ++it)
    {
        if (!it.value().isObject())
            return false;
    }

    // Validate every known collection before a full update can clear any state.
    // Unknown fields inside snapshots and patches remain forward-compatible.
    for (const QString &field : {u"torrents_removed"_s, u"trackers_removed"_s,
        u"categories_removed"_s, u"tags"_s, u"tags_removed"_s})
    {
        const QJsonValue value = response.value(field);
        if (!value.isUndefined() && !isStringArray(value))
            return false;
    }
    const QJsonValue serverStateValue = response.value(u"server_state"_s);
    if (!serverStateValue.isUndefined() && !serverStateValue.isObject())
        return false;
    const QJsonValue trackerValue = response.value(u"trackers"_s);
    if (!trackerValue.isUndefined() && !trackerValue.isObject())
        return false;
    const QJsonObject incomingTrackers = trackerValue.toObject();
    for (auto it = incomingTrackers.begin(); it != incomingTrackers.end(); ++it)
    {
        if (!isStringArray(it.value()))
            return false;
    }
    const QJsonValue categoryValue = response.value(u"categories"_s);
    if (categoryValue.isArray())
    {
        if (!isStringArray(categoryValue))
            return false;
    }
    else if (!categoryValue.isUndefined())
    {
        if (!categoryValue.isObject())
            return false;
        const QJsonObject categories = categoryValue.toObject();
        for (auto it = categories.begin(); it != categories.end(); ++it)
        {
            if (!it.value().isObject())
                return false;
        }
    }

    QStringList removed;
    if (fullUpdate)
    {
        for (auto it = m_torrents.cbegin(); it != m_torrents.cend(); ++it)
        {
            if (!incoming.contains(it.key()))
                removed.append(it.key());
        }
        m_torrents.clear();
        m_serverState = {};
        m_categories = {};
        m_tags.clear();
        m_trackers = {};
        m_hasTrackerMap = false;
        m_hasFullUpdate = true;
    }

    QStringList updated;
    for (auto it = incoming.begin(); it != incoming.end(); ++it)
    {
        QJsonObject torrent = it.value().toObject();
        if (!torrent.contains(u"category"_s) && torrent.value(u"label"_s).isString())
            torrent.insert(u"category"_s, torrent.take(u"label"_s));
        merge(m_torrents[it.key()], torrent);
        updated.append(it.key());
    }
    QSet<QString> removedTorrents;
    for (const QJsonValue &id : response.value(u"torrents_removed"_s).toArray())
    {
        const QString torrentID = id.toString();
        removedTorrents.insert(torrentID);
        if (m_torrents.remove(torrentID))
            removed.append(torrentID);
    }
    if (!removedTorrents.isEmpty())
        updated.removeIf([&removedTorrents](const QString &id) { return removedTorrents.contains(id); });
    merge(m_serverState, serverStateValue.toObject());
    merge(m_trackers, incomingTrackers);
    m_hasTrackerMap |= trackerValue.isObject();
    for (const QJsonValue &tracker : response.value(u"trackers_removed"_s).toArray())
        m_trackers.remove(tracker.toString());

    if (categoryValue.isObject())
    {
        const QJsonObject patch = categoryValue.toObject();
        for (auto it = patch.begin(); it != patch.end(); ++it)
        {
            QJsonObject category = m_categories.value(it.key()).toObject();
            QJsonObject options = it.value().toObject();
            // 4.4.0 published the category save path under the storage key.
            if (!options.contains(u"savePath"_s) && options.value(u"save_path"_s).isString())
                options.insert(u"savePath"_s, options.take(u"save_path"_s));
            merge(category, options);
            m_categories.insert(it.key(), category);
        }
    }
    else if (categoryValue.isArray())
    {
        // Legacy and early v2 represent categories as names, without save paths.
        for (const QJsonValue &category : categoryValue.toArray())
            m_categories.insert(category.toString(), QJsonObject());
    }
    for (const QJsonValue &category : response.value(u"categories_removed"_s).toArray())
        m_categories.remove(category.toString());
    const QJsonArray incomingTags = response.value(u"tags"_s).toArray();
    if (!incomingTags.isEmpty())
    {
        QSet<QString> tagMembership(m_tags.cbegin(), m_tags.cend());
        for (const QJsonValue &tag : incomingTags)
        {
            const QString name = tag.toString();
            if (!tagMembership.contains(name))
            {
                tagMembership.insert(name);
                m_tags.append(name);
            }
        }
    }
    QSet<QString> removedTags;
    for (const QJsonValue &tag : response.value(u"tags_removed"_s).toArray())
        removedTags.insert(tag.toString());
    if (!removedTags.isEmpty())
        m_tags.removeIf([&removedTags](const QString &tag) { return removedTags.contains(tag); });

    m_responseId = responseId;
    emit changed(updated, removed);
    return true;
}

void Remote::SyncStore::invalidateCursor()
{
    m_responseId = 0;
    m_hasFullUpdate = false;
}

void Remote::SyncStore::reset()
{
    const QStringList removed = m_torrents.keys();
    m_responseId = 0;
    m_hasFullUpdate = false;
    m_torrents.clear();
    m_serverState = {};
    m_categories = {};
    m_tags.clear();
    m_trackers = {};
    m_hasTrackerMap = false;
    emit changed({}, removed);
}
