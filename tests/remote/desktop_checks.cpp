// SPDX-License-Identifier: GPL-3.0-or-later

#include "remote/aboutdialog.h"
#include "remote/credentialstore.h"
#include "remote/localization.h"
#include "remote/licensepage.h"
#include "remote/mainwindow.h"
#include "remote/optionsdialog.h"
#include "remote/serverprofiles.h"
#define main qbitraEntryPoint
#include "remote/main.cpp"
#undef main

#include <cmath>

#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QScreen>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QSysInfo>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextFragment>
#include <QTreeView>
#include <QTreeWidget>

#include "qbitra_upstream.h"
#include "remote/apicompatibilitycatalog.h"
#include "remote/webapisupportwidget.h"

namespace
{
    using Activation = Remote::TorrentActivation;
    const QString magnet = u"magnet:?xt=urn:btih:0000000000000000000000000000000000000000&dn=Test"_s;

    bool save(const QString &path, const QByteArray &contents)
    {
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return false;
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && (file.write(contents) == contents.size());
    }

    QJsonObject torrent(double progress, qint64 remaining, qint64 completion, const QString &state)
    {
        return {{u"name"_s, u"Torrent"_s}, {u"progress"_s, progress}, {u"amount_left"_s, remaining},
            {u"completion_on"_s, completion}, {u"state"_s, state}};
    }

    double luminance(const QColor &color)
    {
        const auto linear = [](const double value) -> double
        {
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
    }

    class AppearanceFixture final
    {
    public:
        AppearanceFixture(const bool dark, const bool largeFont)
            : m_previousFont(qApp->font())
            , m_previousStyle(Remote::styleChoice())
            , m_previousScheme(Remote::colorScheme())
        {
            Remote::initializeAppearance();
            Remote::setStyleChoice(Remote::StyleChoice::Fusion);
            Remote::setColorScheme(dark ? Remote::ColorScheme::Dark : Remote::ColorScheme::Light);
            if (largeFont)
            {
                QFont font = m_previousFont;
                font.setPointSizeF(qMax(9.0, font.pointSizeF()) * 1.5);
                qApp->setFont(font);
            }
        }

        ~AppearanceFixture()
        {
            qApp->setFont(m_previousFont);
            Remote::setStyleChoice(m_previousStyle);
            Remote::setColorScheme(m_previousScheme);
        }

    private:
        QFont m_previousFont;
        Remote::StyleChoice m_previousStyle;
        Remote::ColorScheme m_previousScheme;
    };
}

class ExternalLinkRecorder final : public QObject
{
    Q_OBJECT

public:
    ExternalLinkRecorder()
    {
        QDesktopServices::setUrlHandler(u"http"_s, this, "open");
        QDesktopServices::setUrlHandler(u"https"_s, this, "open");
        QDesktopServices::setUrlHandler(u"mailto"_s, this, "open");
    }

    ~ExternalLinkRecorder() override
    {
        QDesktopServices::unsetUrlHandler(u"http"_s);
        QDesktopServices::unsetUrlHandler(u"https"_s);
        QDesktopServices::unsetUrlHandler(u"mailto"_s);
    }

    QList<QUrl> urls;

public slots:
    void open(const QUrl &url) { urls.append(url); }
};

class DesktopChecks final : public QObject
{
    Q_OBJECT

private slots:
    void sharedConnectionSettingsRules()
    {
        Remote::ServerProfile profile;
        profile.name = u"Example"_s;
        profile.host = u"localhost"_s;
        profile.username = u"user"_s;
        QString error;
        Remote::ServerProfileField field = Remote::ServerProfileField::Name;
        QVERIFY(Remote::isValidServerProfile(profile, &error, &field));
        QCOMPARE(field, Remote::ServerProfileField::None);
        profile.name.clear();
        QVERIFY(!Remote::isValidServerProfile(profile, &error, &field));
        QCOMPARE(field, Remote::ServerProfileField::Name);
        profile.name = u"Example"_s;
        profile.host = u"invalid/host"_s;
        QVERIFY(!Remote::isValidServerProfile(profile, &error, &field));
        QCOMPARE(field, Remote::ServerProfileField::Host);
        profile.host = u"localhost"_s;
        profile.webUiPath = u"//invalid"_s;
        QVERIFY(!Remote::isValidServerProfile(profile, &error, &field));
        QCOMPARE(field, Remote::ServerProfileField::WebUiPath);
        profile.webUiPath.clear();
        profile.username.clear();
        QVERIFY(!Remote::isValidServerProfile(profile, &error, &field));
        QCOMPARE(field, Remote::ServerProfileField::Username);
    }

