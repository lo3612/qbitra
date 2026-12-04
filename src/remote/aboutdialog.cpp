// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// AboutDialog presentation adapted from qBittorrent; upstream attribution in aboutdialog.h.

#include "aboutdialog.h"

#include <cmath>

#include <QAbstractButton>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QIcon>
#include <QLabel>
#include <QList>
#include <QPalette>
#include <QStringList>
#include <QSysInfo>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTimer>
#include <QUrl>

#include "base/version.h"
#include "branding.h"
#include "ui_aboutdialog.h"

using namespace Qt::Literals::StringLiterals;

// Explicit initialization keeps the resources linked from the static widgets library.
static void initializeLegalResources()
{
    Q_INIT_RESOURCE(qbitra_legal);
}

namespace
{
    double luminance(const QColor &color)
    {
        const auto linear = [](const double value) -> double
        {
            return (value <= 0.04045) ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
    }

    void updateLinkColors(QTextBrowser *browser)
    {
        const QPalette palette = browser->palette();
        QColor color = palette.color(QPalette::Link);
        const double foreground = luminance(color) + 0.05;
        const double background = luminance(palette.color(QPalette::Base)) + 0.05;
        constexpr double minimumTextContrast = 4.5;
        if (((foreground > background) ? foreground / background : background / foreground) < minimumTextContrast)
            color = palette.color(QPalette::Text);

        // Collect ranges before editing formats, which can merge adjacent fragments.
        QList<QTextCursor> anchors;
        for (QTextBlock block = browser->document()->begin(); block.isValid(); block = block.next())
        {
            for (auto it = block.begin(); !it.atEnd(); ++it)
            {
                const QTextFragment fragment = it.fragment();
                if (!fragment.isValid() || !fragment.charFormat().isAnchor())
                    continue;
                QTextCursor cursor(browser->document());
                cursor.setPosition(fragment.position());
                cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
                anchors.append(cursor);
            }
        }
        QTextCharFormat format;
        format.setForeground(color);
        format.setFontUnderline(true);
        for (QTextCursor &cursor : anchors)
            cursor.mergeCharFormat(format);
    }

    QString resourceText(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return QCoreApplication::translate("Remote::AboutDialog", "Document unavailable: %1").arg(path);
        return QString::fromUtf8(file.readAll());
    }

    void showDocument(QTextBrowser *browser, const QString &file)
    {
        const QString text = resourceText(u":/qbitra/legal/"_s + file);
        if (file.endsWith(u".html"))
            browser->setHtml(text);
        else if (file.endsWith(u".md"))
            browser->setMarkdown(text);
        else
            browser->setPlainText(text);
        browser->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
        updateLinkColors(browser);
    }

    QString compilerVersion()
    {
#if defined(Q_CC_CLANG)
        return u"Clang %1"_s.arg(QString::fromLatin1(__clang_version__));
#elif defined(Q_CC_MSVC)
        return u"MSVC %1"_s.arg(QString::number(_MSC_FULL_VER));
#elif defined(Q_CC_GNU)
        return u"GCC %1"_s.arg(QString::fromLatin1(__VERSION__));
#else
        return QCoreApplication::translate("Remote::AboutDialog", "Unknown");
#endif
    }
}

Remote::AboutDialog::AboutDialog(QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::AboutDialog>()}
{
    initializeLegalResources();
    m_ui->setupUi(this);
    setWindowTitle(tr("About Qbitra"));

    m_ui->labelName->setText(u"Qbitra %1"_s.arg(clientVersion()));
    QFont titleFont = font();
    titleFont.setBold(true);
    if (titleFont.pointSizeF() > 0)
        titleFont.setPointSizeF(titleFont.pointSizeF() + 3);
    else
        titleFont.setPixelSize(titleFont.pixelSize() + 4);
    m_ui->labelName->setFont(titleFont);
    const QIcon appIcon = applicationIcon();
    setWindowIcon(appIcon);
    m_ui->logo->setPixmap(appIcon.pixmap(48, 48));

    auto *about = m_ui->textBrowserAbout;
    about->setHtml(u"<p>%1 %2</p>"_s.arg(
        tr("Independent desktop client for the qBittorrent Web API.").toHtmlEscaped(),
        tr("Downloads and seeding run on your qBittorrent server.").toHtmlEscaped())
        + u"<p><b>%1</b><br>%2</p><p><b>%3</b><br>%4</p><p><b>%5</b><br>%6</p>"_s.arg(
            tr("Upstream project").toHtmlEscaped(),
            tr("Derived from qBittorrent %1. Independently maintained; not an official qBittorrent release.")
                .arg(QStringLiteral(QBT_VERSION)).toHtmlEscaped(),
            tr("Copyright").toHtmlEscaped(),
            tr("Qbitra additions: Copyright (C) 2026 lo3612; contributors retain copyright in their contributions. Upstream credits are preserved.").toHtmlEscaped(),
            tr("License").toHtmlEscaped(),
            tr("Qbitra-authored code: GPL-3.0-or-later. Current distribution: GNU GPL version 3. Third-party components retain their own licenses. No warranty.").toHtmlEscaped())
        + u"<p><a href=\"qbitra:authors\">%1</a> · <a href=\"qbitra:licenses\">%2</a> · "
          u"<a href=\"THIRD_PARTY_NOTICES.md\">%3</a> · <a href=\"distribution.md\">%4</a></p>"_s.arg(
            tr("Authors and Credits").toHtmlEscaped(), tr("Licenses").toHtmlEscaped(),
            tr("Third-party notices").toHtmlEscaped(), tr("Source code and distribution").toHtmlEscaped()));
    updateLinkColors(about);

    auto *credits = m_ui->creditsDocument;
    credits->setAccessibleName(tr("Attribution document"));
    credits->addItem(tr("Project authors"), u"summary"_s);
    credits->addItem(tr("All authors"), u"AUTHORS"_s);
    credits->addItem(tr("qBittorrent acknowledgments"), u"thanks.html"_s);
    credits->addItem(tr("qBittorrent translators"), u"translators.html"_s);
    const auto showCredits = [this, credits]
    {
        if (credits->currentData().toString() == u"summary")
        {
            m_ui->textBrowserThanks->setHtml(u"<p>%1</p><p>%2</p>"_s.arg(
                tr("Qbitra: initiated by lo3612. Community contributions welcome.").toHtmlEscaped(),
                tr("qBittorrent: Christophe Dumez and contributors.").toHtmlEscaped()));
            updateLinkColors(m_ui->textBrowserThanks);
            return;
        }
        showDocument(m_ui->textBrowserThanks, credits->currentData().toString());
    };
    connect(credits, &QComboBox::currentIndexChanged, this, showCredits);
    showCredits();

    auto *licenses = m_ui->licenseDocument;
    licenses->setAccessibleName(tr("License document"));
    licenses->addItem(tr("License overview"), u"summary"_s);
    licenses->addItem(tr("Qbitra licensing notice (COPYING)"), u"COPYING"_s);
    licenses->addItem(tr("GNU GPL 3.0"), u"COPYING.GPLv3"_s);
    licenses->addItem(tr("GNU GPL 2.0"), u"COPYING.GPLv2"_s);
    licenses->addItem(tr("Third-party notices"), u"THIRD_PARTY_NOTICES.md"_s);
    licenses->addItem(tr("Qt licenses"), u"NOTICES.txt"_s);
    licenses->addItem(tr("Qt translations"), u"QT_TRANSLATIONS_NOTICES.txt"_s);
    licenses->addItem(tr("Artwork licenses"), u"ARTWORK_NOTICES.txt"_s);
    licenses->addItem(tr("Windows runtime"), u"WINDOWS_RUNTIME_NOTICES.txt"_s);
    licenses->addItem(tr("Source code and distribution"), u"distribution.md"_s);
    const auto showLicense = [this, licenses]
    {
        if (licenses->currentData().toString() == u"summary")
        {
            m_ui->textBrowserLicense->setHtml(
                u"<p><b>%1</b><br>%2</p><p><b>%3</b><br>%4</p><p><b>%5</b><br>%6</p><p>%7</p>"_s.arg(
                    tr("Current distribution").toHtmlEscaped(),
                    tr("GNU GPL version 3. The included Qt standard-control translations are licensed under GPL-3.0-only.").toHtmlEscaped(),
                    tr("Qbitra-authored code").toHtmlEscaped(),
                    tr("GPL-3.0-or-later. This later-version permission does not change third-party license terms.").toHtmlEscaped(),
                    tr("Upstream and third-party components").toHtmlEscaped(),
                    tr("Retained qBittorrent code: GPL-2.0-or-later, with its copyright notices and OpenSSL linking exception preserved. Qt libraries, translations and artwork retain their own terms.").toHtmlEscaped(),
                    tr("You may redistribute and modify this software under the applicable license terms. It is provided without warranty.").toHtmlEscaped())
                + u"<p><a href=\"COPYING\">%1</a> · <a href=\"THIRD_PARTY_NOTICES.md\">%2</a> · "
                  u"<a href=\"distribution.md\">%3</a></p>"_s.arg(
                    tr("Licensing notice").toHtmlEscaped(),
                    tr("Third-party notices").toHtmlEscaped(), tr("Source code and distribution").toHtmlEscaped()));
            updateLinkColors(m_ui->textBrowserLicense);
            return;
        }
        showDocument(m_ui->textBrowserLicense, licenses->currentData().toString());
    };
    connect(licenses, &QComboBox::currentIndexChanged, this, showLicense);
    showLicense();

    for (QTextBrowser *browser : {about, m_ui->textBrowserThanks, m_ui->textBrowserLicense})
    {
        browser->setOpenLinks(false);
        connect(browser, &QTextBrowser::anchorClicked, this, &AboutDialog::openDocumentLink);
    }
    m_ui->textBrowserBuild->setPlainText(buildInformation());
    connect(m_ui->btnCopyToClipboard, &QAbstractButton::clicked, this, &AboutDialog::copyVersionsToClipboard);
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 90, metrics.lineSpacing() * 29);
}

