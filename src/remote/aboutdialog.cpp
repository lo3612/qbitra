// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: 2026 lo3612
// Adapted from qBittorrent src/gui/aboutdialog.cpp at
// 9213075dd5f7b352208361c6a84c1c115efc898e (original grant: GPL-2.0-or-later).
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "aboutdialog.h"

#include <cmath>

#include <QAbstractButton>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDebug>
#include <QDirIterator>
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
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QPalette>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QStringList>
#include <QSysInfo>
#include <QStackedWidget>
#include <QStyle>
#include <QTreeWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTimer>
#include <QUrl>

#include "branding.h"
#include "qbitra_upstream.h"
#include "ui_aboutdialog.h"
#include "webapisupportwidget.h"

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

    QString canonicalDocumentPath(const QString &path)
    {
        // Preserve the original flat resource aliases without conflating equal basenames.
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

    void showDocument(QTextBrowser *browser, const QString &file)
    {
        const QUrl baseUrl(u"qrc:/qbitra/legal/"_s + file);
        const QString text = resourceText(u":/qbitra/legal/"_s + file);
        browser->document()->setBaseUrl(baseUrl);
        if (file.endsWith(u".html"))
            browser->setHtml(text);
        else if (file.endsWith(u".md"))
            browser->setMarkdown(text);
        else
            browser->setPlainText(text);
        browser->document()->setBaseUrl(baseUrl);
        updateLinkColors(browser);
    }

    QStringList standardLicenseFiles()
    {
        // An explicit inventory fails closed if a QRC entry or the entire directory disappears.
        return {u"BSD-2-Clause.txt"_s, u"CC-BY-4.0.txt"_s, u"GPL-2.0-or-later.txt"_s,
            u"GPL-3.0-only.txt"_s, u"GPL-3.0-or-later.txt"_s, u"LGPL-3.0-only.txt"_s,
            u"LGPL-3.0-or-later.txt"_s, u"LicenseRef-Artwork-Notices.txt"_s,
            u"LicenseRef-GNU-License-Document.txt"_s, u"LicenseRef-LGPL-version-unspecified.txt"_s,
            u"LicenseRef-Qt-Commercial.txt"_s, u"LicenseRef-Qt-Notices.txt"_s, u"MIT.txt"_s};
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
    about->setHtml(u"<p>%1</p><p>%2</p><p>%3</p>"_s.arg(
        tr("Independent desktop client for the qBittorrent WebAPI.").toHtmlEscaped(),
        tr("Qbitra is independently maintained by lo3612 and contributors. It is not an official qBittorrent release and is not endorsed by the qBittorrent project.").toHtmlEscaped(),
        releaseLicenseSummary())
        + u"<p><a href=\"https://github.com/lo3612/qbitra\">%1</a> · "
          u"<a href=\"https://github.com/lo3612/qbitra/issues\">%2</a><br>"
          u"<a href=\"doc/distribution.md\">%3</a> · <a href=\"doc/changelog.md\">%4</a><br>"
          u"<a href=\"qbitra:licenses\">%5</a> · <a href=\"qbitra:authors\">%6</a> · "
          u"<a href=\"qbitra:webapi\">%7</a></p>"_s.arg(
            tr("Project source").toHtmlEscaped(), tr("Report an issue").toHtmlEscaped(),
            tr("Get corresponding source code").toHtmlEscaped(), tr("Release notes").toHtmlEscaped(),
            tr("Licenses").toHtmlEscaped(), tr("Authors and Credits").toHtmlEscaped(),
            tr("Compatibility").toHtmlEscaped()));
    about->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
    updateLinkColors(about);
    auto *support = new WebAPISupportWidget(m_ui->compatibilityPage);
    support->setAccessibleName(tr("WebAPI compatibility"));
    m_ui->compatibilityLayout->addWidget(support);
    connect(m_ui->aboutNavigation, &QListWidget::currentRowChanged, this, [this](const int row)
    {
        if ((row < 0) || (row >= m_ui->aboutPages->count()))
            return;
        m_ui->aboutPages->setCurrentIndex(row);
        configureKeyboardNavigation();
    });
    for (int row = 0; row < m_ui->aboutNavigation->count(); ++row)
    {
        auto *item = m_ui->aboutNavigation->item(row);
        item->setData(Qt::AccessibleTextRole, item->text());
    }
    m_ui->aboutNavigation->setCurrentRow(0);

    auto *credits = m_ui->creditsDocument;
    credits->setAccessibleName(tr("Attribution document"));
    credits->addItem(tr("Project authors"), u"summary"_s);
    credits->addItem(tr("All authors"), u"AUTHORS"_s);
    credits->addItem(tr("qBittorrent acknowledgments"), u"src/gui/thanks.html"_s);
    credits->addItem(tr("qBittorrent translators"), u"src/gui/translators.html"_s);
    const auto showCredits = [this, credits]
    {
        if (credits->currentData().toString() == u"summary")
        {
            m_ui->textBrowserThanks->setHtml(u"<p>%1</p><p>%2</p>"_s.arg(
                tr("Qbitra: initiated by lo3612. Community contributions welcome.").toHtmlEscaped(),
                tr("qBittorrent: Christophe Dumez and contributors.").toHtmlEscaped()));
            m_ui->textBrowserThanks->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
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
    licenses->addItem(tr("Qt licenses"), u"third_party/qt/NOTICES.txt"_s);
    licenses->addItem(tr("Qt translations"), u"third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt"_s);
    licenses->addItem(tr("Artwork licenses"), u"third_party/artwork/ARTWORK_NOTICES.txt"_s);
    licenses->addItem(tr("Windows runtime"), u"third_party/windows/WINDOWS_RUNTIME_NOTICES.txt"_s);
    licenses->addItem(tr("Source code and distribution"), u"doc/distribution.md"_s);
    licenses->addItem(tr("Upstream licensing notice"), u"third_party/qbittorrent/COPYING"_s);
    licenses->addItem(tr("Current license index"), u"third_party/README.md"_s);
    licenses->addItem(tr("Qt source and license records"), u"third_party/qt/README.md"_s);
    licenses->addItem(tr("Artwork source and license records"), u"third_party/artwork/README.md"_s);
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
                    tr("Retained qBittorrent source: GPL-2.0-or-later, with its copyright notices and OpenSSL linking exception preserved; the current distribution uses GPL version 3. Qt shared libraries and plugins select LGPL-3.0-only. Qt translations and artwork retain their own terms.").toHtmlEscaped(),
                    tr("You may redistribute and modify this software under the applicable license terms. It is provided without warranty.").toHtmlEscaped())
                + u"<p><a href=\"COPYING\">%1</a> · <a href=\"THIRD_PARTY_NOTICES.md\">%2</a> · "
                  u"<a href=\"doc/distribution.md\">%3</a></p>"_s.arg(
                    tr("Licensing notice").toHtmlEscaped(),
                    tr("Third-party notices").toHtmlEscaped(), tr("Source code and distribution").toHtmlEscaped()));
            m_ui->textBrowserLicense->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
            updateLinkColors(m_ui->textBrowserLicense);
            return;
        }
        showDocument(m_ui->textBrowserLicense, licenses->currentData().toString());
    };
    connect(licenses, &QComboBox::currentIndexChanged, this, showLicense);
    showLicense();

    for (QTextBrowser *browser : {about, m_ui->textBrowserThanks, m_ui->textBrowserLicense, m_ui->textBrowserBuild})
    {
        browser->setOpenExternalLinks(false);
        browser->setOpenLinks(false);
        connect(browser, &QTextBrowser::anchorClicked, this,
            [this, browser](const QUrl &url) { openDocumentLink(browser, url); });
    }
    m_ui->textBrowserBuild->setPlainText(buildInformation());
    connect(m_ui->btnCopyVersion, &QAbstractButton::clicked, this, &AboutDialog::copyVersionsToClipboard);
    connect(m_ui->btnCopyBuild, &QAbstractButton::clicked, this, [this]
    {
        QGuiApplication::clipboard()->setText(buildInformation());
    });
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    configureKeyboardNavigation();
    updateWindowConstraints(true);
}

