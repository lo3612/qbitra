// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Engine-free promoted widgets for the unchanged upstream RSS form.

#pragma once

#include <QListWidget>
#include <QDrag>
#include <QMimeData>
#include <QTextBrowser>
#include <QTreeWidget>

namespace Remote
{
    class RSSFeedListWidget final : public QTreeWidget
    {
    public:
        explicit RSSFeedListWidget(QWidget *parent = nullptr)
            : QTreeWidget(parent)
        {
        }

    protected:
        void startDrag(Qt::DropActions supportedActions) override
        {
            // The server readback owns removal and reinsertion of source rows.
            // QAbstractItemView's default move cleanup must not remove them again.
            auto *data = mimeData(selectedItems());
            if (!data)
                return;
            QDrag drag(this);
            drag.setMimeData(data);
            drag.exec(supportedActions & Qt::MoveAction, Qt::MoveAction);
        }
    };

    using RSSArticleListWidget = QListWidget;

    class RSSHtmlBrowser final : public QTextBrowser
    {
    public:
        explicit RSSHtmlBrowser(QWidget *parent = nullptr)
            : QTextBrowser(parent)
        {
            setOpenLinks(false);
            setOpenExternalLinks(false);
        }

    protected:
        QVariant loadResource(int, const QUrl &) override
        {
            // Feed HTML is remote data. It must not load local files or fetch
            // external resources using the client computer's network identity.
            return {};
        }
    };
}
