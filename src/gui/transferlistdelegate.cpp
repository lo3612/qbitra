// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: Copyright (C) 2025 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-License-Identifier: GPL-2.0-or-later
// Qbitra remote-client adaptations; modification notice recorded 2026-11-25.
// Changes copyright (C) 2026 lo3612. Original notices are retained below.

/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2025  Vladimir Golovnev <glassez@yandex.ru>
 * Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * In addition, as a special exception, the copyright holders give permission to
 * link this program with the OpenSSL project's "OpenSSL" library (or with
 * modified versions of it that use the same license as the "OpenSSL" library),
 * and distribute the linked executables. You must obey the GNU General Public
 * License in all respects for all of the code used other than "OpenSSL".  If you
 * modify file(s), you may extend this exception to your version of the file(s),
 * but you are not obligated to do so. If you do not wish to do so, delete this
 * exception statement from your version.
 */

#include "transferlistdelegate.h"

#include <QModelIndex>

#include <cmath>

#include <QDataStream>
#include <QApplication>
#include <QEvent>
#include <QIODevice>
#include <QPainter>
#include <QWidget>

#include "remote/transferlistmodel.h"
#include "remote/uitememanager.h"
using Remote::TransferListModel;

TransferListDelegate::TransferListDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
    if (parent)
        parent->installEventFilter(this);
    const auto clear = [this] { m_cellPixmaps.clear(); };
    connect(Remote::UIThemeManager::instance(), &Remote::UIThemeManager::themeChanged, this, clear);
    connect(Remote::UIThemeManager::instance(), &Remote::UIThemeManager::colorModeChanged, this, clear);
}

QSize TransferListDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    // Reimplementing sizeHint() because the 'name' column contains text+icon.
    // When that WHOLE column goes out of view(eg user scrolls horizontally)
    // the rows shrink if the text's height is smaller than the icon's height.
    // This happens because icon from the 'name' column is no longer drawn.

    if (m_nameColHeight == -1)
    {
        const QModelIndex nameColumn = index.sibling(index.row(), TransferListModel::TR_NAME);
        m_nameColHeight = QStyledItemDelegate::sizeHint(option, nameColumn).height();
    }

    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(std::max(m_nameColHeight, size.height()));
    return size;
}

void TransferListDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem item {option};
    initStyleOption(&item, index);
    const qreal dpr = painter->device()->devicePixelRatioF();
    const QPointF origin(std::floor(item.rect.x() * dpr) / dpr, std::floor(item.rect.y() * dpr) / dpr);
    const QPointF phase = QPointF(item.rect.topLeft()) - origin;
    const QSize pixels(static_cast<int>(std::ceil((item.rect.width() + phase.x()) * dpr)),
        static_cast<int>(std::ceil((item.rect.height() + phase.y()) * dpr)));
    const qint64 pixelCost = (qint64(pixels.width()) * pixels.height() * 4 + 1023) / 1024 + 1;
    bool styled = !qApp->styleSheet().isEmpty();
    for (const QWidget *widget = option.widget; widget && !styled; widget = widget->parentWidget())
        styled = !widget->styleSheet().isEmpty();
    const QBrush base = option.palette.brush(QPalette::Base);
    if (pixels.isEmpty() || (pixelCost > m_cellPixmaps.maxCost()) || styled
        || (base.style() != Qt::SolidPattern) || (base.color().alpha() != 255))
    {
        paintCell(painter, option, index);
        return;
    }

    // Cache by rendered content rather than torrent ID so unchanged values can
    // be shared across rows and survive regular synchronization.
    QByteArray key;
    QDataStream stream(&key, QIODevice::WriteOnly);
    stream << index.column() << item.rect.size() << dpr << phase << item.state.toInt()
        << static_cast<int>(item.direction) << item.font << option.palette.cacheKey()
        << static_cast<int>(item.palette.currentColorGroup())
        << item.palette.brush(QPalette::Active, QPalette::Text)
        << item.palette.brush(QPalette::Inactive, QPalette::Text)
        << item.palette.brush(QPalette::Disabled, QPalette::Text)
        << item.displayAlignment.toInt() << item.decorationAlignment.toInt()
        << static_cast<int>(item.decorationPosition) << item.decorationSize
        << item.features.toInt() << item.text << item.icon.cacheKey()
        << static_cast<int>(item.checkState) << item.backgroundBrush
        << static_cast<int>(item.textElideMode) << static_cast<int>(item.viewItemPosition)
        << item.showDecorationSelected << item.locale.name();
    if (index.column() == TransferListModel::TR_PROGRESS)
    {
        stream << index.data(TransferListModel::UnderlyingDataRole)
            << index.siblingAtColumn(TransferListModel::TR_STATUS).data(TransferListModel::AdditionalUnderlyingDataRole)
            << m_progressBarFollowsTextColor;
    }
    if (const QPixmap *cached = m_cellPixmaps.object(key))
    {
        painter->drawPixmap(origin, *cached);
        return;
    }
    auto *pixmap = new QPixmap(pixels);
    pixmap->setDevicePixelRatio(dpr);
    // An opaque surface retains the platform's subpixel text antialiasing.
    pixmap->fill(base.color());
    {
        QPainter cellPainter(pixmap);
        cellPainter.translate(-origin);
        paintCell(&cellPainter, option, index);
    }
    painter->drawPixmap(origin, *pixmap);
    const int cost = static_cast<int>(pixelCost + (key.size() + 1023) / 1024);
    m_cellPixmaps.insert(key, pixmap, cost);
}

bool TransferListDelegate::eventFilter(QObject *object, QEvent *event)
{
    if (object == parent())
    {
        if ((event->type() == QEvent::StyleChange) || (event->type() == QEvent::FontChange)
            || (event->type() == QEvent::PaletteChange))
        {
            m_cellPixmaps.clear();
            m_nameColHeight = -1;
        }
        return false;
    }
    return QStyledItemDelegate::eventFilter(object, event);
}

void TransferListDelegate::paintCell(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    switch (index.column())
    {
    case TransferListModel::TR_PROGRESS:
        {
            const int progress = static_cast<int>(index.data(TransferListModel::UnderlyingDataRole).toReal());
            const QModelIndex statusIndex = index.siblingAtColumn(TransferListModel::TR_STATUS);

            QStyleOptionViewItem customOption {option};
            customOption.state.setFlag(QStyle::State_Enabled,
                statusIndex.data(TransferListModel::AdditionalUnderlyingDataRole).toBool());
            const QColor color = m_progressBarFollowsTextColor ? index.data(Qt::ForegroundRole).value<QColor>() : QColor();

            m_progressBarPainter.paint(painter, customOption, index.data().toString(), progress, color);
        }
        break;
    default:
        QStyledItemDelegate::paint(painter, option, index);
        break;
    }
}