    void developmentVersion()
    {
        QCOMPARE(Remote::AboutDialog::clientVersion(), QStringLiteral(QBITRA_EXPECTED_VERSION));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"QBITRA_SINGLE_INSTANCE_SETTINGS"_s, dir.path());
        child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(), {u"--version"_s});
        QVERIFY(child.waitForFinished(10000));
        QCOMPARE(child.exitCode(), 0);
        QCOMPARE(QString::fromUtf8(child.readAllStandardOutput()).trimmed(),
            u"Qbitra "_s + QStringLiteral(QBITRA_EXPECTED_VERSION));
    }

    void upstreamBuildMetadata()
    {
        QFile input(QStringLiteral(QBITRA_TEST_BUILD_INFO));
        QVERIFY(input.open(QIODevice::ReadOnly));
        const auto build = QJsonDocument::fromJson(input.readAll()).object();
        QCOMPARE(build.value(u"version"_s).toString(), Remote::AboutDialog::clientVersion());
        QCOMPARE(build.value(u"upstreamBaseline"_s).toString(), QStringLiteral(QBITRA_IMPORT_COMMIT));
        QCOMPARE(build.value(u"configuredAtUtc"_s).toString(), QStringLiteral(QBITRA_CONFIGURED_AT));
        const auto imported = build.value(u"historicalImport"_s).toObject();
        QCOMPARE(imported.value(u"version"_s).toString(), QStringLiteral(QBITRA_IMPORT_VERSION));
        QCOMPARE(imported.value(u"commit"_s).toString(), QStringLiteral(QBITRA_IMPORT_COMMIT));
        const auto reference = build.value(u"stableUpstreamReference"_s).toObject();
        QCOMPARE(reference.value(u"repository"_s).toString(), QStringLiteral(QBITRA_UPSTREAM_REPOSITORY));
        QCOMPARE(reference.value(u"version"_s).toString(), QStringLiteral(QBITRA_REFERENCE_VERSION));
        QCOMPARE(reference.value(u"tag"_s).toString(), QStringLiteral(QBITRA_REFERENCE_TAG));
        QCOMPARE(reference.value(u"tagObject"_s).toString(), QStringLiteral(QBITRA_REFERENCE_TAG_OBJECT));
        QCOMPARE(reference.value(u"commit"_s).toString(), QStringLiteral(QBITRA_REFERENCE_COMMIT));
        QCOMPARE(reference.value(u"webapiVersion"_s).toString(), QStringLiteral(QBITRA_REFERENCE_WEBAPI));
        QVERIFY(QStringLiteral(QBITRA_IMPORT_COMMIT) != QStringLiteral(QBITRA_REFERENCE_COMMIT));
    }

    void aboutIdentityAndOfflineSupport_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("largeFont");
        QTest::newRow("english-light") << u"en"_s << false << false;
        QTest::newRow("chinese-light") << u"zh_CN"_s << false << false;
        QTest::newRow("english-dark") << u"en"_s << true << false;
        QTest::newRow("chinese-dark") << u"zh_CN"_s << true << false;
        QTest::newRow("english-large") << u"en"_s << false << true;
        QTest::newRow("chinese-large") << u"zh_CN"_s << true << true;
    }

    void aboutIdentityAndOfflineSupport()
    {
        QFETCH(QString, language);
        QFETCH(bool, dark);
        QFETCH(bool, largeFont);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        AppearanceFixture appearance(dark, largeFont);
        Remote::AboutDialog about;
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>(u"aboutPages"_s);
        auto *logo = about.findChild<QLabel *>(u"logo"_s);
        auto *name = about.findChild<QLabel *>(u"labelName"_s);
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        auto *build = about.findChild<QTextBrowser *>(u"textBrowserBuild"_s);
        auto *copyVersion = about.findChild<QPushButton *>(u"btnCopyVersion"_s);
        auto *copyBuild = about.findChild<QPushButton *>(u"btnCopyBuild"_s);
        auto *support = about.findChild<Remote::WebAPISupportWidget *>();
        auto *filter = about.findChild<QLineEdit *>(u"webAPISupportFilter"_s);
        auto *table = about.findChild<QTreeWidget *>(u"webAPISupportTable"_s);
        auto *details = about.findChild<QTextBrowser *>(u"webAPISupportDetails"_s);
        auto *summary = about.findChild<QLabel *>(u"webAPISupportSummary"_s);
        QVERIFY(navigation && pages && logo && name && overview && build && copyVersion && copyBuild
            && support && filter && table && details && summary);
        const bool chinese = language == u"zh_CN";
        const QStringList labels {
            chinese ? u"概览"_s : u"Overview"_s,
            chinese ? u"许可证"_s : u"Licenses"_s,
            chinese ? u"作者与致谢"_s : u"Authors and Credits"_s,
            chinese ? u"兼容性"_s : u"Compatibility"_s,
            chinese ? u"构建信息"_s : u"Build Information"_s
        };
        const QStringList pageNames {
            u"overviewPage"_s, u"licensesPage"_s, u"creditsPage"_s,
            u"compatibilityPage"_s, u"buildPage"_s
        };
        QCOMPARE(navigation->count(), 5);
        QCOMPARE(pages->count(), 5);
        for (int row = 0; row < 5; ++row)
        {
            QCOMPARE(navigation->item(row)->text(), labels.at(row));
            QCOMPARE(pages->widget(row)->objectName(), pageNames.at(row));
            QVERIFY(!pages->widget(row)->accessibleName().isEmpty());
        }
        QCOMPARE(navigation->currentRow(), 0);
        QCOMPARE(pages->currentIndex(), 0);
        QVERIFY(!navigation->accessibleName().isEmpty());
        QVERIFY(!pages->accessibleName().isEmpty());
        QVERIFY(!logo->pixmap().isNull());
        QVERIFY(name->text().contains(u"Qbitra "_s + Remote::AboutDialog::clientVersion()));
        const QString overviewText = overview->toPlainText();
        const QString buildText = build->toPlainText();
        QVERIFY(!overview->accessibleName().isEmpty());
        QVERIFY(!build->accessibleName().isEmpty());
        QVERIFY(!copyVersion->accessibleName().isEmpty());
        QVERIFY(!copyBuild->accessibleName().isEmpty());
        QVERIFY(overviewText.contains(chinese ? u"独立桌面客户端"_s : u"Independent desktop client"_s));
        QVERIFY(overviewText.contains(chinese ? u"并非 qBittorrent 官方发行版"_s : u"not an official qBittorrent release"_s));

        // 概览许可摘要来自内嵌发行 SBOM，不在窗口中重复维护组件许可事实。
        QFile sbomFile(u":/qbitra/legal/Qbitra.spdx.json"_s);
        QVERIFY(sbomFile.open(QIODevice::ReadOnly));
        const QJsonObject sbom = QJsonDocument::fromJson(sbomFile.readAll()).object();
        QHash<QString, QString> concludedLicenses;
        for (const QJsonValue &value : sbom.value(u"packages"_s).toArray())
        {
            const QJsonObject package = value.toObject();
            concludedLicenses.insert(package.value(u"SPDXID"_s).toString(),
                package.value(u"licenseConcluded"_s).toString());
        }
        const QString projectLicense = concludedLicenses.value(u"SPDXRef-Package-Qbitra"_s);
        const QString translationsLicense = concludedLicenses.value(u"SPDXRef-Package-QtTranslations"_s);
        QVERIFY(!projectLicense.isEmpty());
        QVERIFY(!translationsLicense.isEmpty());
        QVERIFY(overviewText.contains(projectLicense));
        QVERIFY(overviewText.contains(translationsLicense));
        QVERIFY(overviewText.contains(chinese ? u"GNU GPL 第 3 版"_s : u"GNU GPL version 3"_s));
        QVERIFY(overviewText.contains(chinese ? u"非正式摘要（非法律文本）"_s : u"Informal summary (not legal text)"_s));
        QVERIFY(!buildText.contains(u"WebAPI Support tab"_s));
        QVERIFY(buildText.contains(chinese ? u"“兼容性”页面"_s : u"Compatibility page"_s));

        QStringList overviewHrefs;
        for (QTextBlock block = overview->document()->begin(); block.isValid(); block = block.next())
        {
            for (auto it = block.begin(); !it.atEnd(); ++it)
            {
                const QTextFragment fragment = it.fragment();
                if (!fragment.isValid() || !fragment.charFormat().isAnchor())
                    continue;
                QVERIFY(!fragment.text().trimmed().isEmpty());
                overviewHrefs.append(fragment.charFormat().anchorHref());
            }
        }
        for (const QString &href : {u"https://github.com/lo3612/qbitra"_s,
                 u"https://github.com/lo3612/qbitra/issues"_s,
                 u"doc/distribution.md"_s, u"doc/changelog.md"_s,
                 u"qbitra:licenses"_s, u"qbitra:authors"_s, u"qbitra:webapi"_s})
            QVERIFY2(overviewHrefs.contains(href), qPrintable(href));

        // 历史导入、适配参考与源码构建详情应留在构建信息页。
        for (const auto &value : {QStringLiteral(QBITRA_IMPORT_VERSION), QStringLiteral(QBITRA_IMPORT_COMMIT),
                 QStringLiteral(QBITRA_REFERENCE_VERSION), QStringLiteral(QBITRA_REFERENCE_WEBAPI),
                 QStringLiteral(QBITRA_REFERENCE_COMMIT), QStringLiteral(QBITRA_REFERENCE_TAG),
                 QStringLiteral(QBITRA_REFERENCE_TAG_OBJECT), QStringLiteral(QBITRA_CONFIGURED_AT)})
        {
            QVERIFY2(!overviewText.contains(value), qPrintable(value));
            if (value != QStringLiteral(QBITRA_IMPORT_VERSION) && value != QStringLiteral(QBITRA_REFERENCE_VERSION)
                && value != QStringLiteral(QBITRA_REFERENCE_WEBAPI))
                QVERIFY2(buildText.contains(value), qPrintable(value));
        }
        for (const auto &value : {QStringLiteral(QBITRA_IMPORT_VERSION), QStringLiteral(QBITRA_REFERENCE_VERSION),
                 QStringLiteral(QBITRA_REFERENCE_WEBAPI)})
            QVERIFY(buildText.contains(value));
        QVERIFY(!buildText.contains(u"4.0.0 to 5.3.0"));
        QVERIFY(!buildText.contains(u"4.0.0 至 5.3.0"));
        QVERIFY(buildText.contains(chinese ? u"历史源码导入"_s : u"Historical source import"_s));
        QVERIFY(buildText.contains(chinese ? u"稳定适配参考"_s : u"Stable adaptation reference"_s));
        // Screenshot runs on Windows must leave the desktop clipboard alone.
        if (QGuiApplication::platformName() == u"offscreen")
        {
            copyVersion->click();
            const QString versionText = QGuiApplication::clipboard()->text();
            QVERIFY(versionText.contains(Remote::AboutDialog::clientVersion()));
            QVERIFY(versionText.contains(QString::fromLatin1(qVersion())));
            QVERIFY(versionText.contains(QSysInfo::prettyProductName()));
            QVERIFY(!versionText.contains(QStringLiteral(QBITRA_IMPORT_COMMIT)));
            QVERIFY(!versionText.contains(QStringLiteral(QBITRA_CONFIGURED_AT)));
            copyBuild->click();
            QCOMPARE(QGuiApplication::clipboard()->text(), buildText);
        }
        QCOMPARE(table->topLevelItemCount(), Remote::apiEndpointCatalog().size() + Remote::apiParameterCatalog().size());
        const auto visibleRows = [table]
        {
            int count = 0;
            for (int index = 0; index < table->topLevelItemCount(); ++index)
                count += !table->topLevelItem(index)->isHidden();
            return count;
        };
        const int total = visibleRows();
        QVERIFY(summary->text().contains(QStringLiteral(QBITRA_REFERENCE_WEBAPI)));
        QCOMPARE(table->columnCount(), 4);
        QCOMPARE(table->headerItem()->text(0), chinese ? u"功能"_s : u"Function"_s);
        QCOMPARE(table->headerItem()->text(1), chinese ? u"参考路由"_s : u"Reference route"_s);
        QCOMPARE(table->headerItem()->text(2), chinese ? u"客户端要求"_s : u"Client requirement"_s);
        QCOMPARE(table->headerItem()->text(3), chinese ? u"客户端用途"_s : u"Client use"_s);
        emit overview->anchorClicked(QUrl(u"qbitra:webapi"_s));
        QCOMPARE(navigation->currentRow(), 3);
        QCOMPARE(pages->currentWidget()->objectName(), u"compatibilityPage"_s);
        about.show();
        QVERIFY(about.isVisible());
        QTest::qWait(50);
        const QSize maximumInitial = about.screen()->availableGeometry().size() * 0.9;
        QVERIFY(about.width() <= maximumInitial.width());
        QVERIFY(about.height() <= maximumInitial.height());
        const QSize initialSize = about.size();
        about.resize(about.minimumSize());
        QCoreApplication::processEvents();
        QVERIFY(navigation->width() >= navigation->sizeHintForColumn(0));
        QVERIFY(!navigation->horizontalScrollBar()->isVisible());
        for (int row = 0; row < navigation->count(); ++row)
        {
            QVERIFY(navigation->fontMetrics().horizontalAdvance(navigation->item(row)->text())
                <= navigation->viewport()->width());
        }
        about.resize(initialSize);
        for (const QTextBrowser *browser : {overview, about.findChild<QTextBrowser *>(u"textBrowserLicense"_s),
                 about.findChild<QTextBrowser *>(u"textBrowserThanks"_s), build})
        {
            QVERIFY(browser);
            for (QTextBlock block = browser->document()->begin(); block.isValid(); block = block.next())
            {
                for (auto it = block.begin(); !it.atEnd(); ++it)
                {
                    const QTextCharFormat format = it.fragment().charFormat();
                    if (!format.isAnchor())
                        continue;
                    const double foreground = luminance(format.foreground().color()) + 0.05;
                    const double background = luminance(browser->palette().color(QPalette::Base)) + 0.05;
                    QVERIFY(qMax(foreground, background) / qMin(foreground, background) >= 4.5);
                    QVERIFY(format.fontUnderline());
                }
            }
        }
        const QString folder = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
        const auto screenshot = [&](const QString &page)
        {
            return folder.isEmpty() || about.grab().save(folder + u"/about-%1-%2.png"_s.arg(
                QString::fromLatin1(QTest::currentDataTag()), page));
        };
        QVERIFY(screenshot(u"support"_s));
        filter->setText(u"/api/v2/torrents/fetchMetadata"_s);
        QVERIFY(visibleRows() > 0);
        QVERIFY(visibleRows() < total);
        QVERIFY(!details->toPlainText().isEmpty());
        QVERIFY(screenshot(u"filtered"_s));
        filter->setText(u"/command/setLabel"_s);
        QVERIFY(visibleRows() > 0);
        QVERIFY(details->toPlainText().contains(u"6–9"));
        QVERIFY(details->toPlainText().contains(u"/command/setLabel"));
        QVERIFY(details->toPlainText().contains(u"/command/setCategory"));
        filter->setText(u"no<endpoint>&\""_s);
        QCOMPARE(visibleRows(), 0);
        filter->clear();
        QCOMPARE(visibleRows(), total);
        navigation->setCurrentRow(0);
        QCOMPARE(pages->currentIndex(), 0);
        QVERIFY(screenshot(u"overview"_s));
        navigation->setCurrentRow(4);
        QCOMPARE(pages->currentIndex(), 4);
        QVERIFY(screenshot(u"build"_s));
        about.close();
    }

    void aboutShellNavigationAndWindowBehavior()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        const QFont previousFont = qApp->font();
        const auto restore = qScopeGuard([&] { qApp->setFont(previousFont); });
        Remote::initializeAppearance();
        Remote::AboutDialog about;
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>(u"aboutPages"_s);
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        auto *copyVersion = about.findChild<QPushButton *>(u"btnCopyVersion"_s);
        auto *copyBuild = about.findChild<QPushButton *>(u"btnCopyBuild"_s);
        auto *licenseDocument = pages->widget(1)->findChild<QTreeWidget *>();
        auto *licenseSummary = pages->widget(1)->findChild<QTextBrowser *>();
        QVERIFY(licenseSummary);
        auto *licenseText = about.findChild<QTextBrowser *>(u"textBrowserLicense"_s);
        auto *creditsDocument = about.findChild<QStackedWidget *>()->widget(2)->findChild<QListWidget *>();
        auto *creditsText = about.findChild<QTextBrowser *>(u"textBrowserThanks"_s);
        auto *support = about.findChild<Remote::WebAPISupportWidget *>();
        auto *compatibilityPage = about.findChild<QWidget *>(u"compatibilityPage"_s);
        QVERIFY(navigation && pages && overview && copyVersion && copyBuild && licenseDocument && licenseText
            && creditsDocument && creditsText && support && compatibilityPage);
        QVERIFY(!support->accessibleName().isEmpty());
        QVERIFY(!licenseDocument->accessibleName().isEmpty());
        QVERIFY(!licenseText->accessibleName().isEmpty());
        QVERIFY(!creditsDocument->accessibleName().isEmpty());
        QVERIFY(!creditsText->accessibleName().isEmpty());

        about.show();
        QVERIFY(about.isVisible());
        QTest::qWait(50);
        const QRect available = about.screen()->availableGeometry();
        QVERIFY2(about.width() <= qRound(available.width() * 0.9), qPrintable(QString::number(about.width())));
        QVERIFY2(about.height() <= qRound(available.height() * 0.9), qPrintable(QString::number(about.height())));
        const QSize expectedInitial = QSize(920, 680).expandedTo(about.minimumSize())
            .boundedTo(about.screen()->availableGeometry().size() * 0.9);
        QCOMPARE(about.size(), expectedInitial);
        QVERIFY(about.minimumWidth() > 0);
        QVERIFY(about.minimumHeight() > 0);

        const QStringList pageNames {
            u"overviewPage"_s, u"licensesPage"_s, u"creditsPage"_s,
            u"compatibilityPage"_s, u"buildPage"_s
        };
        for (int row = 0; row < pageNames.size(); ++row)
        {
            navigation->setCurrentRow(row);
            QCoreApplication::processEvents();
            QCOMPARE(pages->currentIndex(), row);
            QCOMPARE(pages->currentWidget()->objectName(), pageNames.at(row));
            QVERIFY(pages->currentWidget()->isVisible());
        }
        navigation->setCurrentRow(1);
        QVERIFY(licenseDocument->isVisible() && licenseText->isVisible());
        auto *licenseSplitter = qobject_cast<QSplitter *>(licenseDocument->parentWidget());
        QVERIFY(licenseSplitter);
        QCoreApplication::processEvents();
        const QList<int> licenseSizes = licenseSplitter->sizes();
        QCOMPARE(licenseSizes.size(), 2);
        QVERIFY(licenseSizes.at(0) > 0 && licenseSizes.at(1) > 0);
        QVERIFY2(qAbs(licenseSizes.at(0) * 3 - licenseSizes.at(1) * 2) <= 3,
            qPrintable(QStringLiteral("%1:%2").arg(licenseSizes.at(0)).arg(licenseSizes.at(1))));
        navigation->setCurrentRow(2);
        QVERIFY(creditsDocument->isVisible() && creditsText->isVisible());
        navigation->setCurrentRow(3);
        QVERIFY(support->isVisible());

        about.resize(about.minimumSize());
        QCoreApplication::processEvents();
        QVERIFY(navigation->width() >= navigation->sizeHintForColumn(0));
        QVERIFY(!navigation->horizontalScrollBar()->isVisible());
        QVERIFY(pages->currentWidget()->width() > 0);

        const QList<QWidget *> pageEntries {overview, licenseSummary, creditsDocument,
            compatibilityPage->findChild<QLineEdit *>(u"webAPISupportFilter"_s),
            about.findChild<QTextBrowser *>(u"textBrowserBuild"_s)};
        for (int row = 0; row < pageEntries.size(); ++row)
        {
            navigation->setCurrentRow(row);
            navigation->setFocus();
            QTRY_VERIFY(navigation->hasFocus());
            QTest::keyClick(navigation, Qt::Key_Tab);
            QTRY_COMPARE(QApplication::focusWidget(), pageEntries.at(row));
            // 富文本的 Tab 可先遍历页内链接；不能跳入其他隐藏页面。
            int steps = 0;
            while ((QApplication::focusWidget() != copyVersion) && (steps++ < 32))
            {
                QWidget *focused = QApplication::focusWidget();
                QVERIFY(focused);
                QVERIFY(pages->currentWidget()->isAncestorOf(focused));
                QTest::keyClick(focused, Qt::Key_Tab);
            }
            QCOMPARE(QApplication::focusWidget(), copyVersion);
            QTest::keyClick(copyVersion, Qt::Key_Tab);
            QTRY_COMPARE(QApplication::focusWidget(), copyBuild);
        }

        navigation->setFocus();
        QTRY_VERIFY(navigation->hasFocus());
        QTest::keyClick(navigation, Qt::Key_Escape);
        QTRY_VERIFY(!about.isVisible());
    }

    void releaseSbomComponentView()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog about;
        auto *navigation = about.findChild<QListWidget *>();
        QVERIFY(navigation);
        navigation->setCurrentRow(1);
        auto *page = about.findChild<QStackedWidget *>()->currentWidget();
        auto *tree = page->findChild<QTreeWidget *>();
        QVERIFY2(tree, "The license page must show SBOM components, not a document combo box");
        QCOMPARE(tree->topLevelItemCount(), 6);
        QFile sbom(u":/qbitra/legal/Qbitra.spdx.json"_s);
        QVERIFY(sbom.open(QIODevice::ReadOnly));
        const auto packages = QJsonDocument::fromJson(sbom.readAll()).object().value(u"packages"_s).toArray();
        int components = 0;
        for (int group = 0; group < tree->topLevelItemCount(); ++group)
        {
            const auto *item = tree->topLevelItem(group);
            components += item->childCount();
            QVERIFY(!item->text(0).isEmpty());
        }
        QCOMPARE(components, packages.size());
        for (const auto &value : packages)
        {
            const auto package = value.toObject();
            const auto matches = tree->findItems(package.value(u"SPDXID"_s).toString(),
                Qt::MatchExactly | Qt::MatchRecursive, 1);
            QCOMPARE(matches.size(), 1);
            QCOMPARE(matches.first()->text(2), package.value(u"licenseConcluded"_s).toString());
        }
        QVERIFY(!page->findChild<QComboBox *>());
    }

    void releaseSbomIdFilter()
    {
        Remote::AboutDialog about;
        auto *navigation = about.findChild<QListWidget *>();
        QVERIFY(navigation);
        navigation->setCurrentRow(1);
        auto *page = about.findChild<QStackedWidget *>()->currentWidget();
        auto *tree = page->findChild<QTreeWidget *>();
        auto *filter = page->findChild<QLineEdit *>();
        QVERIFY(tree);
        QVERIFY2(filter, "Components must be searchable by SPDX ID or license ID");
        about.show();
        filter->setFocus();
        QTest::keyClicks(filter, "spdxref-package-qtbase");
        const auto visibleIds = [tree]
        {
            QStringList ids;
            for (int row = 0; row < tree->topLevelItemCount(); ++row)
                for (int child = 0; child < tree->topLevelItem(row)->childCount(); ++child)
                {
                    const auto *item = tree->topLevelItem(row)->child(child);
                    if (!item->isHidden())
                        ids.append(item->text(1));
                }
            return ids;
        };
        QCOMPARE(visibleIds(), QStringList {u"SPDXRef-Package-QtBase"_s});
        QCOMPARE(tree->currentItem()->text(1), u"SPDXRef-Package-QtBase"_s);
        filter->selectAll();
        QTest::keyClicks(filter, "LicenseRef-Qt-Commercial");
        QCOMPARE(visibleIds(), (QStringList {u"SPDXRef-Package-QtBase"_s, u"SPDXRef-Package-QtSvg"_s}));
        for (const auto &id : visibleIds())
            QCOMPARE(tree->findItems(id, Qt::MatchExactly | Qt::MatchRecursive, 1).first()->text(2), u"LGPL-3.0-only"_s);
        filter->setText(u"not-a-license"_s);
        QVERIFY(visibleIds().isEmpty());
        QVERIFY(!tree->currentItem());
        filter->clear();
        QFile sbom(u":/qbitra/legal/Qbitra.spdx.json"_s);
        QVERIFY(sbom.open(QIODevice::ReadOnly));
        QCOMPARE(visibleIds().size(), QJsonDocument::fromJson(sbom.readAll()).object().value(u"packages"_s).toArray().size());
    }

    void releaseSbomDetailsAndFullText()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog about;
        about.findChild<QListWidget *>()->setCurrentRow(1);
        auto *page = about.findChild<QStackedWidget *>()->currentWidget();
        const auto browser = [page](const QString &name) -> QTextBrowser *
        {
            for (auto *view : page->findChildren<QTextBrowser *>())
                if (view->accessibleName() == name)
                    return view;
            return nullptr;
        };
        auto *summary = browser(u"Release license summary and source code"_s);
        auto *details = browser(u"Component details and license links"_s);
        auto *reader = browser(u"License full text"_s);
        QVERIFY(summary && details && reader);
        QVERIFY(summary->toPlainText().contains(u"GNU GPL version 3"_s));
        QVERIFY(summary->toPlainText().contains(u"GPL-3.0-or-later"_s));
        emit summary->anchorClicked(QUrl(u"doc/distribution.md"_s));
        QCOMPARE(reader->document()->baseUrl(), QUrl(u"qrc:/qbitra/legal/doc/distribution.md"_s));
        auto *tree = page->findChild<QTreeWidget *>();
        const auto select = [tree](const QString &id)
        {
            tree->setCurrentItem(tree->findItems(id, Qt::MatchExactly | Qt::MatchRecursive, 1).first());
        };
        select(u"SPDXRef-Package-QtBase"_s);
        const QString text = details->toPlainText();
        QVERIFY(text.contains(u"Applicable license (licenseConcluded): LGPL-3.0-only"_s));
        QVERIFY(text.contains(u"LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only"_s));
        QVERIFY(text.contains(u"Informal explanation (not legal text)"_s));
        QVERIFY(text.contains(u"Copyright (C) The Qt Company Ltd."_s));
        QVERIFY(text.contains(u"025bdad181de241e81bf853c8a2d7bf3d19261a9"_s));
        QFile license(u":/qbitra/legal/LICENSES/LGPL-3.0-only.txt"_s);
        QVERIFY(license.open(QIODevice::ReadOnly | QIODevice::Text));
        QCOMPARE(reader->toPlainText(), QString::fromUtf8(license.readAll()));
        select(u"SPDXRef-Package-Artwork-QbitraBranding"_s);
        QVERIFY(details->toPlainText().contains(u"GPL-2.0-or-later AND GPL-3.0-or-later"_s));
        // 独立遍历资源目录，确认全部十三份文档都有可点击入口，且全文原样可读。
        for (const auto &name : QDir(u":/qbitra/legal/LICENSES"_s).entryList(QDir::Files))
        {
            const QString path = u"LICENSES/"_s + name;
            QVERIFY2(details->toHtml().contains(path), qPrintable(path));
            emit details->anchorClicked(QUrl(u"qrc:/qbitra/legal/"_s + path));
            QFile document(u":/qbitra/legal/"_s + path);
            QVERIFY(document.open(QIODevice::ReadOnly | QIODevice::Text));
            QCOMPARE(reader->toPlainText(), QString::fromUtf8(document.readAll()));
            QCOMPARE(reader->document()->baseUrl(), QUrl(u"qrc:/qbitra/legal/"_s + path));
        }
    }

    void releaseSbomFallback()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog resources;
        QFile input(u":/qbitra/legal/Qbitra.spdx.json"_s);
        QVERIFY(input.open(QIODevice::ReadOnly));
        auto document = QJsonDocument::fromJson(input.readAll()).object();
        auto packages = document.value(u"packages"_s).toArray();
        const QJsonObject extra {{u"SPDXID"_s, u"SPDXRef-Package-New"_s}, {u"name"_s, u"Unmapped <component>"_s},
            {u"versionInfo"_s, u"9.7"_s}, {u"licenseConcluded"_s, u"LicenseRef-New-Offline AND MIT"_s},
            {u"licenseDeclared"_s, u"LicenseRef-New-Offline OR MIT"_s}, {u"copyrightText"_s, u"Copyright <holder> & contributors"_s},
            {u"downloadLocation"_s, u"https://example.org/source"_s}, {u"sourceInfo"_s, u"New source information"_s}};
        packages.append(extra);
        document.insert(u"packages"_s, packages);
        auto extracted = document.value(u"hasExtractedLicensingInfos"_s).toArray();
        const QString original = u"Original English license.\nCopyright <holder> & contributors.\n"_s;
        extracted.append(QJsonObject {{u"licenseId"_s, u"LicenseRef-New-Offline"_s}, {u"extractedText"_s, original}});
        document.insert(u"hasExtractedLicensingInfos"_s, extracted);
        const Remote::ReleaseSbom sbom(QJsonDocument(document).toJson());
        const auto component = sbom.component(u"SPDXRef-Package-New"_s);
        QVERIFY(!component.mapped);
        QCOMPARE(component.rawName, u"Unmapped <component>"_s);
        QCOMPARE(component.name, u"Unmapped <component>"_s);
        QVERIFY(component.group.isEmpty());
        QVERIFY(component.documents.isEmpty());
        QCOMPARE(component.licenseConcluded, u"LicenseRef-New-Offline AND MIT"_s);
        QCOMPARE(component.licenseDeclared, u"LicenseRef-New-Offline OR MIT"_s);
        QVERIFY(sbom.containsComponent(u"SPDXRef-Package-New"_s));
        QVERIFY(!sbom.containsComponent(u"SPDXRef-Package-Missing"_s));
        const auto extractedLicense = sbom.license(u"LicenseRef-New-Offline"_s);
        QVERIFY(!extractedLicense.mapped);
        QVERIFY(extractedLicense.hasExtractedText);
        QCOMPARE(extractedLicense.extractedText, original);
        QVERIFY(extractedLicense.explanation.isEmpty());
        QVERIFY(sbom.containsLicense(u"LicenseRef-New-Offline"_s));
        QVERIFY(!sbom.containsLicense(u"LicenseRef-Missing"_s));
        Remote::LicensePage page(sbom);
        auto *tree = page.findChild<QTreeWidget *>();
        auto *item = tree->findItems(u"SPDXRef-Package-New"_s, Qt::MatchExactly | Qt::MatchRecursive, 1).first();
        QCOMPARE(item->text(0), u"Unmapped <component>"_s);
        QCOMPARE(item->parent()->text(0), u"Other components"_s);
        QCOMPARE(item->text(2), u"LicenseRef-New-Offline AND MIT"_s);
        tree->setCurrentItem(item);
        QCOMPARE(page.documentReader()->toPlainText(), original);
        QString details;
        QTextBrowser *detailView = nullptr;
        for (auto *view : page.findChildren<QTextBrowser *>())
            if (view->accessibleName() == u"Component details and license links")
            {
                details = view->toPlainText();
                detailView = view;
            }
        QVERIFY(detailView);
        for (const QString &value : {u"9.7"_s, u"Copyright <holder> & contributors"_s,
                 u"https://example.org/source"_s, u"New source information"_s, u"LicenseRef-New-Offline OR MIT"_s})
            QVERIFY2(details.contains(value), qPrintable(value));
        emit detailView->anchorClicked(QUrl(u"qbitra:license/LicenseRef-New-Offline"_s));
        QCOMPARE(page.documentReader()->toPlainText(), original);
        // 缺少显示名时以 SPDX ID 保持可辨认，不静默产生空白组件。
        auto unnamed = extra;
        unnamed.insert(u"name"_s, QString());
        document.insert(u"packages"_s, QJsonArray {unnamed});
        Remote::LicensePage unnamedPage(Remote::ReleaseSbom(QJsonDocument(document).toJson()));
        QCOMPARE(unnamedPage.findChild<QTreeWidget *>()->topLevelItem(0)->child(0)->text(0), u"SPDXRef-Package-New"_s);
    }

    void releaseSbomLocalizedView_data()
    {
        aboutIdentityAndOfflineSupport_data();
    }

    void releaseSbomLocalizedView()
    {
        QFETCH(QString, language);
        QFETCH(bool, dark);
        QFETCH(bool, largeFont);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        AppearanceFixture appearance(dark, largeFont);
        const bool chinese = language == u"zh_CN";
        Remote::AboutDialog about;
        about.findChild<QListWidget *>()->setCurrentRow(1);
        about.show();
        auto *page = about.findChild<QStackedWidget *>()->currentWidget();
        auto *tree = page->findChild<QTreeWidget *>();
        QVERIFY(tree);
        QCOMPARE(tree->headerItem()->text(0), chinese ? u"组件"_s : u"Component"_s);
        auto *item = tree->findItems(u"SPDXRef-Package-QtBase"_s, Qt::MatchExactly | Qt::MatchRecursive, 1).first();
        QCOMPARE(item->parent()->text(0), chinese ? u"Qt 模块与插件"_s : u"Qt modules and plugins"_s);
        tree->setCurrentItem(item);
        tree->setFocus();
        QTRY_VERIFY(tree->hasFocus());
        QTest::keyClick(tree, Qt::Key_Down);
        QCOMPARE(tree->currentItem()->text(1), u"SPDXRef-Package-QtSvg"_s);
        QTextBrowser *details = nullptr;
        QTextBrowser *reader = nullptr;
        for (auto *view : page->findChildren<QTextBrowser *>())
        {
            QVERIFY(!view->accessibleName().isEmpty());
            QVERIFY(!view->openLinks() && !view->openExternalLinks());
            if (view->accessibleName() == (chinese ? u"组件详情与许可证链接"_s : u"Component details and license links"_s))
                details = view;
            if (view->accessibleName() == (chinese ? u"许可证全文"_s : u"License full text"_s))
                reader = view;
        }
        QVERIFY(details && reader);
        QVERIFY(details->toPlainText().contains(chinese ? u"非正式说明（非法律文本）"_s : u"Informal explanation (not legal text)"_s));
        QVERIFY(details->toPlainText().contains(chinese ? u"GNU LGPL 第 3 版"_s : u"GNU Lesser GPL version 3"_s));
        QVERIFY(details->toPlainText().contains(u"licenseConcluded"_s));
        QVERIFY(details->toPlainText().contains(u"LGPL-3.0-only"_s));
        QFile license(u":/qbitra/legal/LICENSES/LGPL-3.0-only.txt"_s);
        QVERIFY(license.open(QIODevice::ReadOnly | QIODevice::Text));
        QCOMPARE(reader->toPlainText(), QString::fromUtf8(license.readAll()));
        // 调色板变化后，所有法律链接仍有主题修正的颜色和下划线。
        QCoreApplication::processEvents();
        for (auto *view : page->findChildren<QTextBrowser *>())
            for (QTextBlock block = view->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    if (it.fragment().charFormat().isAnchor())
                    {
                        const auto format = it.fragment().charFormat();
                        QVERIFY(format.fontUnderline());
                        QVERIFY(format.foreground().color().isValid());
                    }
        about.resize(about.minimumSize());
        QCoreApplication::processEvents();
        QVERIFY(tree->width() > 0 && details->width() > 0 && reader->width() > 0);
        QVERIFY(tree->height() > 0 && details->height() > 0 && reader->height() > 0);
    }

    void aboutSingleInstanceLifecycle()
    {
        Remote::Connection connection;
        Remote::MainWindow window(&connection);
        window.show();
        QTest::qWait(20);
        auto *action = window.findChild<QAction *>(u"actionAbout"_s);
        QVERIFY(action);
        action->trigger();
        auto *first = window.findChild<Remote::AboutDialog *>();
        QVERIFY(first);
        QVERIFY(first->isVisible());
        QVERIFY(!first->isModal());
        const QSize initialSize = first->size();
        auto *firstNavigation = first->findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *firstPages = first->findChild<QStackedWidget *>(u"aboutPages"_s);
        QVERIFY(firstNavigation && firstPages);
        QCOMPARE(firstNavigation->currentRow(), 0);
        firstNavigation->setCurrentRow(4);
        QCOMPARE(firstPages->currentIndex(), 4);

        action->trigger();
        QCoreApplication::processEvents();
        QCOMPARE(window.findChildren<Remote::AboutDialog *>().size(), 1);
        QCOMPARE(window.findChild<Remote::AboutDialog *>(), first);
        QVERIFY(first->isVisible());
        QCOMPARE(firstNavigation->currentRow(), 4);

        first->showMinimized();
        QCoreApplication::processEvents();
        action->trigger();
        QCoreApplication::processEvents();
        QVERIFY(!first->isMinimized());
        QVERIFY(first->isVisible());

        first->resize(first->minimumSize());
        first->close();
        QTRY_VERIFY(window.findChild<Remote::AboutDialog *>() == nullptr);
        action->trigger();
        auto *second = window.findChild<Remote::AboutDialog *>();
        QVERIFY(second);
        QCOMPARE(second->size(), initialSize);
        // 已释放实例的地址可被分配器复用；重新打开的状态才是外部契约。
        auto *secondNavigation = second->findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *secondPages = second->findChild<QStackedWidget *>(u"aboutPages"_s);
        QVERIFY(secondNavigation && secondPages);
        QCOMPARE(secondNavigation->currentRow(), 0);
        QCOMPARE(secondPages->currentIndex(), 0);
        second->close();
        QTRY_VERIFY(window.findChild<Remote::AboutDialog *>() == nullptr);
    }

    void numberDateLocaleModes()
    {
        Remote::setNumberDateInterfaceLanguage(u"zh_CN");
        Remote::setNumberDateFormatMode(u"system");
        QCOMPARE(Remote::numberDateLocale().name(), QLocale::system().name());

        Remote::setNumberDateFormatMode(u"interface");
        QCOMPARE(Remote::numberDateLocale().name(), u"zh_CN"_s);
        QCOMPARE(Remote::numberDateLocale().zeroDigit(), QChar(u'0'));
        QCOMPARE(Remote::numberDateLocale().toString(18.6, 'f', 2), u"18.60"_s);

        Remote::setNumberDateInterfaceLanguage(u"en");
        QCOMPARE(Remote::numberDateLocale().name(), u"en_US"_s);
        QCOMPARE(Remote::numberDateLocale().zeroDigit(), QChar(u'0'));
        Remote::setNumberDateFormatMode(u"unsupported");
        QCOMPARE(Remote::numberDateLocale().name(), QLocale::system().name());
        Remote::setNumberDateFormatMode(u"system");
    }

    void numberDateFormatAppliesToInputWidgets()
    {
        Remote::Localization localization(*qApp);
        Remote::setNumberDateInterfaceLanguage(u"en"_s);
        Remote::setNumberDateFormatMode(u"system"_s);

        QDoubleSpinBox ratio;
        ratio.setDecimals(1);
        ratio.setRange(0, 100);
        ratio.setValue(1.5);
        ratio.ensurePolished();
        QCOMPARE(ratio.locale().name(), QLocale::system().name());

        Remote::setNumberDateInterfaceLanguage(u"de_DE"_s);
        Remote::setNumberDateFormatMode(u"interface"_s);
        // Existing controls are reformatted when the option changes...
        QCOMPARE(ratio.locale().name(), u"de_DE"_s);
        QCOMPARE(ratio.text(), u"1,5"_s);

        // ...and controls created afterwards use the same formatting locale.
        QDateTimeEdit expiration;
        expiration.setDateTime(QDateTime(QDate(2026, 12, 6), QTime(13, 30)));
        expiration.ensurePolished();
        QCOMPARE(expiration.locale().name(), u"de_DE"_s);
        QCOMPARE(expiration.text(),
            QLocale(u"de_DE"_s).toString(expiration.dateTime(), expiration.displayFormat()));

        Remote::setNumberDateFormatMode(u"system"_s);
        QCOMPARE(expiration.locale().name(), QLocale::system().name());
        Remote::setNumberDateInterfaceLanguage(u"en"_s);
        Remote::setNumberDateFormatMode(u"system"_s);
    }

    void numberDateFormatOptionPersists()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath(u"ui.ini"_s), QSettings::IniFormat);
        // Interface-language formatting follows the catalog installed right now.
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"zh_CN"_s));
        Remote::setNumberDateInterfaceLanguage(Remote::Localization::currentLanguageKey());
        Remote::Connection connection;
        Remote::OptionsDialog dialog(&connection, nullptr, &settings);
        auto *format = dialog.findChild<QComboBox *>(u"comboNumberDateFormat"_s);
        QVERIFY(format);
        QCOMPARE(format->currentData().toString(), u"system"_s);
        QCOMPARE(format->count(), 2);
        format->setCurrentIndex(format->findData(u"interface"_s));
        dialog.accept();
        QCOMPARE(settings.value(u"GUI/NumberDateFormat"_s).toString(), u"interface"_s);
        QCOMPARE(Remote::numberDateLocale().name(), u"zh_CN"_s);
        Remote::setNumberDateFormatMode(u"system"_s);
        Remote::setNumberDateInterfaceLanguage(u"en"_s);
    }

    void completeLegalBundle()
    {
        Remote::AboutDialog about; // Explicitly initialize the statically linked legal resources.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(!Remote::AboutDialog::verifyLegalDocuments(dir.path()));
        const QStringList licenseNames {
            u"BSD-2-Clause.txt"_s, u"CC-BY-4.0.txt"_s, u"GPL-2.0-or-later.txt"_s,
            u"GPL-3.0-only.txt"_s, u"GPL-3.0-or-later.txt"_s, u"LGPL-3.0-only.txt"_s,
            u"LGPL-3.0-or-later.txt"_s, u"LicenseRef-Artwork-Notices.txt"_s,
            u"LicenseRef-GNU-License-Document.txt"_s, u"LicenseRef-LGPL-version-unspecified.txt"_s,
            u"LicenseRef-Qt-Commercial.txt"_s, u"LicenseRef-Qt-Notices.txt"_s, u"MIT.txt"_s
        };
        QStringList embeddedLicenseNames;
        const QDir resourceDirectory(u":/qbitra/legal/LICENSES"_s);
        QDirIterator it(resourceDirectory.path(), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            embeddedLicenseNames.append(resourceDirectory.relativeFilePath(it.next()));
        embeddedLicenseNames.sort();
        // Independent expected inventory: deleting one/all QRC entries must fail this test.
        QCOMPARE(embeddedLicenseNames, licenseNames);
        QStringList paths {
            u"AUTHORS"_s, u"COPYING"_s, u"COPYING.GPLv2"_s, u"COPYING.GPLv3"_s,
            u"THIRD_PARTY_NOTICES.md"_s, u"third_party/qt/NOTICES.txt"_s,
            u"third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt"_s,
            u"third_party/artwork/ARTWORK_NOTICES.txt"_s,
            u"third_party/windows/WINDOWS_RUNTIME_NOTICES.txt"_s, u"doc/distribution.md"_s,
            u"third_party/qbittorrent/COPYING"_s, u"src/gui/thanks.html"_s, u"src/gui/translators.html"_s,
            u"Qbitra.spdx.json"_s
        };
        for (const QString &name : licenseNames)
            paths.append(u"LICENSES/"_s + name);
        const QStringList legacyAliases {
            u"AUTHORS"_s, u"COPYING"_s, u"COPYING.GPLv2"_s, u"COPYING.GPLv3"_s,
            u"THIRD_PARTY_NOTICES.md"_s, u"NOTICES.txt"_s, u"QT_TRANSLATIONS_NOTICES.txt"_s,
            u"ARTWORK_NOTICES.txt"_s, u"WINDOWS_RUNTIME_NOTICES.txt"_s,
            u"distribution.md"_s, u"thanks.html"_s, u"translators.html"_s
        };
        for (qsizetype i = 0; i < legacyAliases.size(); ++i)
        {
            QFile legacy(u":/qbitra/legal/"_s + legacyAliases.at(i));
            // The first ten paths correspond to the first ten original aliases.
            const QString canonical = (i < 10) ? paths.at(i) : paths.at(i + 1);
            QFile current(u":/qbitra/legal/"_s + canonical);
            QVERIFY2(legacy.open(QIODevice::ReadOnly), qPrintable(legacyAliases.at(i)));
            QVERIFY(current.open(QIODevice::ReadOnly));
            QCOMPARE(legacy.readAll(), current.readAll());
        }
        QHash<QString, QByteArray> contents;
        for (const QString &path : paths)
        {
            QFile resource(u":/qbitra/legal/"_s + path);
            QVERIFY2(resource.open(QIODevice::ReadOnly), qPrintable(path));
            const QByteArray bytes = resource.readAll();
            QVERIFY2(!bytes.isEmpty(), qPrintable(path));
            contents.insert(path, bytes);
            QVERIFY(save(dir.filePath(path), bytes));
        }
        // Supporting READMEs and development docs are deliberately not deployed in this fixture.
        QVERIFY(Remote::AboutDialog::verifyLegalDocuments(dir.path()));
        for (const QString &path : paths)
        {
            QVERIFY(QFile::remove(dir.filePath(path)));
            QVERIFY2(!Remote::AboutDialog::verifyLegalDocuments(dir.path()), qPrintable(path));
            QVERIFY(save(dir.filePath(path), contents.value(path) + "\nmodified"));
            QVERIFY2(!Remote::AboutDialog::verifyLegalDocuments(dir.path()), qPrintable(path));
            QVERIFY(save(dir.filePath(path), contents.value(path)));
            QVERIFY2(Remote::AboutDialog::verifyLegalDocuments(dir.path()), qPrintable(path));
        }
        QVERIFY(save(dir.filePath(u"LICENSES/unexpected.txt"_s), "unexpected"));
        QVERIFY(!Remote::AboutDialog::verifyLegalDocuments(dir.path()));
        QVERIFY(QFile::remove(dir.filePath(u"LICENSES/unexpected.txt"_s)));
        QVERIFY(QDir(dir.filePath(u"LICENSES"_s)).removeRecursively());
        QVERIFY(!Remote::AboutDialog::verifyLegalDocuments(dir.path()));
    }

    void aboutCreditsCategoriesOriginalText()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog about;
        auto *pages = about.findChild<QStackedWidget *>();
        about.findChild<QListWidget *>(u"aboutNavigation"_s)->setCurrentRow(2);
        auto *categories = pages->currentWidget()->findChild<QListWidget *>();
        QVERIFY2(categories, "Credits must offer a category list, not a document combo box");
        QCOMPARE(categories->count(), 5);
        auto *reader = pages->currentWidget()->findChild<QTextBrowser *>();
        QVERIFY(reader && reader->isReadOnly());
        QCOMPARE(categories->currentItem()->text(), u"Project authors"_s);
        QVERIFY(reader->toPlainText().contains(u"lo3612"_s));
        const QStringList paths {u"AUTHORS"_s, u"src/gui/thanks.html"_s, u"src/gui/translators.html"_s};
        for (int index = 0; index < paths.size(); ++index)
        {
            categories->setCurrentRow(index + 1);
            QFile original(u":/qbitra/legal/"_s + paths.at(index));
            QVERIFY(original.open(QIODevice::ReadOnly | QIODevice::Text));
            const QString text = QString::fromUtf8(original.readAll());
            QTextDocument expected;
            if (paths.at(index).endsWith(u".html"))
                expected.setHtml(text);
            else
                expected.setPlainText(text);
            QCOMPARE(reader->toPlainText(), expected.toPlainText());
            QCOMPARE(reader->document()->baseUrl(), QUrl(u"qrc:/qbitra/legal/"_s + paths.at(index)));
        }
    }

    void aboutCreditsThirdPartyNavigation()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog about;
        about.show();
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>();
        auto *categories = pages->widget(2)->findChild<QListWidget *>();
        auto *credits = pages->widget(2)->findChild<QTextBrowser *>();
        auto *license = about.findChild<Remote::LicensePage *>();
        auto *tree = license->findChild<QTreeWidget *>();
        auto *filter = license->findChild<QLineEdit *>();
        QVERIFY(categories && credits);
        navigation->setCurrentRow(2);
        categories->setCurrentRow(4);
        const QString index = credits->toPlainText();
        QFile presentationFile(u":/qbitra/legal/licensepresentation.json"_s);
        QVERIFY(presentationFile.open(QIODevice::ReadOnly));
        const auto componentDisplay = QJsonDocument::fromJson(presentationFile.readAll()).object()
            .value(u"components"_s).toObject();
        QFile file(u":/qbitra/legal/Qbitra.spdx.json"_s);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto packages = QJsonDocument::fromJson(file.readAll()).object().value(u"packages"_s).toArray();
        for (const auto &value : packages)
        {
            const auto package = value.toObject();
            const QString id = package.value(u"SPDXID"_s).toString();
            if (id == u"SPDXRef-Package-Qbitra")
                continue;
            const QString mappedName = componentDisplay.value(id).toObject().value(u"name"_s).toString();
            const QString rawName = package.value(u"name"_s).toString();
            const QString expectedName = mappedName.isEmpty() ? (rawName.isEmpty() ? id : rawName) : mappedName;
            QVERIFY2(index.contains(expectedName), qPrintable(id));
            QVERIFY(index.contains(package.value(u"licenseConcluded"_s).toString()));
            filter->setText(u"No matching SPDX component"_s);
            navigation->setCurrentRow(2);
            QTextCursor cursor;
            for (QTextBlock block = credits->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    if (it.fragment().charFormat().anchorHref() == u"qbitra:component?spdx="_s + id)
                    {
                        cursor = QTextCursor(credits->document());
                        cursor.setPosition(it.fragment().position() + 1);
                    }
            QVERIFY2(!cursor.isNull(), qPrintable(id));
            credits->setTextCursor(cursor);
            credits->ensureCursorVisible();
            QCoreApplication::processEvents();
            QSignalSpy clicked(credits, &QTextBrowser::anchorClicked);
            QTest::mouseClick(credits->viewport(), Qt::LeftButton, Qt::NoModifier, credits->cursorRect(cursor).center());
            QCOMPARE(clicked.size(), 1);
            QCOMPARE(pages->currentIndex(), 1);
            QVERIFY(filter->text().isEmpty());
            QVERIFY(tree->currentItem() && tree->currentItem()->parent());
            QCOMPARE(tree->currentItem()->text(1), id);
            QVERIFY(!tree->currentItem()->isHidden() && !tree->currentItem()->parent()->isHidden());
            QTextBrowser *details = nullptr;
            for (auto *browser : license->findChildren<QTextBrowser *>())
                if (browser->accessibleName() == u"Component details and license links")
                    details = browser;
            QVERIFY(details && details->toPlainText().contains(id));
            QVERIFY(!license->documentReader()->toPlainText().isEmpty());
        }
    }

    void aboutCreditsThirdPartyLocalized()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"zh_CN"_s));
        Remote::AboutDialog about;
        about.show();
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>();
        auto *categories = pages->widget(2)->findChild<QListWidget *>();
        auto *credits = pages->widget(2)->findChild<QTextBrowser *>();
        auto *license = about.findChild<Remote::LicensePage *>();
        auto *tree = license->findChild<QTreeWidget *>();
        QVERIFY(navigation && pages && categories && credits && license && tree);
        navigation->setCurrentRow(1);
        const auto localizedNames = [tree](const QString &id)
        {
            const auto matches = tree->findItems(id, Qt::MatchExactly | Qt::MatchRecursive, 1);
            return matches.isEmpty() ? QString() : matches.first()->text(0);
        };
        QCOMPARE(localizedNames(u"SPDXRef-Package-QtBase"_s), u"Qt Base 模块与插件"_s);
        QCOMPARE(localizedNames(u"SPDXRef-Package-QtTranslations"_s), u"Qt 标准控件翻译"_s);
        navigation->setCurrentRow(2);
        categories->setCurrentRow(4);
        const QString index = credits->toPlainText();
        for (int group = 0; group < tree->topLevelItemCount(); ++group)
        {
            const auto *groupItem = tree->topLevelItem(group);
            for (int child = 0; child < groupItem->childCount(); ++child)
            {
                const auto *item = groupItem->child(child);
                if (item->text(1) == u"SPDXRef-Package-Qbitra"_s)
                    continue;
                QVERIFY2(index.contains(item->text(0)), qPrintable(item->text(0)));
                QVERIFY2(index.contains(item->text(2)), qPrintable(item->text(2)));
            }
        }
        QVERIFY(index.contains(u"Qt 标准控件翻译"_s));
        QVERIFY(index.contains(u"保留的 qBittorrent 代码与界面表单"_s));
        QVERIFY(index.contains(u"Windows 外部必备组件"_s));
        QVERIFY(!index.contains(u"(qtbase_zh_CN)"_s));
        QVERIFY(index.contains(u"LGPL-3.0-only"_s));
        const QString id = u"SPDXRef-Package-QtBase"_s;
        QTextCursor cursor;
        for (QTextBlock block = credits->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().anchorHref() == u"qbitra:component?spdx="_s + id)
                {
                    cursor = QTextCursor(credits->document());
                    cursor.setPosition(it.fragment().position() + 1);
                }
        QVERIFY2(!cursor.isNull(), qPrintable(id));
        credits->setTextCursor(cursor);
        credits->ensureCursorVisible();
        QCoreApplication::processEvents();
        QSignalSpy clicked(credits, &QTextBrowser::anchorClicked);
        QTest::mouseClick(credits->viewport(), Qt::LeftButton, Qt::NoModifier, credits->cursorRect(cursor).center());
        QCOMPARE(clicked.size(), 1);
        QCOMPARE(pages->currentIndex(), 1);
        QVERIFY(tree->currentItem() && tree->currentItem()->parent());
        QCOMPARE(tree->currentItem()->text(1), id);
        QCOMPARE(tree->currentItem()->text(0), u"Qt Base 模块与插件"_s);
    }

    void aboutFeedbackCopyModes_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << u"en"_s;
        QTest::newRow("chinese") << u"zh_CN"_s;
    }

    void aboutFeedbackCopyModes()
    {
        QFETCH(QString, language);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        bool fail = true;
        const QString resource = u":/qbitra/legal/AUTHORS"_s;
        Remote::LegalContentAccess access;
        access.documentReader = [&](const QString &path) -> Remote::DocumentReadResult
        {
            if (fail && path == resource)
                return {{}, u"Simulated read failure"_s};
            return Remote::readLegalDocument(path);
        };
        access.linkOpener = [](const QUrl &) { return false; };
        Remote::AboutDialog about(access);
        about.show();
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        auto *authors = about.findChild<QTextBrowser *>(u"textBrowserThanks"_s);
        const bool chinese = language == u"zh_CN";
        const QString pathAction = chinese ? u"复制资源路径"_s : u"Copy resource path"_s;
        const QString linkAction = chinese ? u"复制链接"_s : u"Copy link"_s;
        emit overview->anchorClicked(QUrl(u"AUTHORS"_s));
        QVERIFY(authors->toPlainText().contains(chinese ? u"文档不可用"_s : u"Document unavailable"_s));
        QPushButton *copy = nullptr;
        for (auto *button : about.findChildren<QPushButton *>())
            if (button->text() == pathAction && button->isVisible())
                copy = button;
        QVERIFY(copy);
        QCOMPARE(copy->accessibleName(), pathAction);
        copy->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), resource);
        const QUrl link(u"https://example.org/source?q=1#license"_s);
        emit authors->anchorClicked(link);
        QCOMPARE(copy->text(), linkAction);
        QCOMPARE(copy->accessibleName(), linkAction);
        QVERIFY(copy->isVisible());
        copy->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), link.toString(QUrl::FullyEncoded));
        emit overview->anchorClicked(QUrl(u"AUTHORS"_s));
        QCOMPARE(copy->text(), pathAction);
        copy->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), resource);
        fail = false;
        emit overview->anchorClicked(QUrl(u"AUTHORS"_s));
        QVERIFY(!copy->isVisible());
        QVERIFY(!authors->toPlainText().contains(u"Simulated read failure"_s));
    }

    void aboutNavigationUsesPageIdentity()
    {
        Remote::AboutDialog about;
        auto *pages = about.findChild<QStackedWidget *>();
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *licenses = about.findChild<QWidget *>(u"licensesPage"_s);
        auto *credits = about.findChild<QWidget *>(u"creditsPage"_s);
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        QVERIFY(pages && navigation && licenses && credits && overview);
        // 导航按页面身份定位，不依赖堆栈中的 .ui 排列顺序。
        pages->removeWidget(licenses);
        pages->addWidget(licenses);
        navigation->setCurrentRow(1);
        QCOMPARE(pages->currentWidget(), licenses);
        emit overview->anchorClicked(QUrl(u"qbitra:credits/summary"_s));
        QCOMPARE(pages->currentWidget(), credits);
        emit overview->anchorClicked(QUrl(u"qbitra:licenses"_s));
        QCOMPARE(pages->currentWidget(), licenses);
        QCOMPARE(navigation->currentRow(), 1);
    }

    void aboutCreditsCategoryLinksAndAliases()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog about;
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>();
        auto *categories = pages->widget(2)->findChild<QListWidget *>();
        auto *reader = pages->widget(2)->findChild<QTextBrowser *>();
        QVERIFY(categories && reader);
        const QStringList ids {u"summary"_s, u"authors"_s, u"acknowledgments"_s, u"translators"_s, u"third-party"_s};
        for (auto *browser : about.findChildren<QTextBrowser *>())
            for (int row = 0; row < ids.size(); ++row)
            {
                navigation->setCurrentRow(0);
                emit browser->anchorClicked(QUrl(u"qbitra:credits/"_s + ids.at(row)));
                QCOMPARE(pages->currentIndex(), 2);
                QCOMPARE(categories->currentRow(), row);
                QVERIFY(!reader->toPlainText().isEmpty());
            }
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        for (const auto &[path, row] : QList<QPair<QString, int>> {
                 {u"qbitra:authors"_s, 0}, {u"AUTHORS"_s, 1}, {u"thanks.html"_s, 2},
                 {u"translators.html"_s, 3}, {u"src/gui/thanks.html"_s, 2},
                 {u"src/gui/translators.html"_s, 3}})
        {
            emit overview->anchorClicked(QUrl(path));
            QCOMPARE(pages->currentIndex(), 2);
            QCOMPARE(categories->currentRow(), row);
        }
        const auto hrefs = [](const QTextBrowser *browser)
        {
            QStringList result;
            for (QTextBlock block = browser->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    result.append(it.fragment().charFormat().anchorHref());
            return result;
        };
        QVERIFY(hrefs(overview).contains(u"qbitra:authors"_s));
        QVERIFY(hrefs(overview).contains(u"qbitra:credits/third-party"_s));
        auto *license = about.findChild<Remote::LicensePage *>();
        QTextBrowser *summary = nullptr;
        for (auto *browser : license->findChildren<QTextBrowser *>())
            if (browser->accessibleName() == u"Release license summary and source code")
                summary = browser;
        QVERIFY(summary);
        for (const QString &link : {u"qbitra:credits/summary"_s, u"qbitra:credits/third-party"_s})
        {
            QVERIFY(hrefs(summary).contains(link));
            emit summary->anchorClicked(QUrl(link));
            QCOMPARE(categories->currentRow(), link.endsWith(u"summary") ? 0 : 4);
        }
        auto *tree = license->findChild<QTreeWidget *>();
        tree->setCurrentItem(tree->findItems(u"SPDXRef-Package-qBittorrent-Retained"_s,
            Qt::MatchExactly | Qt::MatchRecursive, 1).first());
        QTextBrowser *details = nullptr;
        for (auto *browser : license->findChildren<QTextBrowser *>())
            if (browser->accessibleName() == u"Component details and license links")
                details = browser;
        QVERIFY(details);
        for (const QString &id : {u"acknowledgments"_s, u"translators"_s})
        {
            const QString link = u"qbitra:credits/"_s + id;
            QVERIFY(hrefs(details).contains(link));
            emit details->anchorClicked(QUrl(link));
            QCOMPARE(categories->currentRow(), ids.indexOf(id));
        }
    }

    void aboutCreditsAppearanceAndKeyboard_data()
    {
        aboutIdentityAndOfflineSupport_data();
    }

    void aboutCreditsAppearanceAndKeyboard()
    {
        QFETCH(QString, language);
        QFETCH(bool, dark);
        QFETCH(bool, largeFont);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        AppearanceFixture appearance(dark, largeFont);
        const bool chinese = language == u"zh_CN";
        Remote::AboutDialog about;
        about.show();
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>();
        auto *categories = pages->widget(2)->findChild<QListWidget *>();
        auto *reader = pages->widget(2)->findChild<QTextBrowser *>();
        QVERIFY(categories && reader);
        QCOMPARE(categories->accessibleName(), chinese ? u"署名与致谢分类"_s : u"Attribution categories"_s);
        const QStringList labels {chinese ? u"项目作者"_s : u"Project authors"_s,
            chinese ? u"全部作者"_s : u"All authors"_s,
            chinese ? u"qBittorrent 致谢"_s : u"qBittorrent acknowledgments"_s,
            chinese ? u"qBittorrent 翻译者"_s : u"qBittorrent translators"_s,
            chinese ? u"第三方美术资源与组件"_s : u"Third-party artwork and components"_s};
        navigation->setCurrentRow(2);
        about.resize(about.minimumSize());
        QCoreApplication::processEvents();
        navigation->setFocus();
        QTest::keyClick(navigation, Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), categories);
        for (int row = 0; row < labels.size(); ++row)
        {
            QCOMPARE(categories->currentRow(), row);
            QCOMPARE(categories->currentItem()->text(), labels.at(row));
            QCOMPARE(categories->currentItem()->data(Qt::AccessibleTextRole).toString(), labels.at(row));
            QVERIFY2(categories->fontMetrics().horizontalAdvance(labels.at(row)) < categories->viewport()->width(),
                qPrintable(u"%1: text=%2 viewport=%3 window=%4 minimum=%5"_s.arg(labels.at(row))
                    .arg(categories->fontMetrics().horizontalAdvance(labels.at(row))).arg(categories->viewport()->width())
                    .arg(about.width()).arg(about.minimumWidth())));
            QVERIFY(!reader->toPlainText().isEmpty());
            QVERIFY(reader->isReadOnly() && !reader->accessibleName().isEmpty());
            QVERIFY(reader->width() > 0 && reader->height() >= reader->fontMetrics().lineSpacing() * 3);
            if (row + 1 < labels.size())
                QTest::keyClick(categories, Qt::Key_Down);
        }
        QTest::keyClick(categories, Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), reader);
        for (const bool changedTheme : {false, true})
        {
            if (changedTheme)
            {
                Remote::setColorScheme(dark ? Remote::ColorScheme::Light : Remote::ColorScheme::Dark);
                QCoreApplication::processEvents();
            }
            for (const int row : {0, 2, 3, 4})
            {
                categories->setCurrentRow(row);
                for (QTextBlock block = reader->document()->begin(); block.isValid(); block = block.next())
                    for (auto it = block.begin(); !it.atEnd(); ++it)
                    {
                        const auto format = it.fragment().charFormat();
                        if (!format.isAnchor())
                            continue;
                        const double fg = luminance(format.foreground().color()) + 0.05;
                        const double bg = luminance(reader->palette().color(QPalette::Base)) + 0.05;
                        QVERIFY(qMax(fg, bg) / qMin(fg, bg) >= 4.5);
                        QVERIFY(format.fontUnderline());
                    }
            }
        }
    }

    void aboutComponentTargetsAllBrowsers()
    {
        Remote::AboutDialog about;
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>();
        auto *license = about.findChild<Remote::LicensePage *>();
        auto *tree = license->findChild<QTreeWidget *>();
        auto *filter = license->findChild<QLineEdit *>();
        const QString id = u"SPDXRef-Package-Artwork-Ionicons"_s;
        for (auto *browser : about.findChildren<QTextBrowser *>())
        {
            filter->setText(u"No matching component"_s);
            navigation->setCurrentRow(0);
            emit browser->anchorClicked(QUrl(u"qbitra:component?spdx="_s + id));
            QCOMPARE(pages->currentIndex(), 1);
            QVERIFY(filter->text().isEmpty());
            QVERIFY(tree->currentItem() && tree->currentItem()->parent());
            QCOMPARE(tree->currentItem()->text(1), id);
            QCOMPARE(tree->currentItem()->parent()->text(0), u"Artwork"_s);
            QVERIFY(!license->documentReader()->toPlainText().isEmpty());
        }
    }

    void aboutCreditsReaderRecovery_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("category");
        QTest::addColumn<int>("row");
        QTest::newRow("authors") << u"AUTHORS"_s << u"authors"_s << 1;
        QTest::newRow("acknowledgments") << u"src/gui/thanks.html"_s << u"acknowledgments"_s << 2;
        QTest::newRow("translators") << u"src/gui/translators.html"_s << u"translators"_s << 3;
    }

    void aboutCreditsReaderRecovery()
    {
        QFETCH(QString, path);
        QFETCH(QString, category);
        QFETCH(int, row);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        const QString resource = u":/qbitra/legal/"_s + path;
        bool fail = true;
        Remote::LegalContentAccess access;
        access.documentReader = [&](const QString &requested) -> Remote::DocumentReadResult
        {
            if (fail && requested == resource)
                return {{}, u"Read error (simulated)"_s};
            return Remote::readLegalDocument(requested);
        };
        Remote::AboutDialog about(access);
        about.show();
        auto *navigation = about.findChild<QListWidget *>(u"aboutNavigation"_s);
        auto *pages = about.findChild<QStackedWidget *>();
        auto *categories = pages->widget(2)->findChild<QListWidget *>();
        auto *reader = pages->widget(2)->findChild<QTextBrowser *>();
        auto *overview = pages->widget(0)->findChild<QTextBrowser *>();
        emit overview->anchorClicked(QUrl(u"qbitra:credits/"_s + category));
        QCOMPARE(categories->currentRow(), row);
        QVERIFY(reader->toPlainText().contains(resource));
        QVERIFY(reader->toPlainText().contains(u"Read error (simulated)"_s));
        QPushButton *copy = nullptr;
        for (auto *button : about.findChildren<QPushButton *>())
            if (button->text() == u"Copy resource path" && button->isVisible())
                copy = button;
        QVERIFY(copy);
        copy->setFocus();
        QTest::keyClick(copy, Qt::Key_Space);
        QCOMPARE(QGuiApplication::clipboard()->text(), resource);
        emit reader->anchorClicked(QUrl(u"qbitra:credits/third-party"_s));
        QCOMPARE(categories->currentRow(), 4);
        QVERIFY(!copy->isVisible());
        emit reader->anchorClicked(QUrl(u"qbitra:component?spdx=SPDXRef-Package-QtBase"_s));
        QCOMPARE(pages->currentIndex(), 1);
        fail = false;
        emit overview->anchorClicked(QUrl(u"qbitra:credits/"_s + category));
        QVERIFY(!reader->toPlainText().contains(u"Document unavailable"_s));
        QVERIFY(!copy->isVisible());
        const QString recovered = reader->toPlainText();
        fail = true;
        emit overview->anchorClicked(QUrl(u"qbitra:credits/"_s + category));
        QVERIFY(reader->toPlainText().contains(u"Read error (simulated)"_s));
        fail = false;
        emit overview->anchorClicked(QUrl(u"qbitra:credits/"_s + category));
        QCOMPARE(reader->toPlainText(), recovered);
        navigation->setFocus();
        QTest::keyClick(navigation, Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), categories);
        QTest::keyClick(categories, Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), reader);
        QVERIFY(about.isVisible());
    }

    void legalDocumentNavigation()
    {
        Remote::AboutDialog about;
        auto *licenses = about.findChild<QStackedWidget *>()->widget(1)->findChild<QTreeWidget *>();
        auto *credits = about.findChild<QStackedWidget *>()->widget(2)->findChild<QListWidget *>();
        auto *browser = about.findChild<QTextBrowser *>(u"textBrowserLicense"_s);
        auto *authors = about.findChild<QTextBrowser *>(u"textBrowserThanks"_s);
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        QVERIFY(licenses && credits && browser && authors && overview);
        const auto base = [](const QString &path) { return QUrl(u"qrc:/qbitra/legal/"_s + path); };
        const auto links = [](const QTextBrowser *view)
        {
            QStringList result;
            for (QTextBlock block = view->document()->begin(); block.isValid(); block = block.next())
            {
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    result.append(it.fragment().charFormat().anchorHref());
            }
            return result;
        };
        emit overview->anchorClicked(base(u"doc/distribution.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"doc/distribution.md"_s));
        QVERIFY(links(browser).contains(u"../third_party/artwork/README.md"_s));
        emit browser->anchorClicked(QUrl(u"../third_party/artwork/README.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"third_party/artwork/README.md"_s));
        QVERIFY(links(browser).contains(u"ARTWORK_NOTICES.txt"_s));
        emit browser->anchorClicked(QUrl(u"ARTWORK_NOTICES.txt"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"third_party/artwork/ARTWORK_NOTICES.txt"_s));

        emit overview->anchorClicked(base(u"third_party/qt/README.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"third_party/qt/README.md"_s));
        QVERIFY(links(browser).contains(u"NOTICES.txt"_s));
        emit browser->anchorClicked(QUrl(u"NOTICES.txt"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"third_party/qt/NOTICES.txt"_s));
        emit overview->anchorClicked(base(u"third_party/qt/README.md"_s));
        QVERIFY(links(browser).contains(u"../../doc/qt-source-build.md"_s));
        emit browser->anchorClicked(QUrl(u"../../doc/qt-source-build.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"doc/qt-source-build.md"_s));

        emit overview->anchorClicked(base(u"third_party/qbittorrent/README.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"third_party/qbittorrent/README.md"_s));
        emit browser->anchorClicked(QUrl(u"COPYING"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"third_party/qbittorrent/COPYING"_s));
        QFile upstream(u":/qbitra/legal/third_party/qbittorrent/COPYING"_s);
        QVERIFY(upstream.open(QIODevice::ReadOnly | QIODevice::Text));
        QCOMPARE(browser->toPlainText(), QString::fromUtf8(upstream.readAll()));
        emit overview->anchorClicked(QUrl(u"doc/changelog.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"doc/changelog.md"_s));
        QVERIFY(browser->toPlainText().startsWith(u"Changelog"_s));
        emit overview->anchorClicked(QUrl(u"doc/distribution.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"doc/distribution.md"_s));
        QVERIFY(!browser->toPlainText().isEmpty());
        emit overview->anchorClicked(QUrl(u"doc/upstream-reference.md"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"doc/upstream-reference.md"_s));
        QVERIFY(browser->toPlainText().contains(QStringLiteral(QBITRA_REFERENCE_COMMIT)));
        emit overview->anchorClicked(QUrl(u"COPYING"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"COPYING"_s));
        emit overview->anchorClicked(QUrl(u"LICENSES/LGPL-3.0-only.txt"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"LICENSES/LGPL-3.0-only.txt"_s));
        QVERIFY(!browser->toPlainText().isEmpty());

        // A familiar basename in an unknown directory must not jump to a different document.
        const QUrl previous = browser->document()->baseUrl();
        const QString before = browser->toPlainText();
        emit browser->anchorClicked(QUrl(u"../unknown/COPYING"_s));
        QCOMPARE(browser->document()->baseUrl(), previous);
        QCOMPARE(browser->toPlainText(), before);
        const auto feedbackContains = [&about](const QString &text)
        {
            for (const auto *label : about.findChildren<QLabel *>())
                if (label->text().contains(text))
                    return true;
            return false;
        };
        QVERIFY(feedbackContains(u"../unknown/COPYING"_s));
        emit browser->anchorClicked(QUrl(u"file:///COPYING"_s));
        QCOMPARE(browser->document()->baseUrl(), previous);
        QCOMPARE(browser->toPlainText(), before);
        QVERIFY(feedbackContains(u"file:///COPYING"_s));

        // The release SBOM is embedded at the legal root and stays reachable offline.
        emit overview->anchorClicked(QUrl(u"Qbitra.spdx.json"_s));
        QCOMPARE(browser->document()->baseUrl(), base(u"Qbitra.spdx.json"_s));
        QVERIFY(browser->toPlainText().contains(u"spdxVersion"_s));

        emit overview->anchorClicked(QUrl(u"AUTHORS"_s));
        QCOMPARE(authors->document()->baseUrl(), base(u"AUTHORS"_s));
        credits->setCurrentRow(2);
        QCOMPARE(authors->document()->baseUrl(), base(u"src/gui/thanks.html"_s));
        emit overview->anchorClicked(QUrl(u"translators.html"_s));
        QCOMPARE(authors->document()->baseUrl(), base(u"src/gui/translators.html"_s));
        emit overview->anchorClicked(QUrl(u"distribution.md"_s)); // Original flat alias still works.
        QCOMPARE(browser->document()->baseUrl(), base(u"doc/distribution.md"_s));

        ExternalLinkRecorder external;
        auto *navigation = about.findChild<QListWidget *>();
        auto *pages = about.findChild<QStackedWidget *>();
        QVERIFY(navigation && pages);
        for (const auto &[url, expectedPage] : QList<QPair<QUrl, int>> {
                 {QUrl(u"qbitra:licenses"_s), 1}, {QUrl(u"qbitra:authors"_s), 2},
                 {QUrl(u"qbitra:webapi"_s), 3}})
        {
            emit overview->anchorClicked(url);
            QCOMPARE(navigation->currentRow(), expectedPage);
            QCOMPARE(pages->currentIndex(), expectedPage);
        }
        const QUrl overviewBase = overview->document()->baseUrl();
        for (const QString &invalid : {u"qbitra:unknown"_s, u"javascript:alert(1)"_s,
                 u"qrc:/qbitra/legal/../private/COPYING"_s, u"qrc:/qbitra/legal/%2e%2e/private/COPYING"_s,
                 u"qrc://other/qbitra/legal/COPYING"_s, u"qrc:/qbitra/legal/COPYING?download=1"_s,
                 u"file:///COPYING"_s, u"unknown/COPYING"_s})
        {
            const QString beforeInvalid = overview->toPlainText();
            emit overview->anchorClicked(QUrl(invalid));
            QCOMPARE(navigation->currentRow(), 3);
            QCOMPARE(pages->currentIndex(), 3);
            QCOMPARE(overview->document()->baseUrl(), overviewBase);
            QCOMPARE(overview->toPlainText(), beforeInvalid);
            QVERIFY(feedbackContains(QUrl(invalid).toDisplayString()));
        }
        QVERIFY(external.urls.isEmpty());
        const QUrl web(u"https://www.qbittorrent.org/"_s);
        const QUrl http(u"http://example.org/"_s);
        const QUrl email(u"mailto:example@example.org"_s);
        emit browser->anchorClicked(web);
        emit browser->anchorClicked(http);
        emit browser->anchorClicked(email);
        QCOMPARE(external.urls, QList<QUrl>({web, http, email}));
    }

    void aboutLinkWhitelist_data()
    {
        QTest::addColumn<QString>("link");
        const QStringList rejected {u"file:///C:/Windows/win.ini"_s, u"unknownscheme:legal"_s,
            u"qbitra://host/licenses"_s, u"qbitra:licenses?x=1"_s, u"qbitra:licenses#extra"_s,
            u"qbitra:license/LicenseRef-Qt-Commercial?x=1"_s,
            u"qrc://host/qbitra/legal/COPYING"_s, u"qrc:/qbitra/legal/COPYING?x=1"_s,
            u"qrc:/qbitra/legal/licensepresentation.json"_s, u"qrc:/qbitra/legal/unknown/COPYING"_s,
            u"qrc:/qbitra/legal/../legal/COPYING"_s, u"qrc:/qbitra/legal/%2e%2e/legal/COPYING"_s,
            u"qrc:/qbitra/legal/%252e%252e/legal/COPYING"_s,
            u"qrc:/qbitra/legal/doc/%2e%2e/%2e%2e/legal/COPYING"_s, u"qrc:/qbitra/legal/doc%2f../COPYING"_s,
            u"qrc:/qbitra/legal/doc/%255c../COPYING"_s, u"qrc:/qbitra/legal/doc/../../../qbitra/legal/COPYING"_s,
            u"qbitra:credits/unknown"_s, u"qbitra:credits/summary?x=1"_s,
            u"qbitra:credits/authors#extra"_s, u"qbitra://host/credits/summary"_s,
            u"qbitra:credits/%2e%2e/authors"_s, u"qbitra:credits/../authors"_s,
            u"qbitra:component"_s, u"qbitra:component?spdx=SPDXRef-Package-Unknown"_s,
            u"qbitra:component?spdx=SPDXRef-Package-QtBase&x=1"_s,
            u"qbitra:component?spdx=SPDXRef-Package-QtBase&spdx=SPDXRef-Package-QtSvg"_s,
            u"qbitra:component?spdx=SPDXRef-Package-QtBase#extra"_s,
            u"qbitra://host/component?spdx=SPDXRef-Package-QtBase"_s,
            u"qbitra:component?spdx=../SPDXRef-Package-QtBase"_s,
            u"qbitra:component?spdx=%252e%252e%252fSPDXRef-Package-QtBase"_s,
            u"qbitra:component%2f?spdx=SPDXRef-Package-QtBase"_s};
        for (int row = 0; row < rejected.size(); ++row)
            QTest::newRow(qPrintable(QString::number(row))) << rejected.at(row);
    }

    void aboutLinkWhitelist()
    {
        QFETCH(QString, link);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog inventory;
        const int browsers = inventory.findChildren<QTextBrowser *>().size();
        ExternalLinkRecorder external;
        for (int index = 0; index < browsers; ++index)
        {
            Remote::AboutDialog about;
            about.show();
            auto *navigation = about.findChild<QListWidget *>();
            auto *pages = about.findChild<QStackedWidget *>();
            auto *browser = about.findChildren<QTextBrowser *>().at(index);
            const QUrl base(u"qrc:/qbitra/legal/doc/distribution.md"_s);
            browser->setHtml(u"<p>Original document</p><a href=\"%1\">Test link</a>"_s.arg(link.toHtmlEscaped()));
            browser->document()->setBaseUrl(base);
            QWidget *page = browser;
            while (page && (pages->indexOf(page) < 0))
                page = page->parentWidget();
            QVERIFY(page);
            navigation->setCurrentRow(pages->indexOf(page));
            const int row = navigation->currentRow();
            const QString body = browser->toPlainText();
            QTextCursor cursor = browser->document()->find(u"Test link"_s);
            QVERIFY(!cursor.isNull());
            cursor.setPosition(cursor.selectionStart() + 2);
            QCoreApplication::processEvents();
            browser->setTextCursor(cursor);
            browser->ensureCursorVisible();
            QSignalSpy clicked(browser, &QTextBrowser::anchorClicked);
            QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, browser->cursorRect(cursor).center());
            QVERIFY2(clicked.size() == 1, qPrintable(browser->accessibleName()));
            QCOMPARE(clicked.first().first().toUrl(), QUrl(link));
            QCOMPARE(navigation->currentRow(), row);
            QCOMPARE(pages->currentWidget(), page);
            QCOMPARE(browser->document()->baseUrl(), base);
            QCOMPARE(browser->toPlainText(), body);
            bool reported = false;
            for (const auto *label : about.findChildren<QLabel *>())
                reported |= label->text().contains(u"Unable to open link:"_s);
            QVERIFY(reported);
            QPushButton *copy = nullptr;
            for (auto *button : about.findChildren<QPushButton *>())
                if (button->text() == u"Copy link")
                    copy = button;
            QVERIFY(copy && copy->isVisible());
            QTest::mouseClick(copy, Qt::LeftButton);
            QCOMPARE(QGuiApplication::clipboard()->text(), QUrl(link).toString(QUrl::FullyEncoded));
        }
        QVERIFY(external.urls.isEmpty());
    }

    void aboutDocumentsDoNotLoadOutsideResources()
    {
        Remote::AboutDialog about;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString file = directory.filePath(u"private.txt"_s);
        QVERIFY(save(file, "private resource"));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QUrl remote(u"http://127.0.0.1:%1/image.png"_s.arg(server.serverPort()));
        for (auto *browser : about.findChildren<QTextBrowser *>())
        {
            auto *document = browser->document();
            QVERIFY(!document->resource(QTextDocument::UserResource, QUrl::fromLocalFile(file)).isValid());
            QVERIFY(!document->resource(QTextDocument::ImageResource, remote).isValid());
            QVERIFY(!document->resource(QTextDocument::UserResource, QUrl(u"qrc://host/qbitra/legal/COPYING"_s)).isValid());
            QVERIFY(!document->resource(QTextDocument::UserResource, QUrl(u"qrc:/qbitra/legal/../private/COPYING"_s)).isValid());
            browser->setHtml(u"<img src=\"%1\"><p>Offline document remains readable</p>"_s.arg(remote.toString()));
            QVERIFY(browser->toPlainText().contains(u"Offline document remains readable"_s));
            const QVariant legal = document->resource(QTextDocument::UserResource, QUrl(u"qrc:/qbitra/legal/COPYING"_s));
            QVERIFY(legal.isValid());
            QVERIFY(legal.toByteArray().contains("GNU"));
        }
        QTest::qWait(100);
        QVERIFY(!server.hasPendingConnections());
    }

    void aboutExternalLinkFailure()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        QList<QUrl> attempted;
        Remote::LegalContentAccess access;
        access.linkOpener = [&attempted](const QUrl &url) { attempted.append(url); return false; };
        Remote::AboutDialog about(access);
        about.show();
        ExternalLinkRecorder systemHandler;
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        auto *navigation = about.findChild<QListWidget *>();
        const QString original = overview->toPlainText();
        const QUrl url(u"https://example.org/source?q=1#license"_s);
        emit overview->anchorClicked(url);
        QCOMPARE(attempted, QList<QUrl> {url});
        QVERIFY(systemHandler.urls.isEmpty());
        QCOMPARE(overview->toPlainText(), original);
        QCOMPARE(navigation->currentRow(), 0);
        QPushButton *copy = nullptr;
        for (auto *button : about.findChildren<QPushButton *>())
            if (button->text() == u"Copy link")
                copy = button;
        QVERIFY(copy && copy->isVisible());
        QTest::mouseClick(copy, Qt::LeftButton);
        QCOMPARE(QGuiApplication::clipboard()->text(), url.toString(QUrl::FullyEncoded));
        navigation->setFocus();
        QTest::keyClick(navigation, Qt::Key_Down);
        QCOMPARE(navigation->currentRow(), 1);
        QVERIFY(about.isVisible());
    }

    void aboutDocumentFailure()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        const QString failed = u":/qbitra/legal/LICENSES/LGPL-3.0-only.txt"_s;
        Remote::LegalContentAccess access;
        access.documentReader = [failed](const QString &path) -> Remote::DocumentReadResult
        {
            if (path == failed)
                return {{}, u"Permission denied (simulated QFile failure)"_s};
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                return {{}, file.errorString()};
            return {QString::fromUtf8(file.readAll()), {}};
        };
        Remote::AboutDialog about(access);
        about.show();
        auto *navigation = about.findChild<QListWidget *>();
        navigation->setCurrentRow(1);
        auto *page = about.findChild<Remote::LicensePage *>();
        auto *tree = page->findChild<QTreeWidget *>();
        auto *item = tree->findItems(u"SPDXRef-Package-QtBase"_s, Qt::MatchExactly | Qt::MatchRecursive, 1).first();
        tree->setCurrentItem(item);
        auto *reader = page->documentReader();
        QVERIFY(reader->toPlainText().contains(u"Document unavailable"_s));
        QVERIFY(reader->toPlainText().contains(u"Permission denied"_s));
        QVERIFY(reader->toPlainText().contains(failed));
        QCOMPARE(reader->document()->baseUrl(), QUrl(u"qrc:/qbitra/legal/LICENSES/LGPL-3.0-only.txt"_s));
        QCOMPARE(item->text(2), u"LGPL-3.0-only"_s);
        QVERIFY(!item->isHidden());
        QPushButton *copy = nullptr;
        for (auto *button : page->findChildren<QPushButton *>())
            if (button->text() == u"Copy resource path")
                copy = button;
        QVERIFY(copy && copy->isVisible());
        copy->setFocus();
        QTest::keyClick(copy, Qt::Key_Space);
        QCOMPARE(QGuiApplication::clipboard()->text(), failed);
        auto *overview = about.findChild<QTextBrowser *>(u"textBrowserAbout"_s);
        emit overview->anchorClicked(QUrl(u"LICENSES/LGPL-3.0-only.txt"_s));
        QVERIFY(reader->toPlainText().contains(u"Permission denied"_s));
        tree->setCurrentItem(tree->findItems(u"SPDXRef-Package-Qbitra"_s, Qt::MatchExactly | Qt::MatchRecursive, 1).first());
        QFile working(u":/qbitra/legal/LICENSES/GPL-3.0-or-later.txt"_s);
        QVERIFY(working.open(QIODevice::ReadOnly | QIODevice::Text));
        QCOMPARE(reader->toPlainText(), QString::fromUtf8(working.readAll()));
        QVERIFY(!copy->isVisible());
        navigation->setFocus();
        QTest::keyClick(navigation, Qt::Key_Down);
        QCOMPARE(navigation->currentRow(), 2);
        QVERIFY(about.isVisible());
        navigation->setCurrentRow(1);
        tree->setCurrentItem(item);
        QVERIFY(copy->isVisible());
        auto *filter = page->findChild<QLineEdit *>();
        filter->setFocus();
        QTest::keyClicks(filter, "No matching SPDX component");
        QVERIFY(reader->toPlainText().contains(u"Select a component"_s));
        QVERIFY(!copy->isVisible());
    }

    void aboutAttributionDocumentFailure()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        const QString failed = u":/qbitra/legal/src/gui/thanks.html"_s;
        Remote::LegalContentAccess access;
        access.documentReader = [failed](const QString &path) -> Remote::DocumentReadResult
        {
            if (path == failed)
                return {{}, u"Read error (simulated)"_s};
            return Remote::readLegalDocument(path);
        };
        Remote::AboutDialog about(access);
        about.show();
        auto *navigation = about.findChild<QListWidget *>();
        navigation->setCurrentRow(2);
        auto *credits = about.findChild<QStackedWidget *>()->widget(2)->findChild<QListWidget *>();
        credits->setCurrentRow(2);
        auto *reader = about.findChild<QTextBrowser *>(u"textBrowserThanks"_s);
        QVERIFY(reader->toPlainText().contains(u"Document unavailable"_s));
        QVERIFY(reader->toPlainText().contains(u"Read error (simulated)"_s));
        QPushButton *copy = nullptr;
        for (auto *button : about.findChildren<QPushButton *>())
            if (button->text() == u"Copy resource path")
                copy = button;
        QVERIFY(copy && copy->isVisible());
        QTest::mouseClick(copy, Qt::LeftButton);
        QCOMPARE(QGuiApplication::clipboard()->text(), failed);
        credits->setCurrentRow(0);
        QVERIFY(reader->toPlainText().contains(u"Qbitra: initiated by lo3612"_s));
        QVERIFY(!copy->isVisible());
        credits->setCurrentRow(2);
        QVERIFY(copy->isVisible());
        credits->setCurrentRow(1);
        QVERIFY(reader->toPlainText().contains(u"Christophe Dumez"_s));
        QCOMPARE(navigation->currentRow(), 2);
    }

    void releaseSbomLicenseChoicesAndReferences()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        Remote::AboutDialog about;
        about.findChild<QListWidget *>()->setCurrentRow(1);
        auto *page = about.findChild<Remote::LicensePage *>();
        auto *tree = page->findChild<QTreeWidget *>();
        tree->setCurrentItem(tree->findItems(u"SPDXRef-Package-QtBase"_s, Qt::MatchExactly | Qt::MatchRecursive, 1).first());
        QTextBrowser *details = nullptr;
        for (auto *browser : page->findChildren<QTextBrowser *>())
            if (browser->accessibleName() == u"Component details and license links")
                details = browser;
        QVERIFY(details);
        QVERIFY(details->toPlainText().contains(u"Applicable license (licenseConcluded): LGPL-3.0-only"_s));
        QVERIFY(details->toPlainText().contains(u"Upstream declaration (licenseDeclared): LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only"_s));
        QVERIFY(details->toPlainText().contains(u"Upstream commercial option, not selected for the Qt components in this release."_s));
        const auto extracted = Remote::ReleaseSbom::embedded().document().value(u"hasExtractedLicensingInfos"_s).toArray();
        QCOMPARE(extracted.size(), 5);
        for (const auto &value : extracted)
        {
            const auto info = value.toObject();
            const QString id = info.value(u"licenseId"_s).toString();
            emit details->anchorClicked(QUrl(u"qrc:/qbitra/legal/LICENSES/"_s + id + u".txt"_s));
            QCOMPARE(page->documentReader()->toPlainText(), info.value(u"extractedText"_s).toString());
        }
        QVERIFY(localization.installSavedLanguage(u"zh_CN"_s));
        Remote::AboutDialog chinese;
        chinese.findChild<QListWidget *>()->setCurrentRow(1);
        auto *chinesePage = chinese.findChild<Remote::LicensePage *>();
        auto *chineseTree = chinesePage->findChild<QTreeWidget *>();
        chineseTree->setCurrentItem(chineseTree->findItems(u"SPDXRef-Package-Artwork-QbitraBranding"_s, Qt::MatchExactly | Qt::MatchRecursive, 1).first());
        QTextBrowser *chineseDetails = nullptr;
        for (auto *browser : chinesePage->findChildren<QTextBrowser *>())
            if (browser->accessibleName() == u"组件详情与许可证链接")
                chineseDetails = browser;
        QVERIFY(chineseDetails);
        const QString text = chineseDetails->toPlainText();
        QVERIFY(text.contains(u"GPL-2.0-or-later AND GPL-3.0-or-later"_s));
        QVERIFY(text.contains(u"licenseDeclared"_s) && text.contains(u"licenseConcluded"_s));
        QVERIFY(text.contains(u"非正式说明（非法律文本）"_s));
        QVERIFY(text.contains(u"AND 要求遵守全部列出的条款；OR 表示可选方案"_s));
    }

    void releaseSbomUnmappedMissingText()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"en"_s));
        auto document = Remote::ReleaseSbom::embedded().document();
        const QJsonObject package {{u"SPDXID"_s, u"SPDXRef-Package-New"_s}, {u"name"_s, u"New upstream component"_s},
            {u"versionInfo"_s, u"9.7"_s}, {u"licenseConcluded"_s, u"LicenseRef-New-Missing"_s},
            {u"licenseDeclared"_s, u"LicenseRef-New-Missing OR MIT"_s}};
        document.insert(u"packages"_s, QJsonArray {package});
        Remote::LicensePage page(Remote::ReleaseSbom(QJsonDocument(document).toJson()));
        page.show();
        const auto *item = page.findChild<QTreeWidget *>()->topLevelItem(0)->child(0);
        QCOMPARE(item->text(0), u"New upstream component"_s);
        QCOMPARE(item->text(2), u"LicenseRef-New-Missing"_s);
        QCOMPARE(item->parent()->text(0), u"Other components"_s);
        QVERIFY(page.documentReader()->toPlainText().contains(u"Document unavailable"_s));
        const QString path = u":/qbitra/legal/LICENSES/LicenseRef-New-Missing.txt"_s;
        QVERIFY(page.documentReader()->toPlainText().contains(path));
        bool canCopy = false;
        for (auto *button : page.findChildren<QPushButton *>())
            if (button->text() == u"Copy resource path")
            {
                QVERIFY(button->isVisible());
                QTest::mouseClick(button, Qt::LeftButton);
                QCOMPARE(QGuiApplication::clipboard()->text(), path);
                canCopy = true;
            }
        QVERIFY(canCopy);
    }

    void aboutCommonLicenseTargets()
    {
        Remote::AboutDialog about;
        about.show();
        auto *navigation = about.findChild<QListWidget *>();
        auto *pages = about.findChild<QStackedWidget *>();
        auto *reader = about.findChild<Remote::LicensePage *>()->documentReader();
        QFile text(u":/qbitra/legal/LICENSES/LicenseRef-Qt-Commercial.txt"_s);
        QVERIFY(text.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString original = QString::fromUtf8(text.readAll());
        for (auto *browser : about.findChildren<QTextBrowser *>())
        {
            QWidget *page = browser;
            while (page && (pages->indexOf(page) < 0))
                page = page->parentWidget();
            QVERIFY(page);
            navigation->setCurrentRow(pages->indexOf(page));
            emit browser->anchorClicked(QUrl(u"qbitra:license/LicenseRef-Qt-Commercial"_s));
            QCOMPARE(navigation->currentRow(), 1);
            QCOMPARE(reader->toPlainText(), original);
        }
    }

    void aboutLegalDocumentFragments()
    {
        const QUrl base(u"qrc:/qbitra/legal/doc/distribution.md"_s);
        const QUrl anchor(u"#corresponding-source"_s);
        QCOMPARE(Remote::legalDocumentPath(base, anchor), u"doc/distribution.md"_s);
        Remote::AboutDialog about;
        auto *page = about.findChild<Remote::LicensePage *>();
        page->showDocument(base);
        const QString text = page->documentReader()->toPlainText();
        page->showDocument(anchor);
        QCOMPARE(page->documentReader()->document()->baseUrl(), base);
        QCOMPARE(page->documentReader()->toPlainText(), text);
        emit page->documentReader()->anchorClicked(anchor);
        QCOMPARE(page->documentReader()->document()->baseUrl(), base);
        QCOMPARE(page->documentReader()->toPlainText(), text);
        for (const auto *label : about.findChildren<QLabel *>())
            QVERIFY(!label->text().contains(u"Unable to open link:"_s));
        QVERIFY(Remote::legalDocumentPath(QUrl(u"file:///private.txt"_s), anchor).isEmpty());
    }

    void sourcesAndFileOpen()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"娴嬭瘯 source.TORRENT"_s);
        QVERIFY(save(path, "test"));
        QCOMPARE(Activation::normalizeSource(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)), path);
        QVERIFY(Activation::normalizeSource(dir.filePath(u"missing.torrent"_s)).isEmpty());
        QCOMPARE(Activation::normalizeSource(magnet), magnet);

        QStringList received;
        Activation activation(dir.filePath(u"settings.ini"_s), [&](QStringList sources) { received.append(sources); });
        qApp->installEventFilter(&activation);
        QFileOpenEvent fileOpen {path};
        QVERIFY(QApplication::sendEvent(qApp, &fileOpen));
        QFileOpenEvent urlOpen {QUrl(magnet)};
        QVERIFY(QApplication::sendEvent(qApp, &urlOpen));
        QCOMPARE(received, QStringList({path, magnet}));
    }

    void forwardAndPromote()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString settingsPath = dir.filePath(u"settings.ini"_s);
        const QString payloadPath = dir.filePath(u"received.json"_s);
        const QString path = dir.filePath(u"娴嬭瘯 file.torrent"_s);
        QVERIFY(save(path, "test"));

        QProcess first;
        first.start(QCoreApplication::applicationFilePath(), {u"--ipc-peer"_s, settingsPath, payloadPath});
        QVERIFY(first.waitForReadyRead(5000));
        QCOMPARE(first.readAllStandardOutput().trimmed(), QByteArray("ready"));

        QStringList takeover;
        QElapsedTimer timer;
        timer.start();
        Activation second(settingsPath, [&](QStringList sources) { takeover.append(sources); });
        QVERIFY(takeover.isEmpty());
        QVERIFY(timer.elapsed() < 500);

        QProcess sender;
        sender.start(QCoreApplication::applicationFilePath(),
            {u"--ipc-send"_s, settingsPath, path, magnet});
        QVERIFY(sender.waitForFinished(7000));
        QCOMPARE(sender.exitCode(), 0);
        QVERIFY(first.waitForFinished(5000));
        QCOMPARE(first.exitCode(), 0);
        QFile received(payloadPath);
        QVERIFY(received.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(received.readAll()).array(), QJsonArray::fromStringList({path, magnet}));
        QVERIFY(takeover.isEmpty());

        QCOMPARE(second.routeStartupSources({}), Activation::ForwardResult::Primary);
        QProcess afterRestart;
        afterRestart.start(QCoreApplication::applicationFilePath(), {u"--ipc-send"_s, settingsPath, magnet});
        QTRY_COMPARE_WITH_TIMEOUT(afterRestart.state(), QProcess::NotRunning, 7000);
        QCOMPARE(afterRestart.exitCode(), 0);
        QCOMPARE(takeover, QStringList({magnet}));
    }

    void completionProgressAndTimeDeltas()
    {
        TorrentNotificationTracker tracking;
        const QString id = u"id"_s;
        QHash<QString, QJsonObject> torrents {{id, torrent(.5, 10, -1, u"downloading"_s)}};
        tracking.setInitialSnapshot(torrents);
        torrents[id] = torrent(.5, 10, 42, u"downloading"_s);
        QVERIFY(tracking.update(torrents, {id}, {}).completed.isEmpty());
        torrents[id] = torrent(1, 0, 42, u"uploading"_s);
        QCOMPARE(tracking.update(torrents, {id}, {}).completed, QStringList({u"Torrent"_s}));
        QVERIFY(tracking.update(torrents, {id}, {}).completed.isEmpty());
        torrents[id] = torrent(.5, 10, 42, u"checkingDL"_s);
        QVERIFY(tracking.update(torrents, {id}, {}).completed.isEmpty());
        torrents[id] = torrent(1, 0, 42, u"checkingUP"_s);
        QVERIFY(tracking.update(torrents, {id}, {}).completed.isEmpty());
        torrents[id] = torrent(1, 0, 55, u"uploading"_s);
        QCOMPARE(tracking.update(torrents, {id}, {}).completed.size(), 1);
    }

    void newlyAddedErrorsNotifyOnce()
    {
        TorrentNotificationTracker tracking;
        QHash<QString, QJsonObject> torrents;
        tracking.setInitialSnapshot(torrents);
        for (const QString &state : {u"error"_s, u"missingFiles"_s})
        {
            torrents.insert(state, torrent(.5, 10, -1, state));
            QCOMPARE(tracking.update(torrents, {state}, {}).errors, QStringList({u"Torrent"_s}));
            QVERIFY(tracking.update(torrents, {state}, {}).errors.isEmpty());
        }
        tracking.reset();
        tracking.setInitialSnapshot(torrents);
        QVERIFY(tracking.update(torrents, torrents.keys(), {}).errors.isEmpty());
    }

    void errorsAndReconnectionBaseline()
    {
        TorrentNotificationTracker tracking;
        const QString id = u"id"_s;
        QHash<QString, QJsonObject> torrents {{id, torrent(.5, 10, -1, u"downloading"_s)}};
        tracking.setInitialSnapshot(torrents);
        torrents[id] = torrent(.5, 10, -1, u"error"_s);
        QCOMPARE(tracking.update(torrents, {id}, {}).errors, QStringList({u"Torrent"_s}));
        QVERIFY(tracking.update(torrents, {id}, {}).errors.isEmpty());
        torrents[id] = torrent(.5, 10, -1, u"missingFiles"_s);
        QVERIFY(tracking.update(torrents, {id}, {}).errors.isEmpty());
        tracking.reset();
        torrents[id] = torrent(1, 0, 42, u"missingFiles"_s);
        const auto baseline = tracking.update(torrents, {id}, {});
        QVERIFY(baseline.errors.isEmpty());
        QVERIFY(baseline.completed.isEmpty());
        tracking.setInitialSnapshot(torrents);
        QVERIFY(tracking.update(torrents, {id}, {}).errors.isEmpty());
        torrents[id] = torrent(1, 0, 42, u"uploading"_s);
        QVERIFY(tracking.update(torrents, {id}, {}).errors.isEmpty());
        torrents[id] = torrent(1, 0, 42, u"missingFiles"_s);
        QCOMPARE(tracking.update(torrents, {id}, {}).errors.size(), 1);
    }

    void cachedTaskMenuDuringHandshake()
    {
        QTcpServer mock;
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        int versionRequests = 0;
        int postRequests = 0;
        const QString id(40, u'a');
        connect(&mock, &QTcpServer::newConnection, &mock, [&]
        {
            while (auto *socket = mock.nextPendingConnection())
            {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, &mock,
                    [&, socket, request = QByteArray(), handled = false]() mutable
                {
                    if (handled)
                        return;
                    request += socket->readAll();
                    const auto headerEnd = request.indexOf("\r\n\r\n");
                    if (headerEnd < 0)
                        return;
                    const auto headers = request.first(headerEnd).split('\n');
                    int size = 0;
                    for (const auto &header : headers)
                        if (header.toLower().startsWith("content-length:"))
                            size = header.sliced(15).trimmed().toInt();
                    if (request.size() < headerEnd + 4 + size)
                        return;
                    handled = true;
                    postRequests += request.startsWith("POST ");
                    const auto path = headers.first().split(' ').value(1).split('?').first();
                    QByteArray response = "{}";
                    if (path == "/api/v2/app/version")
                    {
                        // Keep the second handshake pending with an empty profile and cached tasks.
                        if (++versionRequests == 2)
                            return;
                        response = "v5.3.0";
                    }
                    else if (path == "/api/v2/app/webapiVersion")
                        response = "2.16.2";
                    else if (path == "/api/v2/sync/maindata")
                    {
                        response = QByteArray(R"({"rid":1,"full_update":true,"torrents":{"%1":{"name":"Cached task","state":"downloading"}},"server_state":{}})")
                            .replace("%1", id.toLatin1());
                    }
                    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                        + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                    socket->disconnectFromHost();
                });
            }
        });
        Remote::Connection connection;
        Remote::MainWindow window(&connection);
        window.show();
        Remote::ConnectionOptions options;
        options.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(mock.serverPort()));
        options.pollIntervalMs = 60000;
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        auto *view = window.taskView();
        QTRY_COMPARE(view->model()->rowCount(), 1);
        QVERIFY(connection.profile());
        QVERIFY(connection.profile()->endpoint(Remote::Operation::SetTorrentDownloadPath));
        view->selectAll();
        QCOMPARE(window.selectedIDs(), QStringList({id}));

        connection.connectToServer(options);
        QTRY_COMPARE(versionRequests, 2);
        QCOMPARE(connection.state(), Remote::Connection::State::Connecting);
        QVERIFY(!connection.profile());
        QCOMPARE(view->model()->rowCount(), 1);
        QCOMPARE(window.selectedIDs(), QStringList({id}));
        QTRY_VERIFY(view->isVisible());

        bool menuOpened = false;
        bool mutationsDisabled = true;
        bool copyAvailable = false;
        QString copiedIDs;
        QStringList labels;
        QTimer::singleShot(0, &window, [&]
        {
            if (auto *menu = window.findChild<QMenu *>(u"taskContextMenu"_s))
            {
                menuOpened = menu->isVisible();
                for (auto *action : menu->actions())
                {
                    labels.append(action->text());
                    if (!action->isSeparator() && !action->menu())
                        mutationsDisabled &= !action->isEnabled();
                    if ((action->text() != u"Copy") || !action->menu())
                        continue;
                    for (auto *copy : action->menu()->actions())
                    {
                        if (copy->text() != u"Torrent IDs")
                            continue;
                        copyAvailable = action->isEnabled() && copy->isEnabled();
                        const QString previous = QApplication::clipboard()->text();
                        copy->trigger();
                        copiedIDs = QApplication::clipboard()->text();
                        QApplication::clipboard()->setText(previous);
                    }
                }
            }
            for (auto *menu : window.findChildren<QMenu *>())
                menu->close();
        });
        emit view->customContextMenuRequested(view->visualRect(view->model()->index(0, 0)).center());
        QVERIFY(menuOpened);
        QVERIFY(mutationsDisabled);
        QVERIFY(!labels.contains(u"Set final save path…"_s));
        QVERIFY(!labels.contains(u"Set or clear temporary download path…"_s));
        QVERIFY(copyAvailable);
        QCOMPARE(copiedIDs, id);
        QCOMPARE(postRequests, 0);
    }

    void brandAndThemedTray()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath(u"settings.ini"_s), QSettings::IniFormat);
        Remote::initializeAppearance(&settings);
        auto *theme = Remote::UIThemeManager::instance();
        QCOMPARE(trayIcon(false).pixmap(64, 64).toImage(), Remote::applicationIcon().pixmap(64, 64).toImage());
        QVERIFY(save(dir.filePath(u"config.json"_s), "{}"));
        const QByteArray icon = R"(<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64"><rect width="64" height="64" fill="red"/></svg>)";
        QVERIFY(save(dir.filePath(u"icons/light/qbittorrent-tray.svg"_s), icon));
        QVERIFY(save(dir.filePath(u"icons/dark/qbittorrent-tray.svg"_s), QByteArray(icon).replace("red", "green")));
        theme->setTheme(true, dir.path(), false);
        theme->setColorMode(Remote::ThemeColorMode::Light);
        QCOMPARE(trayIcon(false).pixmap(64, 64).toImage().pixelColor(32, 32), QColor(u"red"));
        theme->setColorMode(Remote::ThemeColorMode::Dark);
        QCOMPARE(trayIcon(false).pixmap(64, 64).toImage().pixelColor(32, 32), QColor(u"green"));
        const QColor gray = trayIcon(true).pixmap(64, 64).toImage().pixelColor(32, 32);
        QCOMPARE(gray.red(), gray.green());
        QCOMPARE(gray.green(), gray.blue());
        QCOMPARE(gray.alpha(), 255);
    }
};