Remote::AboutDialog::~AboutDialog() = default;

void Remote::AboutDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
    {
        // Defer until construction and Qt's palette propagation have completed.
        QTimer::singleShot(0, this, [this]
        {
            for (QTextBrowser *browser : {m_ui->textBrowserAbout, m_ui->textBrowserThanks, m_ui->textBrowserLicense})
                updateLinkColors(browser);
        });
    }
}

QString Remote::AboutDialog::clientVersion()
{
    return QStringLiteral(QBITRA_VERSION);
}

bool Remote::AboutDialog::verifyLegalDocuments(const QString &directory)
{
    initializeLegalResources();
    const QStringList files {
        u"AUTHORS"_s, u"COPYING"_s, u"COPYING.GPLv2"_s, u"COPYING.GPLv3"_s,
        u"THIRD_PARTY_NOTICES.md"_s, u"third_party/qt/NOTICES.txt"_s,
        u"third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt"_s,
        u"third_party/artwork/ARTWORK_NOTICES.txt"_s,
        u"third_party/windows/WINDOWS_RUNTIME_NOTICES.txt"_s, u"doc/distribution.md"_s
    };
    for (const QString &path : files)
    {
        QFile embedded(u":/qbitra/legal/"_s + QFileInfo(path).fileName());
        QFile deployed(QDir(directory).filePath(path));
        if (!embedded.open(QIODevice::ReadOnly) || !deployed.open(QIODevice::ReadOnly))
            return false;
        if (QCryptographicHash::hash(embedded.readAll(), QCryptographicHash::Sha256)
            != QCryptographicHash::hash(deployed.readAll(), QCryptographicHash::Sha256))
        {
            return false;
        }
    }
    return true;
}

