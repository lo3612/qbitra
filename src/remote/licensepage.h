// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QWidget>

#include "releasesbom.h"
#include "legalcontent.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;
class QUrl;

namespace Remote
{
    class LicensePage final : public QWidget
    {
        Q_OBJECT

    public:
        explicit LicensePage(QWidget *parent = nullptr);
        explicit LicensePage(const ReleaseSbom &sbom, QWidget *parent = nullptr);
        LicensePage(const ReleaseSbom &sbom, DocumentReader reader, QWidget *parent = nullptr);
        void showDocument(const QUrl &url);
        bool openLicense(const QUrl &url);
        bool openComponent(const QUrl &url);
        QTextBrowser *documentReader() const;
        void resetSelection();
        QList<QWidget *> keyboardControls() const;

    signals:
        void documentLinkRequested(QTextBrowser *browser, const QUrl &url);
        void contentChanged();

    private:
        void showComponent(QTreeWidgetItem *item);
        void showLicense(const QString &id);
        void showUnavailable(const QString &path, const QString &reason);
        QString licenseLink(const QString &id) const;
        ReleaseSbom m_sbom;
        QTextBrowser *m_summary;
        QTextBrowser *m_details;
        QTreeWidget *m_components;
        QTextBrowser *m_reader;
        QLineEdit *m_filter;
        DocumentReader m_documentReader;
        QLabel *m_documentFeedback;
        QPushButton *m_copyPath;
        LegalDocumentFeedback m_feedback;
        QString m_resourcePath;
    };
}