Remote::AboutDialog::~AboutDialog() = default;

void Remote::AboutDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if ((event->type() == QEvent::PaletteChange) || (event->type() == QEvent::FontChange)
        || (event->type() == QEvent::StyleChange))
    {
        // 等待 Qt 完成字体和调色板传播，也避免构造阶段访问未初始化控件。
        QTimer::singleShot(0, this, [this]
        {
            for (QTextBrowser *browser : findChildren<QTextBrowser *>())
                updateLinkColors(browser);
            updateWindowConstraints();
        });
    }
}

QString Remote::AboutDialog::releaseLicenseSummary() const
{
    const QString resource = u":/qbitra/legal/Qbitra.spdx.json"_s;
    QFile file(resource);
    if (!file.open(QIODevice::ReadOnly))
        return tr("Release license information unavailable: %1").arg(resource).toHtmlEscaped();
    QJsonParseError error;
    const QJsonDocument sbom = QJsonDocument::fromJson(file.readAll(), &error);
    if ((error.error != QJsonParseError::NoError) || !sbom.isObject())
        return tr("Release license information unavailable: %1").arg(resource).toHtmlEscaped();

    QString projectLicense;
    QString translationsLicense;
    for (const QJsonValue &value : sbom.object().value(u"packages"_s).toArray())
    {
        const QJsonObject package = value.toObject();
        const QString id = package.value(u"SPDXID"_s).toString();
        const QString license = package.value(u"licenseConcluded"_s).toString();
        if (id == u"SPDXRef-Package-Qbitra")
            projectLicense = license;
        else if (id == u"SPDXRef-Package-QtTranslations")
            translationsLicense = license;
    }
    if (projectLicense.isEmpty() || translationsLicense.isEmpty())
        return tr("Release license information unavailable: %1").arg(resource).toHtmlEscaped();

    const QString distribution = (translationsLicense == u"GPL-3.0-only")
        ? tr("Current distribution: GNU GPL version 3, without warranty.")
        : tr("Current distribution: see the release SBOM for applicable license terms.");
    return distribution.toHtmlEscaped() + u"<br>"_s
        + tr("Qbitra-authored code: %1. Qt standard-control translations: %2. Other components retain their own terms.")
            .arg(projectLicense, translationsLicense).toHtmlEscaped();
}