QString Remote::AboutDialog::buildInformation() const
{
    const auto row = [](const QString &label, const QString &value) -> QString
    {
        return label + u": "_s + value + u'\n';
    };
    return row(tr("Qbitra"), clientVersion())
        + row(tr("Upstream baseline"), QStringLiteral(QBT_VERSION))
        + row(tr("Build configuration"), QStringLiteral(QBITRA_BUILD_TYPE))
        + row(tr("Source revision"), QStringLiteral(QBITRA_SOURCE_REVISION))
        + row(tr("Source modified"), QStringLiteral(QBITRA_SOURCE_DIRTY))
        + row(tr("Compiler"), compilerVersion())
        + row(tr("Qt build"), QStringLiteral(QT_VERSION_STR))
        + row(tr("Qt runtime"), QString::fromLatin1(qVersion()))
        + row(tr("Operating system"), QSysInfo::prettyProductName())
        + row(tr("Build architecture"), u"%1 (%2-bit)"_s.arg(QSysInfo::buildCpuArchitecture()).arg(QT_POINTER_SIZE * 8))
        + row(tr("Qt modules"), u"Core, Network, Gui, Widgets, Svg"_s)
        + u'\n' + tr("Compatibility target: qBittorrent 4.0.0 to 5.3.0.");
}

void Remote::AboutDialog::copyVersionsToClipboard() const
{
    QGuiApplication::clipboard()->setText(buildInformation());
}

void Remote::AboutDialog::openDocumentLink(const QUrl &url)
{
    if (url.scheme() == u"https" || url.scheme() == u"mailto")
    {
        if (!QDesktopServices::openUrl(url))
            m_ui->textBrowserAbout->append(tr("Unable to open link: %1").arg(url.toDisplayString()).toHtmlEscaped());
        return;
    }
    const QString file = url.fileName();
    if ((url == QUrl(u"qbitra:authors"_s)) || (file == u"AUTHORS"))
    {
        m_ui->creditsDocument->setCurrentIndex(file == u"AUTHORS"
            ? m_ui->creditsDocument->findData(u"AUTHORS"_s) : 0);
        m_ui->tw_tabs->setCurrentWidget(m_ui->thanksTab);
    }
    else if (url == QUrl(u"qbitra:licenses"_s))
    {
        m_ui->licenseDocument->setCurrentIndex(0);
        m_ui->tw_tabs->setCurrentWidget(m_ui->licenseTab);
    }
    else if (const int index = m_ui->licenseDocument->findData(file); index >= 0)
    {
        m_ui->licenseDocument->setCurrentIndex(index);
        m_ui->tw_tabs->setCurrentWidget(m_ui->licenseTab);
    }
}
