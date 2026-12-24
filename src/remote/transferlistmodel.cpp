// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "transferlistmodel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include <QCoreApplication>
#include <QDateTime>
#include <QIcon>
#include <QLocale>
#include <QTimer>

#include "syncstore.h"
#include "appearance.h"
#include "localization.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr int LAST_ACTIVITY_REFRESH_INTERVAL_MS = 60000;

    // Order is the official 5.3.0 TransferListColumns contract.
    const std::array<const char *, TransferListColumns::NB_COLUMNS> FIELDS {
        "priority", "name", "size", "total_size", "progress", "state", "num_seeds", "num_leechs",
        "dlspeed", "upspeed", "eta", "ratio", "popularity", "category", "tags", "added_on",
        "completion_on", "tracker", "dl_limit", "up_limit", "downloaded", "uploaded",
        "downloaded_session", "uploaded_session", "amount_left", "time_active", "save_path",
        "completed", "max_ratio", "seen_complete", "last_activity", "availability", "download_path",
        "infohash_v1", "infohash_v2", "reannounce", "private", "creation_date"
    };

    const std::array<const char *, TransferListColumns::NB_COLUMNS> HEADERS {
        "#", "Name", "Size", "Total Size", "Progress", "Status", "Seeds", "Peers", "Down Speed",
        "Up Speed", "ETA", "Ratio", "Popularity", "Category", "Tags", "Added On", "Completed On",
        "Tracker", "Down Limit", "Up Limit", "Downloaded", "Uploaded", "Session Downloaded",
        "Session Uploaded", "Remaining", "Time Active", "Save Path", "Completed", "Ratio Limit",
        "Last Seen Complete", "Last Activity", "Availability", "Incomplete Save Path", "Info Hash v1",
        "Info Hash v2", "Reannounce In", "Private", "Created On"
    };

    bool isRightAligned(const int column)
    {
        using C = TransferListColumns;
        return (column == C::TR_QUEUE_POSITION) || (column == C::TR_SIZE) || (column == C::TR_TOTAL_SIZE)
            || ((column >= C::TR_SEEDS) && (column <= C::TR_POPULARITY))
            || ((column >= C::TR_DLLIMIT) && (column <= C::TR_AMOUNT_LEFT))
            || (column == C::TR_COMPLETED) || (column == C::TR_RATIO_LIMIT) || (column == C::TR_LAST_ACTIVITY)
            || (column == C::TR_AVAILABILITY) || (column == C::TR_REANNOUNCE);
    }

    QString stateText(const QString &state)
    {
        static const QHash<QString, const char *> texts {
            {u"downloading"_s, "Downloading"}, {u"stalledDL"_s, "Stalled"},
            {u"metaDL"_s, "Downloading metadata"}, {u"forcedMetaDL"_s, "[F] Downloading metadata"},
            {u"forcedDL"_s, "[F] Downloading"}, {u"uploading"_s, "Seeding"},
            {u"stalledUP"_s, "Seeding"}, {u"forcedUP"_s, "[F] Seeding"},
            {u"queuedDL"_s, "Queued"}, {u"queuedUP"_s, "Queued"},
            {u"checkingDL"_s, "Checking"}, {u"checkingUP"_s, "Checking"},
            {u"checkingResumeData"_s, "Checking resume data"}, {u"stoppedDL"_s, "Stopped"},
            {u"stoppedUP"_s, "Completed"}, {u"moving"_s, "Moving"},
            {u"missingFiles"_s, "Missing Files"}, {u"error"_s, "Errored"}
        };
        return QCoreApplication::translate("TransferListModel", texts.value(state, "Unknown"));
    }

    QString stateIcon(const QString &state)
    {
        if ((state == u"downloading") || (state == u"forcedDL") || (state == u"metaDL") || (state == u"forcedMetaDL"))
            return u"downloading"_s;
        if (state == u"stalledDL") return u"stalledDL"_s;
        if (state == u"stalledUP") return u"stalledUP"_s;
        if ((state == u"uploading") || (state == u"forcedUP")) return u"upload"_s;
        if (state == u"stoppedDL") return u"stopped"_s;
        if (state == u"stoppedUP") return u"checked-completed"_s;
        if (state.startsWith(u"queued")) return u"queued"_s;
        if (state.startsWith(u"checking")) return u"force-recheck"_s;
        if (state == u"moving") return u"set-location"_s;
        return u"error"_s;
    }

    quint64 changedColumnMask(const QJsonObject &previous, const QJsonObject &current)
    {
        // State affects all columns. Avoid comparing every field first when
        // a batch operation changes the state of thousands of tasks.
        if (previous.value(u"state"_s) != current.value(u"state"_s))
            return (quint64 {1} << TransferListColumns::NB_COLUMNS) - 1;
        quint64 columns = 0;
        for (int column = 0; column < TransferListColumns::NB_COLUMNS; ++column)
        {
            if (previous.value(QLatin1StringView(FIELDS.at(column))) != current.value(QLatin1StringView(FIELDS.at(column))))
                columns |= (quint64 {1} << column);
        }

        const auto changed = [&previous, &current](const QLatin1StringView field)
        {
            return previous.value(field) != current.value(field);
        };
        // The connected totals are displayed alongside seed/peer counts, while
        // seeding time is included in the elapsed-time label.
        if (changed(QLatin1StringView("num_complete")))
            columns |= (quint64 {1} << TransferListColumns::TR_SEEDS);
        if (changed(QLatin1StringView("num_incomplete")))
            columns |= (quint64 {1} << TransferListColumns::TR_PEERS);
        if (changed(QLatin1StringView("seeding_time")))
            columns |= (quint64 {1} << TransferListColumns::TR_TIME_ELAPSED);

        // Filter predicates read the complete torrent object from column zero.
        for (const QLatin1StringView field : {QLatin1StringView("category"), QLatin1StringView("tags"),
                 QLatin1StringView("tracker"), QLatin1StringView("has_tracker_error"),
                 QLatin1StringView("has_other_announce_error"), QLatin1StringView("has_tracker_warning")})
        {
            if (changed(field))
            {
                columns |= (quint64 {1} << TransferListColumns::TR_NAME);
                break;
            }
        }

        // Preserve TorrentObjectRole notifications for fields that have no
        // visible table column.
        return (columns == 0) ? (quint64 {1} << TransferListColumns::TR_NAME) : columns;
    }
}

