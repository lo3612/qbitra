// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QWidget>

#include "releasesbom.h"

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
        QTextBrowser *documentReader() const;
        void resetSelection();
        QList<QWidget *> keyboardControls() const;

    signals:
        void documentLinkRequested(QTextBrowser *browser, const QUrl &url);
        void contentChanged();

    private:
        void showComponent(QTreeWidgetItem *item);
        void showLicense(const QString &id);
        QString licenseLink(const QString &id) const;
        ReleaseSbom m_sbom;
        QJsonObject m_presentation;
        QTextBrowser *m_summary;
        QTextBrowser *m_details;
        QTreeWidget *m_components;
        QTextBrowser *m_reader;
    };
}
