// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-FileCopyrightText: Copyright (C) 2022-2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2006-2012 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// Folder aggregation follows the upstream TorrentContentModelFolder behavior.
// Copyright (C) 2022-2026 Vladimir Golovnev; 2006-2012 Christophe Dumez (upstream).

#include "contentmodel.h"

#include <array>
#include <algorithm>
#include <cmath>

#include <QCoreApplication>
#include <QJsonArray>
#include <QLocale>
#include <QSet>

#include "transferlistmodel.h"
#include "localization.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool validPriority(const int priority)
    {
        return (priority == 0) || (priority == 1) || (priority == 6) || (priority == 7);
    }

    QList<QStandardItem *> makeRow(const QString &name, const QString &path, const int id)
    {
        QList<QStandardItem *> row;
        for (int column = 0; column < TorrentContentColumns::NB_COL; ++column)
            row.append(new QStandardItem);
        row.first()->setText(name);
        row.first()->setData(path, Remote::ContentModel::PathRole);
        row.first()->setData(id, Remote::ContentModel::FileIndexRole);
        row.first()->setData(id < 0, Remote::ContentModel::FolderRole);
        return row;
    }
}

struct Remote::ContentModel::Statistics
{
    double totalSize = 0;
    double wantedSize = 0;
    double downloaded = 0;
    double remaining = 0;
    double weightedAvailability = 0;
    int priority = -2;
    bool knownSize = true;
    bool knownProgress = true;
    bool knownPriority = true;
    bool anyAvailability = false;
    bool hasIgnored = false;
};

Remote::ContentModel::ContentModel(QObject *parent)
    : QStandardItemModel(parent)
{
    m_folderIcon = themedIcon(u"directory"_s);
    m_fileIcon = themedIcon(u"fileicon"_s);
    connect(UIThemeManager::instance(), &UIThemeManager::themeChanged, this, [this]
    {
        m_folderIcon = themedIcon(u"directory"_s);
        m_fileIcon = themedIcon(u"fileicon"_s);
        const auto refresh = [this](auto &&self, QStandardItem *name) -> void
        {
            name->setIcon(name->data(FolderRole).toBool() ? m_folderIcon : m_fileIcon);
            for (int row = 0; row < name->rowCount(); ++row)
                self(self, name->child(row, COL_NAME));
        };
        for (int row = 0; row < rowCount(); ++row)
            refresh(refresh, item(row, COL_NAME));
    });
    setupHeaders();
}

void Remote::ContentModel::setupHeaders()
{
    setColumnCount(NB_COL);
    const std::array<const char *, NB_COL> names {"Name", "Total Size", "Progress", "Download Priority", "Remaining", "Availability"};
    for (int column = 0; column < NB_COL; ++column)
        setHeaderData(column, Qt::Horizontal, QCoreApplication::translate("TorrentContentModel", names.at(column)));
}

bool Remote::ContentModel::apply(const QJsonArray &files, const bool explicitIndexes)
{
    QMap<int, QJsonObject> incoming;
    QMap<int, QString> paths;
    for (int row = 0; row < files.size(); ++row)
    {
        if (!files.at(row).isObject()) return false;
        const QJsonObject file = files.at(row).toObject();
        const QJsonValue value = file.value(u"index"_s);
        const int id = explicitIndexes ? value.toInt(-1) : row;
        if ((id < 0) || (explicitIndexes && (!value.isDouble() || (value.toDouble() != id))) || incoming.contains(id)) return false;
        if (!file.value(u"name"_s).isString() || file.value(u"name"_s).toString().isEmpty()) return false;
        QString path = file.value(u"name"_s).toString();
        if (!explicitIndexes) path.replace(u'\\', u'/'); // Legacy Windows servers return native separators.
        incoming.insert(id, file);
        paths.insert(id, path);
    }
    const bool topologyChanged = paths != m_paths;
    m_files = incoming;
    m_paths = paths;
    if (topologyChanged)
    {
        removeRows(0, rowCount()); // Keep header sections and their saved view settings.
        m_items.clear();
        QHash<QString, QStandardItem *> folders;
        for (auto it = paths.begin(); it != paths.end(); ++it)
        {
            const QStringList parts = it.value().split(u'/', Qt::SkipEmptyParts);
            if (parts.isEmpty()) continue;
            QStandardItem *parent = invisibleRootItem();
            QString folderPath;
            for (int part = 0; part + 1 < parts.size(); ++part)
            {
                if (!folderPath.isEmpty()) folderPath += u'/';
                folderPath += parts.at(part);
                if (!folders.contains(folderPath))
                {
                    const auto row = makeRow(parts.at(part), folderPath, -1);
                    parent->appendRow(row);
                    folders.insert(folderPath, row.first());
                }
                parent = folders.value(folderPath);
            }
            const auto row = makeRow(parts.last(), it.value(), it.key());
            parent->appendRow(row);
            m_items.insert(it.key(), row.first());
        }
    }
    for (int row = 0; row < rowCount(); ++row) render(item(row));
    if (topologyChanged) emit structureUpdated();
    return true;
}