Remote::TransferListModel::TransferListModel(const SyncStore *store, QObject *parent, Clock clock)
    : QAbstractTableModel(parent)
    , m_store {store}
    , m_clock {std::move(clock)}
{
    connect(store, &SyncStore::changed, this, &TransferListModel::update);
    const auto refreshTheme = [this]
    {
        m_stateIcons.clear();
        if (rowCount() > 0)
            emit dataChanged(index(0, 0), index(rowCount() - 1, NB_COLUMNS - 1),
                {Qt::DecorationRole, Qt::ForegroundRole});
    };
    connect(UIThemeManager::instance(), &UIThemeManager::themeChanged, this, refreshTheme);
    connect(UIThemeManager::instance(), &UIThemeManager::colorModeChanged, this, refreshTheme);
    update(store->torrents().keys(), {});

    auto *lastActivityTimer = new QTimer(this);
    lastActivityTimer->setObjectName(u"lastActivityRefreshTimer"_s);
    lastActivityTimer->setTimerType(Qt::VeryCoarseTimer);
    lastActivityTimer->setInterval(LAST_ACTIVITY_REFRESH_INTERVAL_MS);
    connect(lastActivityTimer, &QTimer::timeout, this, &TransferListModel::refreshLastActivity);
    lastActivityTimer->start();
}

