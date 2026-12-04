// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: 2026 lo3612
// Upstream authorship retained from src/gui/aboutdialog.cpp:
// Copyright (C) 2026  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
// Changes copyright (C) 2026 lo3612 (Qbitra remote client rewrite)
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// Uses a form adapted from the upstream AboutDialog for the remote client.

#pragma once

#include <memory>

#include <QDialog>

class QUrl;

namespace Ui
{
    class AboutDialog;
}

namespace Remote
{
    // Provides client information and retained offline attribution and licenses.
    class AboutDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(AboutDialog)

    public:
        explicit AboutDialog(QWidget *parent = nullptr);
        ~AboutDialog() override;

        // Qbitra's own version, independent of the upstream baseline it is derived from.
        static QString clientVersion();

        // Check that a deployed notice bundle matches the documents in this EXE.
        static bool verifyLegalDocuments(const QString &directory);

    protected:
        void changeEvent(QEvent *event) override;

    private:
        QString buildInformation() const;
        void copyVersionsToClipboard() const;
        void openDocumentLink(const QUrl &url);

        std::unique_ptr<Ui::AboutDialog> m_ui;
    };
}
