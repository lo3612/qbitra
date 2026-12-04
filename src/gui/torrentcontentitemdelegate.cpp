// SPDX-FileCopyrightText: Copyright (C) 2022 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-2.0-or-later
// Qbitra remote-client adaptations; modification notice recorded 2026-11-25.
// Changes copyright (C) 2026 lo3612. Original notices are retained below.

/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2022  Vladimir Golovnev <glassez@yandex.ru>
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

#include "torrentcontentitemdelegate.h"

#include <QComboBox>
#include <QModelIndex>
#include <QPainter>
#include <QProgressBar>

#include "remote/contentmodel.h"
using ContentModel = Remote::ContentModel;
using ContentPriority = Remote::ContentPriority;

TorrentContentItemDelegate::TorrentContentItemDelegate(QWidget *parent)
    : QStyledItemDelegate(parent)
{
}

void TorrentContentItemDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    auto *combobox = static_cast<QComboBox *>(editor);
    // Set combobox index
    const int priority = index.data(ContentModel::UnderlyingDataRole).toInt();
    switch (static_cast<ContentPriority>(priority))
    {
    case ContentPriority::Ignored:
        combobox->setCurrentIndex(0);
        break;
    case ContentPriority::High:
        combobox->setCurrentIndex(2);
        break;
    case ContentPriority::Maximum:
        combobox->setCurrentIndex(3);
        break;
    case ContentPriority::Mixed:
        combobox->setCurrentIndex(4);
        break;
    default:
        combobox->setCurrentIndex(1);
        break;
    }
}

QWidget *TorrentContentItemDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &index) const
{
    if (index.column() != TorrentContentColumns::COL_PRIO)
        return nullptr;

    auto *editor = new QComboBox(parent);
    editor->setAutoFillBackground(true);
    editor->setFocusPolicy(Qt::StrongFocus);
    editor->addItem(tr("Do not download", "Do not download (priority)"));
    editor->addItem(tr("Normal", "Normal (priority)"));
    editor->addItem(tr("High", "High (priority)"));
    editor->addItem(tr("Maximum", "Maximum (priority)"));

    // add Mixed priority item to the new combobox only for those items with Mixed priority
    const auto priority = static_cast<ContentPriority>(index.data(ContentModel::UnderlyingDataRole).toInt());
    if (priority == ContentPriority::Mixed)
    {
        editor->addItem(tr("Mixed", "Mixed (priorities)"));
    }

    connect(editor, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, editor]()
    {
        emit const_cast<TorrentContentItemDelegate *>(this)->commitData(editor);
    });

    return editor;
}

void TorrentContentItemDelegate::setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const
{
    const auto *combobox = static_cast<QComboBox *>(editor);

    ContentPriority prio = ContentPriority::Normal; // NORMAL
    switch (combobox->currentIndex())
    {
    case 0:
        prio = ContentPriority::Ignored; // IGNORED
        break;
    case 2:
        prio = ContentPriority::High; // HIGH
        break;
    case 3:
        prio = ContentPriority::Maximum; // MAX
        break;
    case 4:
        prio = ContentPriority::Mixed; // MIXED
        break;
    }

    const int newPriority = static_cast<int>(prio);
    const int previousPriority = index.data(ContentModel::UnderlyingDataRole).toInt();

    if (newPriority != previousPriority)
    {
        model->setData(index, newPriority);
    }
}

void TorrentContentItemDelegate::updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &) const
{
    editor->setGeometry(option.rect);
}

void TorrentContentItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    switch (index.column())
    {
    case TorrentContentColumns::COL_PROGRESS:
        {
            if (!index.data(ContentModel::UnderlyingDataRole).isValid())
            {
                QStyledItemDelegate::paint(painter, option, index);
                break;
            }
            const int progress = static_cast<int>(index.data(ContentModel::UnderlyingDataRole).toReal());
            const int priority = index.sibling(index.row(), TorrentContentColumns::COL_PRIO).data(ContentModel::UnderlyingDataRole).toInt();
            const bool isEnabled = static_cast<ContentPriority>(priority) != ContentPriority::Ignored;

            QStyleOptionViewItem customOption {option};
            customOption.state.setFlag(QStyle::State_Enabled, isEnabled);

            m_progressBarPainter.paint(painter, customOption, index.data().toString(), progress);
        }
        break;
    default:
        QStyledItemDelegate::paint(painter, option, index);
        break;
    }
}