void Remote::AboutDialog::configureKeyboardNavigation()
{
    QList<QWidget *> controls {m_ui->aboutNavigation};
    switch (m_ui->aboutPages->currentIndex())
    {
    case 0:
        controls.append(m_ui->textBrowserAbout);
        break;
    case 1:
        controls.append({m_ui->licenseDocument, m_ui->textBrowserLicense});
        break;
    case 2:
        controls.append({m_ui->creditsDocument, m_ui->textBrowserThanks});
        break;
    case 3:
        controls.append(m_ui->compatibilityPage->findChild<QLineEdit *>(u"webAPISupportFilter"_s));
        controls.append(m_ui->compatibilityPage->findChild<QTreeWidget *>(u"webAPISupportTable"_s));
        controls.append(m_ui->compatibilityPage->findChild<QTextBrowser *>(u"webAPISupportDetails"_s));
        break;
    case 4:
        controls.append(m_ui->textBrowserBuild);
        break;
    default:
        break;
    }
    controls.append({m_ui->btnCopyVersion, m_ui->btnCopyBuild, m_ui->buttonBox->button(QDialogButtonBox::Close)});
    for (int index = 1; index < controls.size(); ++index)
        setTabOrder(controls.at(index - 1), controls.at(index));
    setTabOrder(controls.last(), controls.first());
}

void Remote::AboutDialog::updateWindowConstraints(const bool initial)
{
    auto *navigation = m_ui->aboutNavigation;
    const QFontMetrics metrics(font());
    const QFontMetrics navigationMetrics(navigation->font());
    int textWidth = 0;
    const int padding = navigationMetrics.horizontalAdvance(u"  "_s);
    for (int row = 0; row < navigation->count(); ++row)
    {
        auto *item = navigation->item(row);
        textWidth = qMax(textWidth, navigationMetrics.horizontalAdvance(item->text()));
        item->setSizeHint({textWidth + padding, navigationMetrics.lineSpacing() + padding});
    }
    const int navigationWidth = textWidth + padding * 2 + navigation->frameWidth() * 2
        + navigation->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, navigation);
    navigation->setFixedWidth(navigationWidth);
    const auto *display = screen();
    const QSize limit = display ? display->availableGeometry().size() * 0.9 : QSize(1280, 900);
    const QSize minimum(navigationWidth + metrics.averageCharWidth() * 45 + padding * 4,
        metrics.lineSpacing() * 20);
    setMinimumSize(minimum.boundedTo(limit));
    if (initial)
    {
        const QSize preferred(navigationWidth + metrics.averageCharWidth() * 75, metrics.lineSpacing() * 34);
        resize(preferred.expandedTo(minimumSize()).boundedTo(limit));
    }
}