Remote::ContentModel::Statistics Remote::ContentModel::render(QStandardItem *name)
{
    const int id = name->data(FileIndexRole).toInt();
    QJsonObject values;
    Statistics statistics;
    if (id >= 0)
    {
        values = m_files.value(id);
        const QJsonValue size = values.value(u"size"_s);
        const QJsonValue progress = values.value(u"progress"_s);
        const QJsonValue priority = values.value(u"priority"_s);
        statistics.knownSize = size.isDouble() && (size.toDouble() >= 0);
        statistics.knownProgress = progress.isDouble() && (progress.toDouble() >= 0) && (progress.toDouble() <= 1);
        statistics.knownPriority = priority.isDouble();
        statistics.priority = priority.toInt(-2);
        statistics.hasIgnored = statistics.priority == 0;
        statistics.totalSize = size.toDouble();
        if (statistics.knownSize && statistics.knownProgress)
            values.insert(u"remaining"_s, std::floor(size.toDouble() * (1 - progress.toDouble())));
        if (!statistics.hasIgnored)
        {
            statistics.wantedSize = statistics.totalSize;
            statistics.downloaded = progress.toDouble() * statistics.totalSize;
            statistics.remaining = values.value(u"remaining"_s).toDouble();
            const QJsonValue availability = values.value(u"availability"_s);
            statistics.anyAvailability = availability.isDouble() && (availability.toDouble() >= 0);
            if (statistics.anyAvailability)
                statistics.weightedAvailability = availability.toDouble() * statistics.totalSize;
        }
    }
    else
    {
        for (int row = 0; row < name->rowCount(); ++row)
        {
            const Statistics child = render(name->child(row));
            statistics.knownSize &= child.knownSize;
            statistics.totalSize += child.totalSize;
            statistics.knownPriority &= child.knownPriority;
            if (statistics.priority == -2) statistics.priority = child.priority;
            else if (statistics.priority != child.priority) statistics.priority = -1;
            statistics.hasIgnored |= child.hasIgnored;
            if (child.priority == 0) continue;
            statistics.wantedSize += child.wantedSize;
            statistics.knownProgress &= child.knownProgress;
            statistics.downloaded += child.downloaded;
            statistics.remaining += child.remaining;
            statistics.anyAvailability |= child.anyAvailability;
            statistics.weightedAvailability += child.weightedAvailability;
        }
        if (statistics.knownSize) values.insert(u"size"_s, statistics.totalSize);
        if (statistics.knownSize && statistics.knownProgress)
        {
            values.insert(u"progress"_s, (statistics.wantedSize > 0) ? statistics.downloaded / statistics.wantedSize : 1.0);
            values.insert(u"remaining"_s, statistics.remaining);
        }
        if (statistics.knownPriority) values.insert(u"priority"_s, statistics.priority);
        if (statistics.knownSize && statistics.anyAvailability && (statistics.wantedSize > 0))
            values.insert(u"availability"_s, statistics.weightedAvailability / statistics.wantedSize);
    }
    renderRow(name, values, statistics.hasIgnored);
    return statistics;
}

void Remote::ContentModel::refreshFormattedValues()
{
    for (int row = 0; row < rowCount(); ++row)
        render(item(row));
}

