// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "serverprofiledelegate.h"

#include <QStyleOptionViewItem>

#include "serverprofiles.h"

using namespace Qt::Literals::StringLiterals;

Remote::ServerProfileDelegate::ServerProfileDelegate(QObject *parent)
    : QStyledItemDelegate {parent}
{
}

void Remote::ServerProfileDelegate::initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const
{
    QStyledItemDelegate::initStyleOption(option, index);
    const QVariant name = index.data(ServerProfileModel::NameRole);
    const QVariant endpoint = index.data(ServerProfileModel::EndpointRole);
    if (!name.isValid() || !endpoint.isValid())
        return;

    QString title = name.toString();
    if (index.data(ServerProfileModel::DefaultRole).toBool())
        title += u"  "_s + ServerProfileModel::tr("[Default]");

    // Native painting and sizeHint() measure both lines using the active style.
    // The model's DisplayRole remains available to accessibility and other views.
    option->text = title + QChar::LineSeparator + endpoint.toString();
    option->textElideMode = Qt::ElideRight;
    option->features.setFlag(QStyleOptionViewItem::WrapText, false);
}
