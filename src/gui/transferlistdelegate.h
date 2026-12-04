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

#pragma once

#include <QStyledItemDelegate>
#include <QCache>
#include <QPixmap>

#include "progressbarpainter.h"

class TransferListDelegate final : public QStyledItemDelegate
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TransferListDelegate)

public:
    explicit TransferListDelegate(QObject *parent);

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void setProgressBarFollowsTextColor(bool enabled) { m_progressBarFollowsTextColor = enabled; }

private:
    void paintCell(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const;
    bool eventFilter(QObject *object, QEvent *event) override;
    // Cost is measured in KiB, independently of the number of remote torrents.
    mutable QCache<QByteArray, QPixmap> m_cellPixmaps {16 * 1024};
    ProgressBarPainter m_progressBarPainter;
    mutable int m_nameColHeight = -1;
    bool m_progressBarFollowsTextColor = false;
};
