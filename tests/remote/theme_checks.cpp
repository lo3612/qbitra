// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <QWidget>

#include "remote/appearance.h"
#include "remote/connection.h"
#include "remote/optionsdialog.h"
#include "remote/uitememanager.h"
#include "remote/uithemedialog.h"

using namespace Qt::Literals::StringLiterals;
using Remote::ColorScheme;
using Remote::ThemeColorMode;
using Remote::UIThemeManager;

namespace
{
    bool writeFile(const QString &path, const QByteArray &contents)
    {
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return false;
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && (file.write(contents) == contents.size());
    }

    const QByteArray config = R"({
        "colors":{"Palette.Window":"#567789", "Palette.TextInactive":"#456789", "TransferList.Error":"#bb4927"},
        "colors.light":{"Palette.Window":"#dcddde", "Palette.TextDisabled":"#9a9b9c"},
        "colors.dark":{"Palette.Window":"#2c303a", "Palette.TextDisabled":"#737d89","Palette.PlaceholderText":"#91a4ba","Palette.Accent":"#bb88ff"}
    })";
    const QByteArray icon = R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><rect width="16" height="16" fill="blue"/></svg>)";
}

class ThemeChecks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void layeredFolderTheme();
    void ownedActionIconsFollowTheme();
    void bundleIsolation();
    void paletteEditorAndOptions();
private:
    QTemporaryDir m_temporary;
};