void Remote::ContentModel::renderRow(QStandardItem *name, const QJsonObject &values, const bool hasIgnored)
{
    name->setIcon(name->data(FolderRole).toBool() ? m_folderIcon : m_fileIcon);
    const QJsonValue prio = values.value(u"priority"_s);
    const bool knownPriority = prio.isDouble() && (validPriority(prio.toInt(-2)) || (name->data(FolderRole).toBool() && (prio.toInt(-2) == -1)));
    name->setData(knownPriority ? QVariant(prio.toInt() == 0 ? Qt::Unchecked
        : prio.toInt() == -1 && hasIgnored ? Qt::PartiallyChecked : Qt::Checked) : QVariant(), Qt::CheckStateRole);
    name->setData(name->text(), UnderlyingDataRole);
    const std::array<const char *, NB_COL> fields {"", "size", "progress", "priority", "remaining", "availability"};
    for (int column = 1; column < NB_COL; ++column)
    {
        QStandardItem *cell = name->parent() ? name->parent()->child(name->row(), column) : item(name->row(), column);
        const QJsonValue value = values.value(QLatin1StringView(fields.at(column)));
        QString text = tr("N/A");
        QVariant underlying;
        if ((column == COL_PRIO) && knownPriority)
        {
            underlying = prio.toInt();
            const char *label = prio.toInt() == 0 ? "Do not download" : prio.toInt() == 6 ? "High" : prio.toInt() == 7 ? "Maximum"
                : prio.toInt() == -1 ? "Mixed" : "Normal";
            text = QCoreApplication::translate("TorrentContentModelItem", label);
        }
        else if ((column != COL_PRIO) && value.isDouble() && (value.toDouble() >= 0))
        {
            underlying = value.toDouble() * ((column == COL_PROGRESS) ? 100 : 1);
            if ((column == COL_SIZE) || (column == COL_REMAINING)) text = TransferListModel::friendlyUnit(value.toDouble());
            else if (column == COL_PROGRESS)
                text = (value.toDouble() >= 1) ? u"100%"_s : QString(Remote::numberDateLocale().toString(value.toDouble() * 100, 'f', 1) + u'%');
            else text = Remote::numberDateLocale().toString(value.toDouble(), 'f', 3);
        }
        cell->setText(text);
        cell->setData(underlying, UnderlyingDataRole);
        cell->setToolTip(text);
        if ((column == COL_SIZE) || (column == COL_REMAINING)) cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    name->setToolTip(name->data(PathRole).toString());
}

QList<int> Remote::ContentModel::fileIndexes(const QModelIndex &index) const
{
    QList<int> result;
    const QModelIndex name = index.isValid() ? index.siblingAtColumn(COL_NAME) : QModelIndex();
    if (name.isValid() && !name.data(FolderRole).toBool()) return {name.data(FileIndexRole).toInt()};
    for (int row = 0; row < rowCount(name); ++row) result.append(fileIndexes(this->index(row, COL_NAME, name)));
    return result;
}

void Remote::ContentModel::requestPriority(const QList<int> &indexes, const int priority)
{
    if (!m_writable || !validPriority(priority)) return;
    QSet<int> unique;
    for (const int id : indexes)
    {
        if (m_files.contains(id) && (m_files.value(id).value(u"priority"_s).toInt(-2) != priority)) unique.insert(id);
    }
    QList<int> changed = unique.values();
    std::sort(changed.begin(), changed.end());
    if (!changed.isEmpty()) emit priorityRequested(changed, priority);
}

Qt::ItemFlags Remote::ContentModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    Qt::ItemFlags result = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    const bool knownPriority = index.siblingAtColumn(COL_PRIO).data(UnderlyingDataRole).isValid();
    if (m_writable && knownPriority)
    {
        if (index.column() == COL_NAME) result |= Qt::ItemIsUserCheckable;
        if (index.column() == COL_PRIO) result |= Qt::ItemIsEditable;
    }
    return result;
}

bool Remote::ContentModel::setData(const QModelIndex &index, const QVariant &value, const int role)
{
    if (!index.isValid() || !m_writable) return false;
    if ((role == Qt::CheckStateRole) && (index.column() == COL_NAME))
        requestPriority(fileIndexes(index), value.toInt() == Qt::Unchecked ? 0 : 1);
    else if ((role == Qt::EditRole) && (index.column() == COL_PRIO))
        requestPriority(fileIndexes(index), value.toInt());
    else return false;
    return true;
}

void Remote::ContentModel::setWritable(const bool writable)
{
    if (m_writable == writable) return;
    m_writable = writable;
    const auto notify = [this](auto &&self, const QModelIndex &parent) -> void
    {
        for (int row = 0; row < rowCount(parent); ++row)
        {
            const QModelIndex first = index(row, 0, parent);
            emit dataChanged(first, index(row, NB_COL - 1, parent));
            self(self, first);
        }
    };
    notify(notify, {});
}

QModelIndex Remote::ContentModel::indexForFile(const int id) const
{
    return indexFromItem(m_items.value(id));
}

void Remote::ContentModel::clearFiles()
{
    m_writable = false;
    m_files.clear();
    m_paths.clear();
    m_items.clear();
    removeRows(0, rowCount());
}