QString Remote::AboutDialog::clientVersion()
{
    return QStringLiteral(QBITRA_VERSION);
}

bool Remote::AboutDialog::verifyLegalDocuments(const QString &directory)
{
    initializeLegalResources();
    QStringList files {
        u"AUTHORS"_s, u"COPYING"_s, u"COPYING.GPLv2"_s, u"COPYING.GPLv3"_s,
        u"THIRD_PARTY_NOTICES.md"_s, u"third_party/qt/NOTICES.txt"_s,
        u"third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt"_s,
        u"third_party/artwork/ARTWORK_NOTICES.txt"_s,
        u"third_party/windows/WINDOWS_RUNTIME_NOTICES.txt"_s, u"doc/distribution.md"_s,
        u"third_party/qbittorrent/COPYING"_s, u"src/gui/thanks.html"_s, u"src/gui/translators.html"_s,
        u"Qbitra.spdx.json"_s
    };
    QStringList expected = standardLicenseFiles();
    expected.sort();
    const auto licenseNames = [](const QString &path) -> QStringList
    {
        QStringList names;
        QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            names.append(QDir(path).relativeFilePath(it.next()));
        names.sort();
        return names;
    };
    // Check both inventories, not just whichever entries happen to exist at runtime.
    if ((licenseNames(u":/qbitra/legal/LICENSES"_s) != expected)
        || (licenseNames(QDir(directory).filePath(u"LICENSES"_s)) != expected))
    {
        qWarning() << "License bundle has an unexpected LICENSES inventory in" << directory;
        return false;
    }
    for (const QString &name : expected)
        files.append(u"LICENSES/"_s + name);
    for (const QString &path : files)
    {
        QFile embedded(u":/qbitra/legal/"_s + path);
        QFile deployed(QDir(directory).filePath(path));
        if (!embedded.open(QIODevice::ReadOnly) || !deployed.open(QIODevice::ReadOnly))
        {
            qWarning() << "License document is missing:" << path;
            return false;
        }
        if (embedded.readAll() != deployed.readAll())
        {
            qWarning() << "License document differs:" << path;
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
        + row(tr("Historical source import"), u"qBittorrent %1 (%2)"_s.arg(
            QStringLiteral(QBITRA_IMPORT_VERSION), QStringLiteral(QBITRA_IMPORT_COMMIT)))
        + row(tr("Stable adaptation reference"), u"qBittorrent %1 / WebAPI %2"_s.arg(
            QStringLiteral(QBITRA_REFERENCE_VERSION), QStringLiteral(QBITRA_REFERENCE_WEBAPI)))
        + row(tr("Upstream release tag"), QStringLiteral(QBITRA_REFERENCE_TAG))
        + row(tr("Upstream tag object"), QStringLiteral(QBITRA_REFERENCE_TAG_OBJECT))
        + row(tr("Upstream source commit (peeled tag)"), QStringLiteral(QBITRA_REFERENCE_COMMIT))
        + row(tr("Upstream repository"), QStringLiteral(QBITRA_UPSTREAM_REPOSITORY))
        + row(tr("Configured at (UTC)"), QStringLiteral(QBITRA_CONFIGURED_AT))
        + row(tr("Build configuration"), QStringLiteral(QBITRA_BUILD_TYPE))
        + row(tr("Source revision"), QStringLiteral(QBITRA_SOURCE_REVISION))
        + row(tr("Source modified"), QStringLiteral(QBITRA_SOURCE_DIRTY))
        + row(tr("Compiler"), compilerVersion())
        + row(tr("Qt build"), QStringLiteral(QT_VERSION_STR))
        + row(tr("Qt runtime"), QString::fromLatin1(qVersion()))
        + row(tr("Operating system"), QSysInfo::prettyProductName())
        + row(tr("Build architecture"), u"%1 (%2-bit)"_s.arg(QSysInfo::buildCpuArchitecture()).arg(QT_POINTER_SIZE * 8))
        + row(tr("Qt modules"), u"Core, Network, Gui, Widgets, Svg"_s)
        + u'\n' + tr("Build metadata is captured at CMake configuration time. A modified source tree includes changes beyond the source revision; unknown means the source state could not be determined. The version alone does not identify a release source snapshot.")
        + u'\n' + tr("Historical import and stable adaptation reference are distinct from this Qbitra build's source revision. No upstream merge is implied.")
        + u'\n' + tr("Adapted feature by feature; this is not a full merge of the upstream release or a claim that every WebAPI endpoint is implemented.")
        + u'\n' + tr("qBittorrent %1. Retained upstream code, forms and credits keep their original provenance.").arg(QStringLiteral(QBITRA_IMPORT_VERSION))
        + u'\n' + tr("WebAPI support is operation- and parameter-specific. See Compatibility for implemented routes, version requirements and limits; accepting a connection is not full API compatibility or proof of live validation.");
}

void Remote::AboutDialog::copyVersionsToClipboard() const
{
    QGuiApplication::clipboard()->setText(u"Qbitra %1\n%2: %3\n%4: %5"_s.arg(
        clientVersion(), tr("Qt runtime"), QString::fromLatin1(qVersion()),
        tr("Operating system"), QSysInfo::prettyProductName()));
}

void Remote::AboutDialog::openDocumentLink(QTextBrowser *browser, const QUrl &url)
{
    const auto reportUnavailable = [this, browser, &url]
    {
        browser->append(tr("Unable to open link: %1").arg(url.toDisplayString()).toHtmlEscaped());
    };
    if (url.isValid() && ((url.scheme() == u"http") || (url.scheme() == u"https") || (url.scheme() == u"mailto")))
    {
        if (!QDesktopServices::openUrl(url))
            reportUnavailable();
        return;
    }
    if (url == QUrl(u"qbitra:authors"_s))
    {
        m_ui->creditsDocument->setCurrentIndex(0);
        m_ui->aboutNavigation->setCurrentRow(2);
        return;
    }
    if (url == QUrl(u"qbitra:webapi"_s))
    {
        m_ui->aboutNavigation->setCurrentRow(3);
        return;
    }
    if (url == QUrl(u"qbitra:licenses"_s))
    {
        m_ui->licenseDocument->setCurrentIndex(0);
        m_ui->aboutNavigation->setCurrentRow(1);
        return;
    }

    const QUrl resolved = browser->document()->baseUrl().resolved(url).adjusted(QUrl::NormalizePathSegments);
    const QString prefix = u"/qbitra/legal/"_s;
    if ((resolved.scheme() != u"qrc") || !resolved.host().isEmpty() || resolved.hasQuery()
        || !resolved.path().startsWith(prefix))
    {
        reportUnavailable();
        return;
    }
    const QString path = canonicalDocumentPath(resolved.path().sliced(prefix.size()));
    const QFileInfo resource(u":/qbitra/legal/"_s + path);
    if (!resource.isFile())
    {
        reportUnavailable();
        return;
    }

    QTextBrowser *target = m_ui->textBrowserLicense;
    if (const int index = m_ui->creditsDocument->findData(path); index >= 0)
    {
        const QSignalBlocker blocker(m_ui->creditsDocument);
        m_ui->creditsDocument->setCurrentIndex(index);
        target = m_ui->textBrowserThanks;
        m_ui->aboutNavigation->setCurrentRow(2);
    }
    else
    {
        const QSignalBlocker blocker(m_ui->licenseDocument);
        m_ui->licenseDocument->setCurrentIndex(m_ui->licenseDocument->findData(path));
        m_ui->aboutNavigation->setCurrentRow(1);
    }
    showDocument(target, path);
    if (resolved.hasFragment())
        target->scrollToAnchor(resolved.fragment());
}
