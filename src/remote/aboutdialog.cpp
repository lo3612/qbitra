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
#include "licensepage.h"
#include "legalcontent.h"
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
    : AboutDialog({}, parent)
{
}

Remote::AboutDialog::AboutDialog(const LegalContentAccess &access, QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::AboutDialog>()}
    , m_sbom {ReleaseSbom::embedded()}
    , m_contentAccess {access}
{
    initializeLegalResources();
    m_ui->setupUi(this);
    for (auto *browser : findChildren<QTextBrowser *>())
        browser->setDocument(new LegalDocument(browser));
    m_feedback = new QWidget(this);
    auto *feedbackLayout = new QHBoxLayout(m_feedback);
    feedbackLayout->setContentsMargins(0, 0, 0, 0);
    m_linkFeedback = new QLabel(m_feedback);
    m_linkFeedback->setTextFormat(Qt::PlainText);
    m_linkFeedback->setWordWrap(true);
    m_linkFeedback->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_linkFeedback->setAccessibleName(tr("Link feedback"));
    const QString copyLinkText = documentCopyActionText(DocumentCopyMode::Link);
    m_copyLink = new QPushButton(copyLinkText, m_feedback);
    m_copyLink->setAccessibleName(copyLinkText);
    feedbackLayout->addWidget(m_linkFeedback, 1);
    feedbackLayout->addWidget(m_copyLink);
    m_ui->aboutDlgLayout->insertWidget(1, m_feedback);
    m_documentFeedback.attach(m_linkFeedback, m_copyLink, m_feedback);
    m_documentFeedback.hide();
    connect(m_copyLink, &QPushButton::clicked, this, [this]
    {
        QGuiApplication::clipboard()->setText(m_failedLink);
    });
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
        m_sbom.releaseLicenseSummary())
        + u"<p><a href=\"https://github.com/lo3612/qbitra\">%1</a> · "
          u"<a href=\"https://github.com/lo3612/qbitra/issues\">%2</a><br>"
          u"<a href=\"doc/distribution.md\">%3</a> · <a href=\"doc/changelog.md\">%4</a><br>"
          u"<a href=\"qbitra:licenses\">%5</a> · <a href=\"qbitra:authors\">%6</a> · "
          u"<a href=\"qbitra:webapi\">%7</a><br><a href=\"qbitra:credits/third-party\">%8</a></p>"_s.arg(
            tr("Project source").toHtmlEscaped(), tr("Report an issue").toHtmlEscaped(),
            tr("Get corresponding source code").toHtmlEscaped(), tr("Release notes").toHtmlEscaped(),
            tr("Licenses").toHtmlEscaped(), tr("Authors and Credits").toHtmlEscaped(),
            tr("Compatibility").toHtmlEscaped(), tr("Third-party artwork and components").toHtmlEscaped()));
    about->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
    updateLinkColors(about);
    auto *support = new WebAPISupportWidget(m_ui->compatibilityPage);
    for (auto *browser : support->findChildren<QTextBrowser *>())
    {
        const QString html = browser->toHtml();
        browser->setDocument(new LegalDocument(browser));
        browser->setHtml(html);
    }
    support->setAccessibleName(tr("WebAPI compatibility"));
    m_ui->compatibilityLayout->addWidget(support);
    const QList<Page> pageOrder {Page::Overview, Page::Licenses, Page::Credits,
        Page::Compatibility, Page::Build};
    for (int row = 0; row < m_ui->aboutNavigation->count(); ++row)
    {
        auto *item = m_ui->aboutNavigation->item(row);
        if (row < pageOrder.size())
            item->setData(Qt::UserRole, QVariant::fromValue(pageWidget(pageOrder.at(row))));
        item->setData(Qt::AccessibleTextRole, item->text());
    }
    connect(m_ui->aboutNavigation, &QListWidget::currentRowChanged, this, [this](const int row)
    {
        const auto *item = m_ui->aboutNavigation->item(row);
        QWidget *page = item ? item->data(Qt::UserRole).value<QWidget *>() : nullptr;
        if (!page || (m_ui->aboutPages->indexOf(page) < 0))
            return;
        m_ui->aboutPages->setCurrentWidget(page);
        configureKeyboardNavigation();
    });
    selectPage(Page::Overview);

    auto *credits = m_ui->creditsCategories;
    const QStringList categories {tr("Project authors"), tr("All authors"),
        tr("qBittorrent acknowledgments"), tr("qBittorrent translators"), tr("Third-party artwork and components")};
    const QStringList documents {u"summary"_s, u"AUTHORS"_s,
        u"src/gui/thanks.html"_s, u"src/gui/translators.html"_s, u"third-party"_s};
    for (int row = 0; row < categories.size(); ++row)
    {
        auto *item = new QListWidgetItem(categories.at(row), credits);
        item->setData(Qt::UserRole, documents.at(row));
        item->setData(Qt::AccessibleTextRole, item->text());
    }
    credits->setMaximumHeight(credits->fontMetrics().lineSpacing() * 7);
    connect(credits, &QListWidget::currentRowChanged, this, [this] { showCreditsCategory(); });
    credits->setCurrentRow(0);

    m_licensePage = new LicensePage(m_sbom, m_contentAccess.documentReader, m_ui->licensesPage);
    m_ui->licensesLayout->addWidget(m_licensePage);

    connect(m_licensePage, &LicensePage::documentLinkRequested, this, &AboutDialog::openDocumentLink);
    connect(m_licensePage, &LicensePage::contentChanged, this, [this]
    {
        for (auto *browser : m_licensePage->findChildren<QTextBrowser *>())
            updateLinkColors(browser);
        configureKeyboardNavigation();
    });
    for (QTextBrowser *browser : findChildren<QTextBrowser *>())
    {
        updateLinkColors(browser);
        if (m_licensePage->isAncestorOf(browser))
            continue;
        browser->setOpenExternalLinks(false);
        browser->setOpenLinks(false);
        browser->setTextInteractionFlags(browser->textInteractionFlags()
            | Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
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

QWidget *Remote::AboutDialog::pageWidget(const Page page) const
{
    switch (page)
    {
    case Page::Overview:
        return m_ui->overviewPage;
    case Page::Licenses:
        return m_ui->licensesPage;
    case Page::Credits:
        return m_ui->creditsPage;
    case Page::Compatibility:
        return m_ui->compatibilityPage;
    case Page::Build:
        return m_ui->buildPage;
    }
    return nullptr;
}

int Remote::AboutDialog::pageRow(const Page page) const
{
    QWidget *target = pageWidget(page);
    for (int row = 0; row < m_ui->aboutNavigation->count(); ++row)
        if (m_ui->aboutNavigation->item(row)->data(Qt::UserRole).value<QWidget *>() == target)
            return row;
    return -1;
}

void Remote::AboutDialog::selectPage(const Page page)
{
    m_ui->aboutNavigation->setCurrentRow(pageRow(page));
}

void Remote::AboutDialog::configureKeyboardNavigation()
{
    QList<QWidget *> controls {m_ui->aboutNavigation};
    QWidget *current = m_ui->aboutPages->currentWidget();
    if (current == m_ui->overviewPage)
        controls.append(m_ui->textBrowserAbout);
    else if (current == m_ui->licensesPage)
        controls.append(m_licensePage->keyboardControls());
    else if (current == m_ui->creditsPage)
        controls.append({m_ui->creditsCategories, m_ui->textBrowserThanks});
    else if (current == m_ui->compatibilityPage)
    {
        controls.append(m_ui->compatibilityPage->findChild<QLineEdit *>(u"webAPISupportFilter"_s));
        controls.append(m_ui->compatibilityPage->findChild<QTreeWidget *>(u"webAPISupportTable"_s));
        controls.append(m_ui->compatibilityPage->findChild<QTextBrowser *>(u"webAPISupportDetails"_s));
    }
    else if (current == m_ui->buildPage)
        controls.append(m_ui->textBrowserBuild);
    if (!m_feedback->isHidden())
        controls.append(m_copyLink);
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
    const auto *credits = m_ui->creditsCategories;
    const QFontMetrics creditsMetrics(credits->font());
    int creditsTextWidth = 0;
    for (int row = 0; row < credits->count(); ++row)
        creditsTextWidth = qMax(creditsTextWidth, creditsMetrics.horizontalAdvance(credits->item(row)->text()));
    const int contentWidth = qMax(metrics.averageCharWidth() * 45, creditsTextWidth + padding * 2
        + credits->frameWidth() * 2 + credits->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, credits));
    const auto outerMargins = m_ui->aboutDlgLayout->contentsMargins();
    const auto pageMargins = m_ui->creditsLayout->contentsMargins();
    const int layoutWidth = outerMargins.left() + outerMargins.right() + pageMargins.left()
        + pageMargins.right() + m_ui->contentLayout->spacing();
    const QSize minimum(navigationWidth + contentWidth + layoutWidth + padding * 2, metrics.lineSpacing() * 20);
    setMinimumSize(minimum.boundedTo(limit));
    if (initial)
    {
        // 默认尺寸兼顾许可证页的双栏阅读；大字体下继续按字体度量放大，并受屏幕 90% 上限约束。
        const QSize preferred(qMax(920, navigationWidth + metrics.averageCharWidth() * 75),
            qMax(680, metrics.lineSpacing() * 34));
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
        + u'\n' + tr("WebAPI support is operation- and parameter-specific. See the Compatibility page for implemented routes, version requirements and limits; accepting a connection is not full API compatibility or proof of live validation.");
}

void Remote::AboutDialog::copyVersionsToClipboard() const
{
    QGuiApplication::clipboard()->setText(u"Qbitra %1\n%2: %3\n%4: %5"_s.arg(
        clientVersion(), tr("Qt runtime"), QString::fromLatin1(qVersion()),
        tr("Operating system"), QSysInfo::prettyProductName()));
}

void Remote::AboutDialog::showCreditsCategory()
{
    const auto *item = m_ui->creditsCategories->currentItem();
    if (!item)
        return;
    const QString path = item->data(Qt::UserRole).toString();
    auto *reader = m_ui->textBrowserThanks;
    if ((path != u"summary") && (path != u"third-party"))
    {
        showAttributionDocument(reader, path);
        configureKeyboardNavigation();
        return;
    }
    QString html;
    if (path == u"summary")
        html = u"<p>%1</p><p>%2</p><p>%3</p><p><a href=\"AUTHORS\">%4</a></p>"_s.arg(
            tr("Qbitra: initiated by lo3612. Community contributions welcome.").toHtmlEscaped(),
            tr("Contributors retain copyright in their contributions; see AUTHORS for the original records.").toHtmlEscaped(),
            tr("qBittorrent: Christophe Dumez and contributors.").toHtmlEscaped(),
            tr("Read original AUTHORS").toHtmlEscaped());
    else
    {
        const auto components = m_sbom.components();
        html = u"<p>%1</p>"_s.arg(tr("Component names and license expressions below come from the release SBOM. Follow a component link for its license and attribution notices.").toHtmlEscaped());
        for (const ReleaseComponent &component : components)
        {
            if (component.id == u"SPDXRef-Package-Qbitra")
                continue;
            html += u"<p><a href=\"qbitra:component?spdx=%1\">%2</a><br>%3</p>"_s.arg(
                QString::fromLatin1(QUrl::toPercentEncoding(component.id)).toHtmlEscaped(),
                component.name.toHtmlEscaped(), component.licenseConcluded.toHtmlEscaped());
        }
        if (components.isEmpty())
            html += u"<p>%1</p>"_s.arg(tr("Release component information unavailable: %1")
                .arg(u":/qbitra/legal/Qbitra.spdx.json"_s).toHtmlEscaped());
    }
    reader->setHtml(html);
    reader->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
    if (m_failedLink.startsWith(u":/qbitra/legal/"))
        m_documentFeedback.hide();
    updateLinkColors(reader);
    configureKeyboardNavigation();
}

void Remote::AboutDialog::showAttributionDocument(QTextBrowser *browser, const QString &path)
{
    const LegalDocumentDisplay display = displayLegalDocument(browser, path, m_contentAccess.documentReader);
    if (!display.available)
    {
        m_failedLink = display.resourcePath;
        m_documentFeedback.show(display.message, DocumentCopyMode::ResourcePath);
        configureKeyboardNavigation();
    }
    else if (m_failedLink.startsWith(u":/qbitra/legal/"))
        m_documentFeedback.hide();
    updateLinkColors(browser);
}

void Remote::AboutDialog::reportLinkError(const QUrl &url)
{
    m_failedLink = url.toString(QUrl::FullyEncoded);
    m_documentFeedback.show(tr("Unable to open link: %1").arg(url.toDisplayString()),
        DocumentCopyMode::Link);
    configureKeyboardNavigation();
}

void Remote::AboutDialog::openDocumentLink(QTextBrowser *browser, const QUrl &url)
{
    const auto reportUnavailable = [this, &url] { reportLinkError(url); };
    if (url.isValid() && ((url.scheme() == u"http") || (url.scheme() == u"https") || (url.scheme() == u"mailto")))
    {
        if (!(m_contentAccess.linkOpener ? m_contentAccess.linkOpener(url) : QDesktopServices::openUrl(url)))
            reportUnavailable();
        return;
    }
    if (url.isValid() && (url.scheme() == u"qbitra") && url.authority().isEmpty()
        && !url.hasQuery() && !url.hasFragment())
    {
        const QStringList targets {u"credits/summary"_s, u"credits/authors"_s,
            u"credits/acknowledgments"_s, u"credits/translators"_s, u"credits/third-party"_s};
        const QString target = url.path(QUrl::FullyEncoded);
        const int row = (target == u"authors") ? 0 : targets.indexOf(target);
        if (row >= 0)
        {
            const QSignalBlocker blocker(m_ui->creditsCategories);
            m_ui->creditsCategories->setCurrentRow(row);
            showCreditsCategory();
            selectPage(Page::Credits);
            return;
        }
    }
    if (url == QUrl(u"qbitra:webapi"_s))
    {
        selectPage(Page::Compatibility);
        return;
    }
    if (url == QUrl(u"qbitra:licenses"_s))
    {
        m_licensePage->resetSelection();
        selectPage(Page::Licenses);
        return;
    }

    if (m_licensePage->openComponent(url) || m_licensePage->openLicense(url))
    {
        selectPage(Page::Licenses);
        return;
    }
    const QString path = legalDocumentPath(browser->document()->baseUrl(), url);
    if (path.isEmpty())
    {
        reportUnavailable();
        return;
    }

    QTextBrowser *target = m_licensePage->documentReader();
    int category = -1;
    for (int row = 0; row < m_ui->creditsCategories->count(); ++row)
        if (m_ui->creditsCategories->item(row)->data(Qt::UserRole).toString() == path)
            category = row;
    if (category >= 0)
    {
        const QSignalBlocker blocker(m_ui->creditsCategories);
        m_ui->creditsCategories->setCurrentRow(category);
        target = m_ui->textBrowserThanks;
        selectPage(Page::Credits);
    }
    else
    {
        selectPage(Page::Licenses);
    }
    if (target == m_licensePage->documentReader())
        m_licensePage->showDocument(QUrl(u"qrc:/qbitra/legal/"_s + path));
    else
        showAttributionDocument(target, path);
    if (url.hasFragment())
        target->scrollToAnchor(url.fragment());
}
