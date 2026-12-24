// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include "legalcontent.h"

#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QStringList>
#include <QTextBrowser>
#include <QWidget>

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString legalText(const char *source)
    {
        return QCoreApplication::translate("Remote::LegalContent", source);
    }

    QString canonicalPath(const QString &path)
    {
        if (path == u"NOTICES.txt")
            return u"third_party/qt/NOTICES.txt"_s;
        if (path == u"QT_TRANSLATIONS_NOTICES.txt")
            return u"third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt"_s;
        if (path == u"ARTWORK_NOTICES.txt")
            return u"third_party/artwork/ARTWORK_NOTICES.txt"_s;
        if (path == u"WINDOWS_RUNTIME_NOTICES.txt")
            return u"third_party/windows/WINDOWS_RUNTIME_NOTICES.txt"_s;
        if (path == u"distribution.md")
            return u"doc/distribution.md"_s;
        if ((path == u"thanks.html") || (path == u"translators.html"))
            return u"src/gui/"_s + path;
        return path;
    }

    bool allowedDocument(const QString &path)
    {
        static const QStringList documents {
            u"AUTHORS"_s, u"COPYING"_s, u"COPYING.GPLv2"_s, u"COPYING.GPLv3"_s,
            u"THIRD_PARTY_NOTICES.md"_s, u"Qbitra.spdx.json"_s,
            u"doc/distribution.md"_s, u"src/gui/thanks.html"_s, u"src/gui/translators.html"_s,
            u"third_party/qt/NOTICES.txt"_s, u"third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt"_s,
            u"third_party/artwork/ARTWORK_NOTICES.txt"_s, u"third_party/windows/WINDOWS_RUNTIME_NOTICES.txt"_s,
            u"third_party/qbittorrent/COPYING"_s,
            u"LICENSES/BSD-2-Clause.txt"_s, u"LICENSES/CC-BY-4.0.txt"_s,
            u"LICENSES/GPL-2.0-or-later.txt"_s, u"LICENSES/GPL-3.0-only.txt"_s,
            u"LICENSES/GPL-3.0-or-later.txt"_s, u"LICENSES/LGPL-3.0-only.txt"_s,
            u"LICENSES/LGPL-3.0-or-later.txt"_s, u"LICENSES/LicenseRef-Artwork-Notices.txt"_s,
            u"LICENSES/LicenseRef-GNU-License-Document.txt"_s,
            u"LICENSES/LicenseRef-LGPL-version-unspecified.txt"_s,
            u"LICENSES/LicenseRef-Qt-Commercial.txt"_s, u"LICENSES/LicenseRef-Qt-Notices.txt"_s,
            u"LICENSES/MIT.txt"_s, u"README.md"_s, u"third_party/README.md"_s,
            u"third_party/qt/README.md"_s, u"third_party/qt/source-delivery.json"_s,
            u"third_party/qt/qt-runtime-manifest.json"_s, u"third_party/qt/qt-runtime-provenance.json"_s,
            u"third_party/qt/config_qtbase.opt.txt"_s, u"third_party/qt/config_qtbase.summary.txt"_s,
            u"third_party/artwork/README.md"_s, u"third_party/artwork/artwork-manifest.json"_s,
            u"third_party/qt-translations/README.md"_s, u"third_party/windows/README.md"_s,
            u"third_party/qbittorrent/README.md"_s, u"doc/qt-source-build.md"_s,
            u"doc/development.md"_s, u"doc/changelog.md"_s, u"doc/upstream-reference.md"_s,
            u"doc/upstream-parity.md"_s
        };
        return documents.contains(path);
    }
}

Remote::DocumentReadResult Remote::readLegalDocument(const QString &resourcePath)
{
    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {{}, file.errorString()};
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return {{}, file.errorString()};
    return {QString::fromUtf8(bytes), {}};
}

QString Remote::documentUnavailableMessage(const QString &resourcePath, const QString &reason)
{
    return legalText("Document unavailable: %1\nReason: %2").arg(resourcePath, reason);
}

QString Remote::documentCopyActionText(const DocumentCopyMode mode)
{
    return legalText((mode == DocumentCopyMode::ResourcePath) ? "Copy resource path" : "Copy link");
}