int Remote::TransferListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int Remote::TransferListModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : NB_COLUMNS;
}

QModelIndex Remote::TransferListModel::indexForID(const QString &id, const int column) const
{
    const auto it = m_rowIndex.constFind(id);
    return (it == m_rowIndex.cend()) ? QModelIndex() : index(it.value(), column);
}

QJsonObject Remote::TransferListModel::torrent(const QString &id) const
{
    return m_torrents.value(id);
}

QString Remote::TransferListModel::normalizedState(const QJsonObject &torrent)
{
    const QString state = torrent.value(u"state"_s).toString();
    if (state == u"pausedDL") return u"stoppedDL"_s;
    if (state == u"pausedUP") return u"stoppedUP"_s;
    return state;
}

void Remote::TransferListModel::rebuildRowIndex()
{
    m_rowIndex.clear();
    for (int row = 0; row < rowCount(); ++row)
        m_rowIndex.insert(m_rows.at(row), row);
}

void Remote::TransferListModel::update(const QStringList &updated, const QStringList &removed)
{
    emit synchronizationStarted();
    QList<int> removedRows;
    for (const QString &id : removed)
    {
        if (m_rowIndex.contains(id))
            removedRows.append(m_rowIndex.value(id));
    }
    std::sort(removedRows.begin(), removedRows.end(), std::greater<int>());
    removedRows.erase(std::unique(removedRows.begin(), removedRows.end()), removedRows.end());
    bool filtersChanged = !removedRows.isEmpty();
    for (qsizetype i = 0; i < removedRows.size();)
    {
        const int last = removedRows.at(i++);
        int first = last;
        while ((i < removedRows.size()) && (removedRows.at(i) == first - 1))
            first = removedRows.at(i++);
        beginRemoveRows({}, first, last);
        for (int row = last; row >= first; --row)
        {
            m_lastActivityLabels.remove(m_rows.at(row));
            m_torrents.remove(m_rows.at(row));
        }
        m_rows.remove(first, last - first + 1);
        // Maintain the ID lookup before endRemoveRows exposes the new indexes.
        rebuildRowIndex();
        endRemoveRows();
    }

    QStringList added;
    QHash<int, quint64> changedRows;
    for (const QString &id : updated)
    {
        const auto it = m_store->torrents().constFind(id);
        if (it == m_store->torrents().cend())
            continue;
        if (!m_rowIndex.contains(id))
        {
            added.append(id);
            filtersChanged = true;
        }
        else if (m_torrents.value(id) != it.value())
        {
            const QJsonObject previous = m_torrents.value(id);
            const auto active = [](const QJsonObject &torrent)
            {
                return (torrent.value(u"dlspeed"_s).toDouble() > 0)
                    || (torrent.value(u"upspeed"_s).toDouble() > 0);
            };
            const bool activityChanged = active(previous) != active(it.value());
            if (!filtersChanged)
            {
                filtersChanged = activityChanged;
                for (const char *field : {"state", "category", "tags", "tracker", "has_tracker_error",
                        "has_other_announce_error", "has_tracker_warning"})
                {
                    if (previous.value(QLatin1StringView(field)) != it.value().value(QLatin1StringView(field)))
                    {
                        filtersChanged = true;
                        break;
                    }
                }
            }
            m_torrents.insert(id, it.value());
            quint64 columns = changedColumnMask(previous, it.value());
            if (activityChanged)
                columns |= (quint64 {1} << TransferListColumns::TR_NAME);
            if (columns & (quint64 {1} << TR_LAST_ACTIVITY))
                m_lastActivityLabels.insert(id, displayValue(it.value(), TR_LAST_ACTIVITY));
            changedRows[m_rowIndex.value(id)] |= columns;
        }
    }
    // Publish only the affected columns, grouping equal updates across adjacent
    // rows so polling does not repaint every cell in the visible table.
    QList<int> rows = changedRows.keys();
    std::sort(rows.begin(), rows.end());
    for (qsizetype i = 0; i < rows.size();)
    {
        const int first = rows.at(i++);
        int last = first;
        quint64 columns = changedRows.value(first);
        while ((i < rows.size()) && (rows.at(i) == last + 1))
        {
            last = rows.at(i++);
            columns |= changedRows.value(last);
        }
        int firstColumn = 0;
        while ((firstColumn < NB_COLUMNS) && !(columns & (quint64 {1} << firstColumn)))
            ++firstColumn;
        int lastColumn = NB_COLUMNS - 1;
        while ((lastColumn > firstColumn) && !(columns & (quint64 {1} << lastColumn)))
            --lastColumn;
        emit dataChanged(index(first, firstColumn), index(last, lastColumn));
    }
    added.removeDuplicates();
    added.sort();
    if (!added.isEmpty())
    {
        const int first = rowCount();
        beginInsertRows({}, first, first + static_cast<int>(added.size()) - 1);
        for (const QString &id : added)
        {
            m_rowIndex.insert(id, rowCount());
            m_rows.append(id);
            m_torrents.insert(id, m_store->torrents().value(id));
            m_lastActivityLabels.insert(id, displayValue(m_torrents.value(id), TR_LAST_ACTIVITY));
        }
        endInsertRows();
    }
    emit synchronizationFinished(filtersChanged);
}

