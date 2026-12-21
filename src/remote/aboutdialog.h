// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: 2026 lo3612
// Upstream authorship verified against src/gui/aboutdialog.cpp at
// 9213075dd5f7b352208361c6a84c1c115efc898e (original grant: GPL-2.0-or-later):
// Copyright (C) 2026  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
// Changes copyright (C) 2026 lo3612 (Qbitra remote client rewrite)
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// Uses a form adapted from the upstream AboutDialog for the remote client.

#pragma once

#include <memory>

#include <QDialog>

#include "legalcontent.h"
#include "releasesbom.h"

class QLabel;
class QPushButton;
class QTextBrowser;
class QUrl;

namespace Ui
{
    class AboutDialog;
}

namespace Remote
{
    class LicensePage;
    // Provides client information and retained offline attribution and licenses.
    class AboutDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(AboutDialog)

    public:
        explicit AboutDialog(QWidget *parent = nullptr);
        explicit AboutDialog(const LegalContentAccess &access, QWidget *parent = nullptr);
        ~AboutDialog() override;

        // Qbitra's own version, independent of the upstream baseline it is derived from.
        static QString clientVersion();

        // Check that a deployed notice bundle matches the documents in this EXE.
        static bool verifyLegalDocuments(const QString &directory);

    protected:
        void changeEvent(QEvent *event) override;

    private:
        enum class Page
        {
            Overview,
            Licenses,
            Credits,
            Compatibility,
            Build
        };

        QString buildInformation() const;
        QWidget *pageWidget(Page page) const;
        int pageRow(Page page) const;
        void selectPage(Page page);
        void configureKeyboardNavigation();
        void updateWindowConstraints(bool initial = false);
        void copyVersionsToClipboard() const;
        void openDocumentLink(QTextBrowser *browser, const QUrl &url);
        void reportLinkError(const QUrl &url);
        void showCreditsCategory();
        void showAttributionDocument(QTextBrowser *browser, const QString &path);

        std::unique_ptr<Ui::AboutDialog> m_ui;
        ReleaseSbom m_sbom;
        LicensePage *m_licensePage = nullptr;
        QWidget *m_feedback = nullptr;
        QLabel *m_linkFeedback = nullptr;
        QPushButton *m_copyLink = nullptr;
        LegalDocumentFeedback m_documentFeedback;
        QString m_failedLink;
        LegalContentAccess m_contentAccess;
    };
}