int main(int argc, char **argv)
{
    const QString isolated = qEnvironmentVariable("QBITRA_SINGLE_INSTANCE_SETTINGS");
    if (!isolated.isEmpty())
    {
        if (argc == 3 && QByteArray(argv[1]) == "--fixture-credential")
            return Remote::CredentialStore::set(QString::fromUtf8(argv[2]),
                {.authentication = Remote::Authentication::UsernamePassword, .username = u"fixture"_s, .secret = u"fixture-password"_s}) ? 0 : 6;
        if (argc == 3 && QByteArray(argv[1]) == "--fixture-remove-credential")
            return Remote::CredentialStore::remove(QString::fromUtf8(argv[2])) ? 0 : 6;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, isolated);
        return qbitraEntryPoint(argc, argv);
    }
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.value(1) == u"--ipc-peer")
    {
        Activation activation(args.at(2), [&](QStringList sources)
        {
            if (!save(args.at(3), QJsonDocument(QJsonArray::fromStringList(sources)).toJson()))
                app.exit(8);
            else
                QTimer::singleShot(100, &app, &QCoreApplication::quit);
        });
        if (activation.routeStartupSources({}) != Activation::ForwardResult::Primary) return 7;
        QTextStream(stdout) << "ready" << Qt::endl;
        QTimer::singleShot(8000, &app, [&] { app.exit(9); });
        return app.exec();
    }
    if (args.value(1) == u"--ipc-send")
    {
        Activation activation(args.at(2), [](QStringList) {});
        return activation.routeStartupSources(args.mid(3)) == Activation::ForwardResult::Accepted ? 0 : 1;
    }
    DesktopChecks checks;
    return QTest::qExec(&checks, argc, argv);
}

#include "desktop_checks.moc"