void Remote::TransferListModel::refreshLastActivity()
{
    // Relative labels can change while the server timestamp stays unchanged.
    // Check once a minute and only notify the affected column and row ranges.
    QList<int> changedRows;
    for (int row = 0; row < rowCount(); ++row)
    {
        const QString &id = m_rows.at(row);
        const QString label = displayValue(m_torrents.value(id), TR_LAST_ACTIVITY);
        if (m_lastActivityLabels.value(id) != label)
        {
            m_lastActivityLabels.insert(id, label);
            changedRows.append(row);
        }
    }
    for (qsizetype i = 0; i < changedRows.size();)
    {
        const int first = changedRows.at(i++);
        int last = first;
        while ((i < changedRows.size()) && (changedRows.at(i) == last + 1))
            last = changedRows.at(i++);
        emit dataChanged(index(first, TR_LAST_ACTIVITY), index(last, TR_LAST_ACTIVITY),
            {Qt::DisplayRole, Qt::ToolTipRole, UnderlyingDataRole, AdditionalUnderlyingDataRole});
    }
}

QVariant Remote::TransferListModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    if ((orientation == Qt::Horizontal) && (section >= 0) && (section < NB_COLUMNS))
    {
        if (role == Qt::DisplayRole)
            return QCoreApplication::translate("TransferListModel", HEADERS.at(section));
        if (role == Qt::TextAlignmentRole)
            return QVariant::fromValue((isRightAligned(section) ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    }
    return QAbstractTableModel::headerData(section, orientation, role);
}

QVariant Remote::TransferListModel::value(const QJsonObject &torrent, const int column, const bool additional) const
{
    if ((column < 0) || (column >= NB_COLUMNS))
        return {};
    if (column == TR_STATUS)
    {
        const QString state = normalizedState(torrent);
        if (!additional)
            return state;
        return !state.isEmpty() && (state != u"unknown") && (state != u"error") && (state != u"stoppedDL");
    }
    const QJsonValue field = torrent.value(QLatin1StringView(FIELDS.at(column)));
    if (field.isNull() || field.isUndefined())
        return {};
    if (column == TR_PROGRESS)
        return field.isDouble() ? QVariant(field.toDouble() * 100) : QVariant();
    if (column == TR_LAST_ACTIVITY)
    {
        const qint64 now = m_clock ? m_clock() : QDateTime::currentSecsSinceEpoch();
        return (field.toDouble() > 0) ? QVariant(std::max<qint64>(0, now - field.toInteger())) : QVariant(qint64(-1));
    }
    if (additional && ((column == TR_SEEDS) || (column == TR_PEERS)))
        return torrent.value((column == TR_SEEDS) ? u"num_complete"_s : u"num_incomplete"_s).toVariant();
    return field.toVariant();
}

QString Remote::TransferListModel::friendlyUnit(double bytes, const bool speed)
{
    if (!std::isfinite(bytes) || (bytes < 0))
        return QCoreApplication::translate("TransferListModel", "N/A");
    const std::array<const char *, 7> units {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    size_t unit = 0;
    while ((bytes >= 1024) && (unit + 1 < units.size()))
    {
        bytes /= 1024;
        ++unit;
    }
    const int precision = (unit == 0) ? 0 : (unit <= 2) ? 1 : (unit == 3) ? 2 : 3;
    return Remote::numberDateLocale().toString(bytes, 'f', precision) + QChar::Nbsp + QLatin1StringView(units.at(unit))
        + (speed ? u"/s"_s : QString());
}

QString Remote::TransferListModel::duration(const qint64 seconds, const qint64 maximum)
{
    if ((seconds < 0) || ((maximum >= 0) && (seconds >= maximum)))
        return u"∞"_s;
    if (seconds == 0)
        return u"0"_s;
    if (seconds < 60)
        return QCoreApplication::translate("misc", "< 1m", "< 1 minute");
    if (seconds < 3600)
        return QCoreApplication::translate("misc", "%1m", "minutes").arg(seconds / 60);
    if (seconds < 86400)
        return QCoreApplication::translate("misc", "%1h %2m", "hours and minutes").arg(seconds / 3600).arg((seconds % 3600) / 60);
    if (seconds < 31536000)
        return QCoreApplication::translate("misc", "%1d %2h", "days and hours").arg(seconds / 86400).arg((seconds % 86400) / 3600);
    return QCoreApplication::translate("misc", "%1y %2d", "years and days").arg(seconds / 31536000).arg((seconds % 31536000) / 86400);
}

QString Remote::TransferListModel::displayValue(const QJsonObject &torrent, const int column) const
{
    const QVariant raw = value(torrent, column);
    if (!raw.isValid())
        return QCoreApplication::translate("TransferListModel", "N/A");
    const double number = raw.toDouble();
    switch (column)
    {
    case TR_STATUS: return stateText(raw.toString());
    // WebAPI priority is already one-based; unlike the local engine's queuePosition.
    case TR_QUEUE_POSITION: return (number > 0) ? QString::number(raw.toLongLong()) : u"*"_s;
    case TR_PROGRESS: return (number >= 100) ? u"100%"_s : Remote::numberDateLocale().toString(number, 'f', 1) + u'%';
    case TR_SIZE:
    case TR_TOTAL_SIZE:
    case TR_AMOUNT_DOWNLOADED:
    case TR_AMOUNT_UPLOADED:
    case TR_AMOUNT_DOWNLOADED_SESSION:
    case TR_AMOUNT_UPLOADED_SESSION:
    case TR_AMOUNT_LEFT:
    case TR_COMPLETED:
        return friendlyUnit(number);
    case TR_DLSPEED:
    case TR_UPSPEED:
        return friendlyUnit(number, true);
    case TR_DLLIMIT:
    case TR_UPLIMIT:
        return (number > 0) ? friendlyUnit(number, true) : u"∞"_s;
    case TR_RATIO:
    case TR_RATIO_LIMIT:
    case TR_POPULARITY:
        return (number < 0) ? u"∞"_s : Remote::numberDateLocale().toString(number, 'f', 2);
    case TR_AVAILABILITY:
        return (number < 0) ? tr("N/A") : Remote::numberDateLocale().toString(number, 'f', 3);
    case TR_SEEDS:
    case TR_PEERS:
        {
            const QVariant total = value(torrent, column, true);
            return u"%1 (%2)"_s.arg(raw.toString(), total.isValid() ? total.toString() : tr("N/A"));
        }
    case TR_ADD_DATE:
    case TR_SEED_DATE:
    case TR_SEEN_COMPLETE_DATE:
    case TR_CREATE_DATE:
        return (number > 0) ? Remote::numberDateLocale().toString(QDateTime::fromSecsSinceEpoch(raw.toLongLong()), QLocale::ShortFormat) : tr("N/A");
    case TR_LAST_ACTIVITY:
        return (number >= 0) ? tr("%1 ago").arg(duration(std::max<qint64>(1, raw.toLongLong()))) : tr("N/A");
    case TR_TIME_ELAPSED:
        {
            const qint64 seeded = torrent.value(u"seeding_time"_s).toInteger();
            return (seeded > 0) ? tr("%1 (seeded for %2)").arg(duration(raw.toLongLong()), duration(seeded)) : duration(raw.toLongLong());
        }
    case TR_ETA:
        return duration(raw.toLongLong(), 8640000);
    case TR_REANNOUNCE:
        return duration(raw.toLongLong());
    case TR_PRIVATE:
        return raw.toBool() ? tr("Yes") : tr("No");
    default:
        return raw.toString();
    }
}

void Remote::TransferListModel::setStateColorsEnabled(const bool enabled)
{
    if (m_stateColorsEnabled == enabled)
        return;
    m_stateColorsEnabled = enabled;
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::ForegroundRole});
}

