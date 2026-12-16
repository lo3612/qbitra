// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "serverprofiledelegate.h"

#include <QAbstractItemView>
#include <QStyleOptionViewItem>

#include "serverprofiles.h"

using namespace Qt::Literals::StringLiterals;

Remote::ServerProfileDelegate::ServerProfileDelegate(QObject *parent)
    : QStyledItemDelegate {parent}
{
}

QSize Remote::ServerProfileDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QSize hint = QStyledItemDelegate::sizeHint(option, index);
    // Give the style the viewport width for elision, not an offscreen item width.
    if (const auto *view = qobject_cast<const QAbstractItemView *>(option.widget))
        hint.setWidth(qMin(hint.width(), view->viewport()->width()));
    return hint;
}

void Remote::ServerProfileDelegate::initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const
{
    QStyledItemDelegate::initStyleOption(option, index);
    const QVariant name = index.data(ServerProfileModel::NameRole);
    const QVariant endpoint = index.data(ServerProfileModel::EndpointRole);
    if (!name.isValid() || !endpoint.isValid())
        return;

    QString title = name.toString() + index.data(ServerProfileModel::IdentityHintRole).toString();
    if (index.data(ServerProfileModel::DefaultRole).toBool())
        title += u"  "_s + ServerProfileModel::tr("[Default]");

    // Keep the selection distinguishable when the list loses its focus outline.
    if (option->state.testFlag(QStyle::State_Selected))
    {
        option->font.setBold(true);
        option->fontMetrics = QFontMetrics(option->font);
    }

    // Native painting and sizeHint() measure both lines using the active style.
    // The model's DisplayRole remains available to accessibility and other views.
    option->text = title + QChar::LineSeparator + endpoint.toString();
    option->textElideMode = Qt::ElideRight;
    option->features.setFlag(QStyleOptionViewItem::WrapText, false);
}