void ThemeChecks::initTestCase()
{
    QVERIFY(m_temporary.isValid());
    QStandardPaths::setTestModeEnabled(true);
    QApplication::setApplicationName(u"QbitraThemeChecks-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces));
    Remote::initializeAppearance();
    Remote::setStyleChoice(Remote::StyleChoice::Fusion);
}

void ThemeChecks::layeredFolderTheme()
{
    const QString folder = m_temporary.filePath(u"folder named with spaces.qbtheme"_s);
    const QString path = folder + u"/config.json"_s;
    QVERIFY(writeFile(path, config));
    QVERIFY(writeFile(folder + u"/stylesheet.qss"_s, "QLabel#Common{ margin: 2px; }"));
    QVERIFY(writeFile(folder + u"/stylesheet.light.qss"_s, "QLabel#Light { margin: 4px; }"));
    QVERIFY(writeFile(folder + u"/stylesheet.dark.qss"_s, "QLabel#Dark { margin: 8px; }"));
    for (const QString &subdir : {u"/icons/"_s, u"/icons/light/"_s, u"/icons/dark/"_s})
        QVERIFY(writeFile(folder + subdir + u"torrent-start.svg",
            QByteArray(icon).replace("blue", subdir.contains(u"light") ? "red" : subdir.contains(u"dark") ? "green" : "blue")));

    auto *manager = UIThemeManager::instance();
    QString error;
    QVERIFY2(manager->validateTheme(folder, &error), qPrintable(error));
    QVERIFY2(manager->validateTheme(path, &error), qPrintable(error));
    manager->setTheme(true, path, false);
    Remote::setColorScheme(ColorScheme::Dark);
    QTRY_COMPARE(QApplication::palette().color(QPalette::Active, QPalette::Window), QColor(u"#2c303a"));
    QCOMPARE(QApplication::palette().color(QPalette::Disabled, QPalette::Text), QColor(u"#737d89"));
    QCOMPARE(QApplication::palette().color(QPalette::Inactive, QPalette::Text), QColor(u"#456789"));
    QCOMPARE(QApplication::palette().color(QPalette::PlaceholderText), QColor(u"#91a4ba"));
    QCOMPARE(QApplication::palette().color(QPalette::Accent), QColor(u"#bb88ff"));
    QCOMPARE(manager->color(u"TransferList.Error"_s), QColor(u"#bb4927"));
    QVERIFY(qApp->styleSheet().indexOf(u"#Common") < qApp->styleSheet().indexOf(u"#Dark"));
    QVERIFY(!qApp->styleSheet().contains(u"#Light"));
    QCOMPARE(manager->icon(u"torrent-start"_s).pixmap(16, 16).toImage().pixelColor(8, 8), QColor(u"#008000"));
    QVERIFY(!manager->icon(u"torrent-start"_s).pixmap(16, 16).isNull());
    Remote::setColorScheme(ColorScheme::Light);
    QTRY_COMPARE(QApplication::palette().color(QPalette::Active, QPalette::Window), QColor(u"#dcddde"));
    QCOMPARE(QApplication::palette().color(QPalette::Disabled, QPalette::Text), QColor(u"#9a9b9c"));
    QVERIFY(qApp->styleSheet().contains(u"#Light"));
    QCOMPARE(manager->icon(u"torrent-start"_s).pixmap(16, 16).toImage().pixelColor(8, 8), QColor(u"#ff0000"));
    QVERIFY(!qApp->styleSheet().contains(u"#Dark"));

    QSignalSpy changed(manager, &UIThemeManager::themeChanged);
    QVERIFY(writeFile(path, "not json"));
    QVERIFY(!manager->reloadCustomTheme(&error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(changed.size(), 0);
    QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(u"#dcddde"));
    QVERIFY(qApp->styleSheet().contains(u"#Light"));
    QCOMPARE(manager->icon(u"torrent-start"_s).pixmap(16, 16).toImage().pixelColor(8, 8), QColor(u"#ff0000"));
    QVERIFY(writeFile(path, config));
    QVERIFY(writeFile(folder + u"/stylesheet.light.qss"_s, QByteArray(1024 * 1024 + 1, ' ')));
    QVERIFY(!manager->reloadCustomTheme(&error));
    QVERIFY(error.contains(u"1 MiB"));
    QVERIFY(writeFile(folder + u"/stylesheet.light.qss"_s, "QLabel#NewLight { margin: 6px; }"));
    QVERIFY2(manager->reloadCustomTheme(&error), qPrintable(error));
    QCOMPARE(changed.size(), 1);
    QVERIFY(qApp->styleSheet().contains(u"#NewLight"));
    manager->setTheme(false, {}, false);
    QVERIFY(qApp->styleSheet().isEmpty());
    QVERIFY(QApplication::palette().color(QPalette::Window) != QColor(u"#dcddde"));
}

void ThemeChecks::ownedActionIconsFollowTheme()
{
    auto *manager = UIThemeManager::instance();
    const QString folder = m_temporary.filePath(u"owned-actions"_s);
    QVERIFY(writeFile(folder + u"/icons/light/torrent-start.svg"_s, QByteArray(icon).replace("blue", "red")));
    QVERIFY(writeFile(folder + u"/icons/dark/torrent-start.svg"_s, QByteArray(icon).replace("blue", "green")));
    manager->setTheme(true, folder, false);
    Remote::setColorScheme(ColorScheme::Light);

    QWidget window;
    QAction windowAction(&window);
    QLineEdit field(&window);
    QAction fieldAction(&field);
    QAction applicationAction(qApp);
    const QList<QAction *> actions {&windowAction, &fieldAction, &applicationAction};
    for (QAction *action : actions)
        Remote::setThemedIcon(action, u"torrent-start"_s);
    const auto iconColor = [](const QAction &action)
    {
        return action.icon().pixmap(16, 16).toImage().pixelColor(8, 8);
    };
    for (const QAction *action : actions)
        QCOMPARE(iconColor(*action), QColor(u"#ff0000"));

    Remote::setColorScheme(ColorScheme::Dark);
    for (const QAction *action : actions)
        QTRY_COMPARE(iconColor(*action), QColor(u"#008000"));

    const QString secondFolder = m_temporary.filePath(u"owned-actions-second"_s);
    QVERIFY(writeFile(secondFolder + u"/icons/torrent-start.svg"_s, icon));
    manager->setTheme(true, secondFolder, false);
    for (const QAction *action : actions)
        QTRY_COMPARE(iconColor(*action), QColor(u"#0000ff"));
    manager->setTheme(false, {}, false);
}

void ThemeChecks::bundleIsolation()
{
    auto *manager = UIThemeManager::instance();
    const auto makeBundle = [this](const QString &id, const QByteArray &entry)
    {
        const QString root = m_temporary.filePath(id);
        if (!writeFile(root + u"/config.json"_s, entry)
            || !writeFile(root + u"/icons/torrent-start.svg"_s, icon)
            || !writeFile(root + u"/stylesheet.qss"_s, R"(QLabel#Bundle { image: url(:/uitheme/icons/torrent-start.svg); })")
            || !writeFile(root + u"/theme.qrc"_s,
                R"(<RCC><qresource prefix="/"><file>config.json</file><file>stylesheet.qss</file><file>icons/torrent-start.svg</file></qresource></RCC>)"))
            return QString();
        const QString bundle = root + u".qbtheme";
        QProcess rcc;
        rcc.setWorkingDirectory(root);
        rcc.start(QString::fromLocal8Bit(QBITRA_TEST_RCC), {u"-binary"_s, u"theme.qrc"_s, u"-o"_s, bundle});
        if (!rcc.waitForFinished(5000) || rcc.exitCode() != 0)
            return QString();
        return bundle;
    };
    const QString validA = makeBundle(u"alpha"_s, R"({"colors":{"Palette.Window":"#31657c"}})");
    const QString invalid = makeBundle(u"invalid"_s, "x");
    const QString validB = makeBundle(u"beta"_s, R"({"colors":{"Palette.Window":"#5a556b"}})");
    QVERIFY(!validA.isEmpty() && !invalid.isEmpty() && !validB.isEmpty());

    QString error;
    manager->setTheme(true, validA, false);
    QTRY_COMPARE(QApplication::palette().color(QPalette::Window), QColor(u"#31657c"));
    const QString firstSheet = qApp->styleSheet();
    const QString firstAsset = firstSheet.section(u"url("_s, 1).section(u')', 0, 0);
    QVERIFY2(QFile::exists(firstAsset), qPrintable(firstAsset));
    QVERIFY(!manager->validateTheme(invalid, &error));
    QCOMPARE(qApp->styleSheet(), firstSheet);
    manager->setTheme(true, invalid, false);
    QCOMPARE(manager->customThemePath(), validA);
    QVERIFY(!manager->icon(u"torrent-start"_s).pixmap(16, 16).isNull());
    QVERIFY2(manager->validateTheme(validB, &error), qPrintable(error));
    manager->setTheme(true, validB, false);
    QTRY_COMPARE(QApplication::palette().color(QPalette::Window), QColor(u"#5a556b"));
    const QString secondAsset = qApp->styleSheet().section(u"url("_s, 1).section(u')', 0, 0);
    QVERIFY(QFile::exists(secondAsset));
    QVERIFY(firstAsset != secondAsset);
    QVERIFY2(manager->reloadCustomTheme(&error), qPrintable(error));
    manager->setTheme(false, {}, false);
}

void ThemeChecks::paletteEditorAndOptions()
{
    auto *manager = UIThemeManager::instance();
    QString error;
    const QColor previewColor(u"#276c8b");
    QVERIFY2(manager->storeDefaultTheme({}, {{u"Palette.Highlight"_s, previewColor}}, {}, {}, &error), qPrintable(error));
    Remote::setColorScheme(ColorScheme::Dark);
    QTRY_COMPARE(QApplication::palette().color(QPalette::Highlight), previewColor);
    QSettings settings(m_temporary.filePath(u"client.ini"_s), QSettings::IniFormat);

    Remote::UIThemeDialog editor(&settings);
    editor.show();
    QTest::qWait(150);
    auto *tabs = editor.findChild<QTabWidget *>();
    QVERIFY(tabs && tabs->count() >= 2);
    QVERIFY(editor.grab().save(qEnvironmentVariable("QBITRA_THEME_CHECK_CAPTURE")));
    const auto search = editor.findChildren<QLineEdit *>();
    QVERIFY(std::ranges::any_of(search, [](const QLineEdit *field) { return field->isVisible(); }));
    for (auto *field : search)
    {
        if (field->isVisible())
        {
            field->setText(u"Palette.Highlight"_s);
            break;
        }
    }
    editor.reject();
    QCOMPARE(QApplication::palette().color(QPalette::Highlight), previewColor);

    const QString folder = m_temporary.filePath(u"options-theme"_s);
    QVERIFY(writeFile(folder + u"/config.json"_s, config));
    Remote::Connection connection;
    Remote::OptionsDialog options(&connection, nullptr, &settings);
    options.show();
    auto *theme = options.findChild<QGroupBox *>(u"checkUseCustomTheme"_s);
    auto *picker = options.findChild<QWidget *>(u"customThemeFilePath"_s);
    auto *status = options.findChild<QLabel *>(u"externalThemeStatus"_s);
    auto *reload = options.findChild<QPushButton *>(u"reloadExternalTheme"_s);
    QVERIFY(theme && picker && status && reload);
    auto *field = picker->findChild<QLineEdit *>();
    QVERIFY(field);
    theme->setChecked(true);
    field->setText(folder + u"/missing"_s);
    QTRY_VERIFY(status->text().contains(u"does not exist"));
    QVERIFY(!reload->isEnabled());
    field->setText(folder);
    QTRY_VERIFY(status->text().contains(u"valid"));
    QCOMPARE(manager->useCustomTheme(), false);
    auto *buttons = options.findChild<QDialogButtonBox *>(u"buttonBox"_s);
    QVERIFY(buttons);
    buttons->button(QDialogButtonBox::Apply)->click();
    QTRY_VERIFY(manager->useCustomTheme());
    QTRY_VERIFY(reload->isEnabled());
    QVERIFY(writeFile(folder + u"/config.json"_s, "not json"));
    reload->click();
    QTRY_VERIFY(status->text().contains(u"Could not reload"));
    QVERIFY(manager->useCustomTheme());
    QCOMPARE(manager->customThemePath(), folder);
    manager->setTheme(false, {}, false);
    QVERIFY(manager->storeDefaultTheme({}, {}, {}, {}, &error));
}

QTEST_MAIN(ThemeChecks)
#include "theme_checks.moc"
