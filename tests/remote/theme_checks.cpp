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
#include <QJsonDocument>
#include <QJsonObject>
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
    void cleanup();
    void defaultStorePreservesUnknownAndConflicts();
    void defaultStoreFaults_data();
    void defaultStoreFaults();
    void defaultStoreCleanupRecovery();
    void defaultThemePublication();
    void draftOnlyEditor();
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

void ThemeChecks::cleanup()
{
    Remote::DefaultThemeStore::failNextForTesting(Remote::DefaultThemeStore::Fault::None);
}

void ThemeChecks::defaultStorePreservesUnknownAndConflicts()
{
    using namespace Remote;
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString root = temporary.filePath(u"default"_s);
    QVERIFY(writeFile(root + u"/config.json"_s,
        R"({"future":{"array":[1,true,"x"]},"colors.light":{"Future.Color":{"opaque":true},"Palette.Highlight":"#123456"},"colors":{"Future.Common":"unknown"}})"));
    QVERIFY(writeFile(root + u"/icons/light/future.svg"_s, "unmanaged opaque bytes"));
    QVERIFY(writeFile(root + u"/stylesheet.qss"_s, "/* unmanaged stylesheet */"));
    DefaultThemeStore store(root);
    DefaultThemeDraft baseline;
    QString error;
    QVERIFY2(store.load(&baseline, &error), qPrintable(error));
    auto draft = baseline;
    draft.lightColors.insert(u"Palette.Highlight"_s, QColor(u"#abcdef"));
    draft.lightIcons.insert(u"torrent-start"_s, {icon, "svg"});
    auto transaction = store.prepare(draft, baseline.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    // An abandoned prepared transaction does not alter formal storage.
    DefaultThemeDraft blocked;
    QVERIFY(!store.load(&blocked, &error));
    QVERIFY(error.contains(u"in progress"));
    transaction.reset();
    QVERIFY2(store.load(&blocked, &error), qPrintable(error));
    QVERIFY(blocked == baseline);
    QVERIFY(blocked.baselineSnapshot == baseline.baselineSnapshot);
    QVERIFY(!QFileInfo::exists(root + u".stage"_s));
    QVERIFY(!QFileInfo::exists(root + u".journal"_s));
    transaction = store.prepare(draft, baseline.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    QVERIFY2(transaction->commit(&error), qPrintable(error));
    const auto resultingSnapshot = transaction->draft().baselineSnapshot;
    transaction.reset();
    DefaultThemeDraft loaded;
    QVERIFY2(store.load(&loaded, &error), qPrintable(error));
    QVERIFY(loaded == draft);
    QVERIFY(loaded.baselineSnapshot == resultingSnapshot);
    QFile file(root + u"/config.json"_s);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto object = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QVERIFY(object.value(u"future"_s).toObject().contains(u"array"_s));
    QVERIFY(object.value(u"colors.light"_s).toObject().value(u"Future.Color"_s).isObject());
    QCOMPARE(object.value(u"colors"_s).toObject().value(u"Future.Common"_s).toString(), u"unknown"_s);
    for (const QString &unmanagedPath : {u"/icons/light/future.svg"_s, u"/stylesheet.qss"_s})
    {
        QFile unmanaged(root + unmanagedPath);
        QVERIFY(unmanaged.open(QIODevice::ReadOnly));
        QCOMPARE(unmanaged.readAll(), unmanagedPath.contains(u"stylesheet")
            ? QByteArray("/* unmanaged stylesheet */") : QByteArray("unmanaged opaque bytes"));
    }
    QVERIFY(!store.prepare(draft, baseline.baselineSnapshot, &error));
    QVERIFY(error.contains(u"changed outside"));
    QVERIFY(!store.prepare(draft, {}, &error));
    // A non-cooperating writer after prepare must also cause a conflict.
    transaction = store.prepare(loaded, loaded.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    QVERIFY(writeFile(root + u"/new-unmanaged.txt"_s, "external change"));
    QVERIFY(!transaction->commit(&error));
    transaction.reset();
    QVERIFY(QFileInfo::exists(root + u"/new-unmanaged.txt"_s));
    auto invalid = loaded;
    invalid.lightIcons.insert(u"../escape"_s, {icon, "svg"});
    QVERIFY2(store.load(&loaded, &error), qPrintable(error));
    QVERIFY(!store.prepare(invalid, loaded.baselineSnapshot, &error));
    QVERIFY(!QFileInfo::exists(root + u".stage"_s));
    QVERIFY(!QFileInfo::exists(root + u".journal"_s));
    invalid = loaded;
    invalid.lightIcons.insert(u"torrent-start"_s, {"not an image", "svg"});
    QVERIFY(!store.prepare(invalid, loaded.baselineSnapshot, &error));
    QVERIFY(!QFileInfo::exists(root + u".journal"_s));
}

void ThemeChecks::defaultStoreFaults_data()
{
    QTest::addColumn<int>("fault");
    QTest::addColumn<bool>("existing");
    using Fault = Remote::DefaultThemeStore::Fault;
    for (const bool existing : {false, true})
    {
        for (const Fault fault : {Fault::StageWrite, Fault::JournalWrite, Fault::BackupRename,
            Fault::InstallRename, Fault::CommitMarker, Fault::Rollback})
        {
            if (!existing && fault == Fault::BackupRename)
                continue;
            QTest::newRow(qPrintable(QString::number(static_cast<int>(fault)) + (existing ? u"-existing"_s : u"-new"_s)))
                << static_cast<int>(fault) << existing;
        }
    }
}

void ThemeChecks::defaultStoreFaults()
{
    using namespace Remote;
    QFETCH(int, fault);
    QFETCH(bool, existing);
    const auto point = static_cast<DefaultThemeStore::Fault>(fault);
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString root = temporary.filePath(u"default"_s);
    if (existing)
    {
        QVERIFY(writeFile(root + u"/config.json"_s, R"({"colors.dark":{"Palette.Highlight":"#123456"},"unknown":true})"));
        QVERIFY(writeFile(root + u"/icons/dark/torrent-start.svg"_s, icon));
    }
    DefaultThemeStore store(root);
    DefaultThemeDraft baseline;
    QString error;
    QVERIFY2(store.load(&baseline, &error), qPrintable(error));
    auto draft = baseline;
    draft.darkColors.insert(u"Palette.Highlight"_s, QColor(u"#987654"));
    draft.darkIcons.insert(u"torrent-start"_s, {QByteArray(icon).replace("blue", "red"), "svg"});
    DefaultThemeStore::failNextForTesting(point);
    auto transaction = store.prepare(draft, baseline.baselineSnapshot, &error);
    if (point == DefaultThemeStore::Fault::StageWrite || point == DefaultThemeStore::Fault::JournalWrite)
        QVERIFY(!transaction);
    else
    {
        QVERIFY2(transaction, qPrintable(error));
        QVERIFY(!transaction->commit(&error));
    }
    QVERIFY(!error.isEmpty());
    transaction.reset();
    if (point == DefaultThemeStore::Fault::Rollback)
        QVERIFY(QFileInfo::exists(root + u".journal"_s));
    // Loading performs restart recovery without publishing the staged partial candidate.
    DefaultThemeDraft recovered;
    QVERIFY2(store.load(&recovered, &error), qPrintable(error));
    QVERIFY(recovered == baseline);
    QVERIFY(recovered.baselineSnapshot == baseline.baselineSnapshot);
    QCOMPARE(QFileInfo::exists(root), existing);
    QVERIFY(!QFileInfo::exists(root + u".stage"_s));
    QVERIFY(!QFileInfo::exists(root + u".backup"_s));
    QVERIFY(!QFileInfo::exists(root + u".journal"_s));
}

void ThemeChecks::defaultStoreCleanupRecovery()
{
    using namespace Remote;
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString root = temporary.filePath(u"default"_s);
    QVERIFY(writeFile(root + u"/config.json"_s, "{\"old\":true}"));
    DefaultThemeStore store(root);
    DefaultThemeDraft draft;
    QString error;
    QVERIFY2(store.load(&draft, &error), qPrintable(error));
    draft.lightColors.insert(u"Palette.Highlight"_s, QColor(u"#637284"));
    auto transaction = store.prepare(draft, draft.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    DefaultThemeStore::failNextForTesting(DefaultThemeStore::Fault::Cleanup);
    QVERIFY2(transaction->commit(&error), qPrintable(error));
    transaction.reset();
    QVERIFY(QFileInfo::exists(root + u".backup"_s));
    QVERIFY(QFileInfo::exists(root + u".journal"_s));
    DefaultThemeDraft recovered;
    QVERIFY2(store.load(&recovered, &error), qPrintable(error));
    QVERIFY(recovered == draft);
    QVERIFY(!QFileInfo::exists(root + u".backup"_s));
    QVERIFY(!QFileInfo::exists(root + u".journal"_s));
    // Reject malformed journals, preserving all recovery evidence and current data.
    QVERIFY(writeFile(root + u".journal"_s, "installing:1/../../elsewhere"));
    QVERIFY(!store.load(&recovered, &error));
    QVERIFY(QFileInfo::exists(root + u"/config.json"_s));
    QVERIFY(QFileInfo::exists(root + u".journal"_s));
}

void ThemeChecks::defaultThemePublication()
{
    using namespace Remote;
    auto *manager = UIThemeManager::instance();
    manager->setTheme(false, {}, false);
    DefaultThemeDraft baseline;
    QString error;
    QVERIFY2(manager->loadDefaultThemeDraft(&baseline, &error), qPrintable(error));
    auto draft = baseline;
    draft.darkColors.insert(u"Palette.Highlight"_s, QColor(u"#466688"));
    draft.darkIcons.insert(u"torrent-start"_s, {icon, "svg"});
    QSignalSpy changed(manager, &UIThemeManager::themeChanged);
    auto transaction = manager->prepareDefaultTheme(draft, baseline.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    QCOMPARE(changed.size(), 0);
    DefaultThemeStore::failNextForTesting(DefaultThemeStore::Fault::InstallRename);
    QVERIFY(!manager->commitDefaultTheme(*transaction, &error));
    QCOMPARE(changed.size(), 0);
    QVERIFY(manager->defaultThemeSnapshot() == baseline.baselineSnapshot);
    transaction.reset();
    transaction = manager->prepareDefaultTheme(draft, baseline.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    QVERIFY2(manager->commitDefaultTheme(*transaction, &error), qPrintable(error));
    QCOMPARE(changed.size(), 1);
    QCOMPARE(manager->defaultThemeColor(u"Palette.Highlight"_s, ThemeColorMode::Dark), QColor(u"#466688"));
    QVERIFY(!manager->commitDefaultTheme(*transaction, &error));
    QCOMPARE(changed.size(), 1);
    transaction.reset();
    Remote::setColorScheme(ColorScheme::Dark);
    const auto previousIcon = manager->icon(u"torrent-start"_s).pixmap(16, 16).toImage();
    const QString root = manager->defaultThemeDirectory();
    QFile configFile(root + u"/config.json"_s);
    QVERIFY(configFile.open(QIODevice::ReadOnly));
    const QByteArray previousConfig = configFile.readAll();
    configFile.close();
    QVERIFY(writeFile(root + u"/config.json"_s, "invalid JSON"));
    DefaultThemeDraft untouched = draft;
    QVERIFY(!manager->loadDefaultThemeDraft(&untouched, &error));
    QVERIFY(untouched == draft);
    // Initialization must keep the old caches after an unsuccessful load.
    manager->initialize(nullptr);
    QCOMPARE(manager->defaultThemeColor(u"Palette.Highlight"_s, ThemeColorMode::Dark), QColor(u"#466688"));
    QCOMPARE(manager->icon(u"torrent-start"_s).pixmap(16, 16).toImage(), previousIcon);
    QVERIFY(writeFile(root + u"/config.json"_s, previousConfig));
    QVERIFY2(manager->loadDefaultThemeDraft(&draft, &error), qPrintable(error));
    baseline.baselineSnapshot = draft.baselineSnapshot;
    transaction = manager->prepareDefaultTheme(baseline, draft.baselineSnapshot, &error);
    QVERIFY2(transaction, qPrintable(error));
    QVERIFY2(manager->commitDefaultTheme(*transaction, &error), qPrintable(error));
}

void ThemeChecks::draftOnlyEditor()
{
    using namespace Remote;
    auto *manager = UIThemeManager::instance();
    DefaultThemeDraft baseline;
    QString error;
    QVERIFY2(manager->loadDefaultThemeDraft(&baseline, &error), qPrintable(error));
    auto draft = baseline;
    draft.lightColors.insert(u"Palette.Highlight"_s, QColor(u"#2679ab"));
    const QString source = m_temporary.filePath(u"draft-icon.svg"_s);
    QVERIFY(writeFile(source, icon));
    DefaultThemeIcon frozen;
    QVERIFY2(DefaultThemeStore::readIcon(source, &frozen, &error), qPrintable(error));
    draft.lightIcons.insert(u"torrent-start"_s, frozen);
    QVERIFY(QFile::remove(source));
    auto same = draft;
    same.baselineSnapshot.fingerprint = "different metadata";
    QVERIFY(same == draft);
    QSignalSpy changed(manager, &UIThemeManager::themeChanged);
    UIThemeDialog accepted(draft);
    accepted.accept();
    QCOMPARE(accepted.result(), int(QDialog::Accepted));
    QVERIFY(accepted.draft() == draft);
    // The accepted draft is copied, not a reference to cells or external file paths.
    const DefaultThemeDraft result = accepted.draft();
    UIThemeDialog reopened(result);
    reopened.accept();
    QVERIFY(reopened.draft() == draft);
    UIThemeDialog canceled(result);
    const auto buttons = canceled.findChildren<QPushButton *>();
    for (auto *button : buttons)
    {
        if (button->accessibleName().startsWith(u"Palette.Highlight ("))
        {
            QVERIFY(!button->actions().isEmpty());
            button->actions().first()->trigger();
        }
    }
    canceled.reject();
    QVERIFY(canceled.draft() == draft);
    QCOMPARE(changed.size(), 0);
    DefaultThemeDraft disk;
    QVERIFY2(manager->loadDefaultThemeDraft(&disk, &error), qPrintable(error));
    QVERIFY(disk.baselineSnapshot == baseline.baselineSnapshot);
    QSettings settings(m_temporary.filePath(u"draft-only.ini"_s), QSettings::IniFormat);
    settings.setValue(u"GUI/UIThemeDialog/Size"_s, QSize(800, 600));
    const auto keys = settings.allKeys();
    {
        UIThemeDialog legacy(&settings);
        legacy.resize(900, 700);
        legacy.accept();
    }
    QCOMPARE(settings.allKeys(), keys);
    QCOMPARE(settings.value(u"GUI/UIThemeDialog/Size"_s).toSize(), QSize(800, 600));
    QCOMPARE(changed.size(), 0);
}

QTEST_MAIN(ThemeChecks)
#include "theme_checks.moc"
