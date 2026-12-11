// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QStyledItemDelegate>

namespace Remote
{
    class ServerProfileDelegate final : public QStyledItemDelegate
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ServerProfileDelegate)

    public:
        explicit ServerProfileDelegate(QObject *parent = nullptr);
        QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    protected:
        void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override;
    };
}