Remote::LegalDocumentDisplay Remote::displayLegalDocument(QTextBrowser *browser, const QString &path,
    const DocumentReader &reader)
{
    LegalDocumentDisplay display;
    display.resourcePath = u":/qbitra/legal/"_s + path;
    const DocumentReadResult result = reader ? reader(display.resourcePath)
        : readLegalDocument(display.resourcePath);
    const QUrl base(u"qrc:/qbitra/legal/"_s + path);
    browser->document()->setBaseUrl(base);
    if (!result.error.isEmpty())
    {
        display.message = documentUnavailableMessage(display.resourcePath, result.error);
        browser->setPlainText(display.message);
    }
    else
    {
        display.available = true;
        if (path.endsWith(u".html"))
            browser->setHtml(result.text);
        else if (path.endsWith(u".md"))
            browser->setMarkdown(result.text);
        else
            browser->setPlainText(result.text);
    }
    browser->document()->setBaseUrl(base);
    return display;
}

void Remote::LegalDocumentFeedback::attach(QLabel *label, QPushButton *button, QWidget *container)
{
    m_label = label;
    m_button = button;
    m_container = container;
}

void Remote::LegalDocumentFeedback::show(const QString &message, const DocumentCopyMode mode)
{
    if (!m_label || !m_button)
        return;
    const QString action = documentCopyActionText(mode);
    m_label->setText(message);
    m_button->setText(action);
    m_button->setAccessibleName(action);
    if (m_container)
    {
        m_container->show();
        return;
    }
    m_label->show();
    m_button->show();
}

void Remote::LegalDocumentFeedback::hide()
{
    if (m_container)
    {
        m_container->hide();
        return;
    }
    if (m_label)
        m_label->hide();
    if (m_button)
        m_button->hide();
}

bool Remote::LegalDocumentFeedback::isVisible() const
{
    if (m_container)
        return !m_container->isHidden();
    return m_label && m_button && !m_label->isHidden() && !m_button->isHidden();
}

Remote::LegalDocument::LegalDocument(QObject *parent)
    : QTextDocument(parent)
{
}

QVariant Remote::LegalDocument::loadResource(const int type, const QUrl &name)
{
    const QString path = legalDocumentPath(baseUrl(), name);
    if (path.isEmpty())
        return {};
    QFile file(u":/qbitra/legal/"_s + path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = file.readAll();
    if (type == QTextDocument::ImageResource)
    {
        const QImage image = QImage::fromData(bytes);
        return image.isNull() ? QVariant() : QVariant(image);
    }
    return bytes;
}

QString Remote::legalDocumentPath(const QUrl &base, const QUrl &url)
{
    if (!url.isValid() || !url.authority().isEmpty() || url.hasQuery()
        || (!url.scheme().isEmpty() && (url.scheme() != u"qrc")))
        return {};
    // 在 Qt 归一化之前拒绝编码分隔符、编码点及再次编码，避免越界后重新进入根目录。
    static const QRegularExpression encodedTraversal(u"%(?:2e|2f|5c|25)"_s,
        QRegularExpression::CaseInsensitiveOption);
    if (url.path(QUrl::FullyEncoded).contains(encodedTraversal) || url.path().contains(u'\\'))
        return {};
    const QString prefix = u"/qbitra/legal/"_s;
    QString path = url.path();
    if (path.isEmpty() && url.isRelative() && url.hasFragment())
    {
        if ((base.scheme() != u"qrc") || !base.authority().isEmpty() || !base.path().startsWith(prefix))
            return {};
        path = base.path();
    }
    if (!path.startsWith(u'/'))
    {
        if ((base.scheme() != u"qrc") || !base.authority().isEmpty() || !base.path().startsWith(prefix))
            return {};
        const QString basePath = base.path();
        path = basePath.first(basePath.lastIndexOf(u'/') + 1) + path;
    }
    if (!path.startsWith(prefix))
        return {};
    QStringList parts;
    for (const auto &part : path.sliced(prefix.size()).split(u'/', Qt::SkipEmptyParts))
    {
        if (part == u".")
            continue;
        if (part == u"..")
        {
            if (parts.isEmpty())
                return {};
            parts.removeLast();
        }
        else
            parts.append(part);
    }
    const QString canonical = canonicalPath(parts.join(u'/'));
    return allowedDocument(canonical) ? canonical : QString();
}