void Remote::TransferListModel::setHideZeroMode(const int mode)
{
    if (m_hideZeroMode == mode)
        return;
    m_hideZeroMode = mode;
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::DisplayRole});
}

void Remote::TransferListModel::refreshFormattedValues()
{
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::DisplayRole, Qt::ToolTipRole});
}

QVariant Remote::TransferListModel::data(const QModelIndex &idx, const int role) const
{
    if (!idx.isValid() || (idx.model() != this) || (idx.row() >= rowCount()) || (idx.column() >= NB_COLUMNS))
        return {};
    const QString &id = m_rows.at(idx.row());
    const QJsonObject &object = m_torrents[id];
    switch (role)
    {
    case Qt::DisplayRole:
    {
        const auto display = displayValue(object, idx.column());
        if (m_hideZeroMode < 0)
            return display;
        const auto state = object.value(u"state"_s).toString();
        const bool stopped = state.startsWith(u"stopped") || state.startsWith(u"paused");
        const auto raw = value(object, idx.column());
        const auto numericTypes = {QMetaType::Int, QMetaType::LongLong, QMetaType::Double};
        if ((m_hideZeroMode == 0 || (m_hideZeroMode == 1 && stopped))
            && ((std::find(numericTypes.begin(), numericTypes.end(), raw.typeId()) != numericTypes.end()
                    && raw.toDouble() == 0)
                || display == u"\u221e"))
            return QString();
        return display;
    }
    case Qt::ToolTipRole:
        return value(object, idx.column()).isValid() ? displayValue(object, idx.column())
            : tr("This field is unavailable in the server's task summary.");
    case UnderlyingDataRole: return value(object, idx.column());
    case AdditionalUnderlyingDataRole: return value(object, idx.column(), true);
    case TorrentIDRole: return id;
    case TorrentObjectRole: return object;
    case Qt::ForegroundRole:
        return m_stateColorsEnabled ? QVariant(torrentStateColor(normalizedState(object))) : QVariant();
    case Qt::DecorationRole:
        if (idx.column() == TR_NAME)
        {
            const QString name = stateIcon(normalizedState(object));
            auto it = m_stateIcons.constFind(name);
            if (it == m_stateIcons.cend())
                it = m_stateIcons.insert(name, themedIcon(name));
            return it.value();
        }
        break;
    case Qt::TextAlignmentRole:
        return headerData(idx.column(), Qt::Horizontal, role);
    default:
        break;
    }
    return {};
}
