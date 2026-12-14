// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStringView>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>
#include <QTreeView>
#include <QUuid>
#include <QWidget>
#include <QXmlStreamReader>

#include "remote/appearance.h"
#include "remote/connection.h"
#include "remote/localization.h"
#include "remote/optionsdialog.h"
#include "remote/uitememanager.h"
#include "remote/uithemedialog.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QStringList widgetNames(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        QXmlStreamReader reader(&file);
        QStringList names;
        while (!reader.atEnd())
        {
            if (reader.readNext() != QXmlStreamReader::StartElement)
                continue;
            const QString tag = reader.name().toString();
            // Only Designer objects own a "name"; properties and attributes do not.
            if ((tag != u"widget") && (tag != u"layout") && (tag != u"spacer") && (tag != u"action")
                && (tag != u"actiongroup"))
            {
                continue;
            }
            const QString name = reader.attributes().value(u"name"_s).toString();
            if (!name.isEmpty())
                names.append(name);
        }
        if (reader.hasError())
            return {};
        return names;
    }

    QComboBox *combo(Remote::OptionsDialog &dialog, const QString &name)
    {
        return dialog.findChild<QComboBox *>(name);
    }

    void verifyInterfaceLayout(Remote::OptionsDialog &dialog, const QString &screenshot)
    {
        auto *dateLabel = dialog.findChild<QLabel *>(u"labelNumberDateFormat"_s);
        QVERIFY(dateLabel);
        // Find the scroll area that actually hosts the Interface page rather than
        // whichever scroll area happens to be first in the form.
        QScrollArea *scroll = nullptr;
        for (QWidget *widget = dateLabel->parentWidget(); widget; widget = widget->parentWidget())
        {
            if (auto *candidate = qobject_cast<QScrollArea *>(widget))
            {
                scroll = candidate;
                break;
            }
        }
        QVERIFY(scroll && scroll->widget());
        QWidget *content = scroll->widget();
        QVERIFY2(scroll->verticalScrollBar()->maximum() > 0, "The Interface page does not scroll");
        const auto verifyLabel = [](const QLabel *label)
        {
            QVERIFY(label->isVisible());
            QVERIFY2(label->height() >= label->heightForWidth(label->width()) - 2,
                qPrintable(u"Label is clipped: %1"_s.arg(label->text())));
        };
        const auto verifyRow = [content, &verifyLabel](QLabel *label, QComboBox *field)
        {
            verifyLabel(label);
            QVERIFY(field->isVisible());
            const QRect labelRect(label->mapTo(content, QPoint()), label->size());
            const QRect fieldRect(field->mapTo(content, QPoint()), field->size());
            QVERIFY2(labelRect.right() < fieldRect.left(), qPrintable(label->text()));
            QVERIFY(fieldRect.right() <= content->width() + 1);
        };
        verifyRow(dialog.findChild<QLabel *>(u"labelLanguage"_s), combo(dialog, u"comboLanguage"_s));
        verifyRow(dateLabel, combo(dialog, u"comboNumberDateFormat"_s));
        verifyRow(dialog.findChild<QLabel *>(u"labelStyle"_s), combo(dialog, u"comboStyle"_s));
        verifyRow(dialog.findChild<QLabel *>(u"labelColorScheme"_s), combo(dialog, u"comboColorScheme"_s));
        verifyLabel(dialog.findChild<QLabel *>(u"labelRestartRequired"_s));

        auto *customize = dialog.findChild<QPushButton *>(u"buttonCustomizeUITheme"_s);
        QVERIFY(customize && customize->isVisible());
        QVERIFY(customize->width() >= customize->sizeHint().width());
        QVERIFY(customize->mapTo(content, QPoint()).x() + customize->width() <= content->width() + 1);

        const QString layoutDirectory = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
        if (!layoutDirectory.isEmpty() && !screenshot.isEmpty())
            QVERIFY(dialog.grab().save(QDir(layoutDirectory).filePath(screenshot)));
    }

    QComboBox *displayCombo(const QWidget &dialog, const QString &choice)
    {
        for (auto *field : dialog.findChildren<QComboBox *>())
            if (field->findText(choice) >= 0) return field;
        return nullptr;
    }

    QCheckBox *displayCheck(const QWidget &dialog, const QString &text)
    {
        for (auto *check : dialog.findChildren<QCheckBox *>())
            if (check->text() == text) return check;
        return nullptr;
    }

    QPushButton *displayButton(const QWidget &dialog, const QString &text)
    {
        for (auto *button : dialog.findChildren<QPushButton *>())
            if (button->text() == text) return button;
        return nullptr;
    }

    QString layoutScaleSuffix()
    {
        const QString scale = qEnvironmentVariable("QT_SCALE_FACTOR", u"1"_s).replace(u'.', u'_');
        const int fontDelta = qEnvironmentVariableIntValue("QBITRA_LAYOUT_FONT_DELTA");
        return fontDelta > 0 ? scale + u"-font%1"_s.arg(fontDelta) : scale;
    }
}

class OptionsInterfaceChecks final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void designerObjectNamesAreUnique();
    void numberDateFormatControlIsUnique();
    void tabOrderFollowsVisualOrder();
    void tabOrderSkipsDisabledColorScheme();
    void pendingLanguageDoesNotChangeFormat();
    void unavailablePackDoesNotChangeFormat();
    void externalLongTextLayout();
    void chineseLayout();
    void themeVariantsLayout();
    void categoriesAreGroupedAndComplete();
    void allCategoriesRender_data();
    void allCategoriesRender();
    void keyboardScrollsToFocusedControl();
    void themeEditorCancelDoesNotWriteFiles();
    void connectionDisplayDiscardsLegacyPreferences();
    void connectionDisplayCommitCancelAndReset();
    void connectionDisplaySaveFailurePreservesDraft();

private:
    Remote::UIThemeDialog *openThemeEditor(Remote::OptionsDialog &options);

    QTemporaryDir m_temporary;
};

void OptionsInterfaceChecks::initTestCase()
{
    QVERIFY(m_temporary.isValid());
    QStandardPaths::setTestModeEnabled(true);
    QApplication::setApplicationName(u"QbitraOptionsInterfaceChecks-"_s
        + QUuid::createUuid().toString(QUuid::WithoutBraces));
    Remote::initializeAppearance();
    if (const int fontDelta = qEnvironmentVariableIntValue("QBITRA_LAYOUT_FONT_DELTA"); fontDelta > 0)
    {
        QFont font = QApplication::font();
        font.setPointSize(font.pointSize() + fontDelta);
        QApplication::setFont(font);
    }
    // CTest runs the process through execute_process, whose STARTUPINFO can make
    // Windows hide the first top-level ShowWindow call. Consume that first show
    // with a throwaway window so the dialogs under test are really exposed.
    QWidget warmup;
    warmup.show();
    QTest::qWait(20);
    warmup.hide();
}

void OptionsInterfaceChecks::init()
{
    Remote::setStyleChoice(Remote::StyleChoice::Fusion);
    Remote::setNumberDateFormatMode(u"system");
    Remote::setNumberDateInterfaceLanguage(u"en"_s);
    Remote::UIThemeManager::instance()->setTheme(false, {}, false);
}

void OptionsInterfaceChecks::designerObjectNamesAreUnique()
{
    const QStringList names = widgetNames(QStringLiteral(QBITRA_OPTIONS_UI_PATH));
    QVERIFY2(!names.isEmpty(), "Could not read optionsdialog.ui");
    QHash<QString, int> counts;
    for (const QString &name : names)
        ++counts[name];
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        QVERIFY2(it.value() == 1, qPrintable(u"Duplicate Designer object name: %1"_s.arg(it.key())));

    QCOMPARE(counts.value(u"layoutNumberDateFormat"_s), 1);
    QCOMPARE(counts.value(u"labelNumberDateFormat"_s), 1);
    QCOMPARE(counts.value(u"comboNumberDateFormat"_s), 1);
    QCOMPARE(counts.value(u"spacerNumberDateFormat"_s), 1);
}

void OptionsInterfaceChecks::numberDateFormatControlIsUnique()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    QCOMPARE(dialog.findChildren<QComboBox *>(u"comboNumberDateFormat"_s).size(), 1);
    QCOMPARE(dialog.findChildren<QLabel *>(u"labelNumberDateFormat"_s).size(), 1);
    auto *format = combo(dialog, u"comboNumberDateFormat"_s);
    QVERIFY(format);
    QCOMPARE(format->count(), 2);
    QCOMPARE(format->itemData(0).toString(), u"system"_s);
    QCOMPARE(format->itemData(1).toString(), u"interface"_s);
    QCOMPARE(format->currentData().toString(), u"system"_s);
}

void OptionsInterfaceChecks::tabOrderFollowsVisualOrder()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    auto *language = combo(dialog, u"comboLanguage"_s);
    auto *format = combo(dialog, u"comboNumberDateFormat"_s);
    auto *style = combo(dialog, u"comboStyle"_s);
    auto *scheme = combo(dialog, u"comboColorScheme"_s);
    QVERIFY(language && format && style && scheme);

    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(QTest::qWaitForWindowActive(&dialog));
    language->setFocus(Qt::OtherFocusReason);
    QTRY_COMPARE(QApplication::focusWidget(), language);
    QTest::keyClick(language, Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), format);
    QTest::keyClick(format, Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), style);
    QTest::keyClick(style, Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE(QApplication::focusWidget(), format);
    QTest::keyClick(format, Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE(QApplication::focusWidget(), language);
}

void OptionsInterfaceChecks::tabOrderSkipsDisabledColorScheme()
{
    Remote::setStyleChoice(Remote::StyleChoice::System);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    auto *format = combo(dialog, u"comboNumberDateFormat"_s);
    auto *style = combo(dialog, u"comboStyle"_s);
    auto *scheme = combo(dialog, u"comboColorScheme"_s);
    auto *next = dialog.findChild<QWidget *>(u"checkUseCustomTheme"_s);
    QVERIFY(format && style && scheme && next);
    QVERIFY(!scheme->isEnabled());

    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(QTest::qWaitForWindowActive(&dialog));
    format->setFocus(Qt::OtherFocusReason);
    QTRY_COMPARE(QApplication::focusWidget(), format);
    QTest::keyClick(format, Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), style);
    QTest::keyClick(style, Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), next);
    QTest::keyClick(next, Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE(QApplication::focusWidget(), style);
}

Remote::UIThemeDialog *OptionsInterfaceChecks::openThemeEditor(Remote::OptionsDialog &options)
{
    auto *button = options.findChild<QPushButton *>(u"buttonCustomizeUITheme"_s);
    if (!button || !button->isEnabled())
        return nullptr;
    button->click();
    return options.findChild<Remote::UIThemeDialog *>();
}

void OptionsInterfaceChecks::pendingLanguageDoesNotChangeFormat()
{
    Remote::Localization localization(*qApp);
    QVERIFY(localization.installSavedLanguage(u"en"_s));
    QCOMPARE(Remote::Localization::currentLanguageKey(), u"en"_s);
    Remote::setNumberDateFormatMode(u"interface"_s);
    Remote::setNumberDateInterfaceLanguage(Remote::Localization::currentLanguageKey());

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    settings.setValue(u"GUI/Language"_s, u"zh_CN"_s);
    settings.setValue(u"GUI/NumberDateFormat"_s, u"interface"_s);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    QCOMPARE(combo(dialog, u"comboLanguage"_s)->currentData().toString(), u"zh_CN"_s);
    // The saved language waits for a restart; formatting must keep following
    // the catalog installed right now.
    QCOMPARE(Remote::numberDateLocale().name(), u"en_US"_s);
    combo(dialog, u"comboStyle"_s)->setCurrentIndex(
        combo(dialog, u"comboStyle"_s)->findData(u"system"_s));
    auto *buttons = dialog.findChild<QDialogButtonBox *>(u"buttonBox"_s);
    QVERIFY(buttons);
    QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
    buttons->button(QDialogButtonBox::Apply)->click();
    QCOMPARE(settings.value(u"GUI/Language"_s).toString(), u"zh_CN"_s);
    QCOMPARE(Remote::numberDateLocale().name(), u"en_US"_s);

    // After a real restart the newly installed catalog becomes the source.
    QVERIFY(localization.installSavedLanguage(u"zh_CN"_s));
    Remote::setNumberDateInterfaceLanguage(Remote::Localization::currentLanguageKey());
    QCOMPARE(Remote::numberDateLocale().name(), u"zh_CN"_s);
}

void OptionsInterfaceChecks::unavailablePackDoesNotChangeFormat()
{
    Remote::Localization localization(*qApp);
    QVERIFY(localization.installSavedLanguage(u"en"_s));
    Remote::setNumberDateFormatMode(u"interface"_s);
    Remote::setNumberDateInterfaceLanguage(Remote::Localization::currentLanguageKey());

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    settings.setValue(u"GUI/Language"_s, u"de_DE"_s);
    settings.setValue(u"GUI/NumberDateFormat"_s, u"interface"_s);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    QCOMPARE(combo(dialog, u"comboLanguage"_s)->currentData().toString(), u"de_DE"_s);
    auto *check = dialog.findChild<QCheckBox *>(u"checkAltRowColors"_s);
    QVERIFY(check);
    check->toggle();
    auto *buttons = dialog.findChild<QDialogButtonBox *>(u"buttonBox"_s);
    QVERIFY(buttons);
    QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
    buttons->button(QDialogButtonBox::Apply)->click();
    // The unavailable selection stays saved, but it cannot leak into formatting.
    QCOMPARE(settings.value(u"GUI/Language"_s).toString(), u"de_DE"_s);
    QCOMPARE(Remote::numberDateLocale().name(), u"en_US"_s);
}

void OptionsInterfaceChecks::externalLongTextLayout()
{
    QTranslator translator;
    QVERIFY(translator.load(QStringLiteral(QBITRA_OPTIONS_LONG_TEXT_QM)));
    QVERIFY(QCoreApplication::installTranslator(&translator));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    auto *dateLabel = dialog.findChild<QLabel *>(u"labelNumberDateFormat"_s);
    QVERIFY(dateLabel);
    QVERIFY2(dateLabel->text().startsWith(u"Fformat"_s), qPrintable(dateLabel->text()));

    dialog.resize(900, 640);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    verifyInterfaceLayout(dialog, u"options-long-%1.png"_s.arg(layoutScaleSuffix()));
    dialog.reject();
    QCoreApplication::removeTranslator(&translator);
}

void OptionsInterfaceChecks::chineseLayout()
{
    Remote::Localization localization(*qApp);
    QVERIFY(localization.installSavedLanguage(u"zh_CN"_s));
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    auto *dateLabel = dialog.findChild<QLabel *>(u"labelNumberDateFormat"_s);
    QVERIFY(dateLabel);
    auto *languageLabel = dialog.findChild<QLabel *>(u"labelLanguage"_s);
    QVERIFY(languageLabel);
    QVERIFY2(languageLabel->text().startsWith(u"语言"_s), qPrintable(languageLabel->text()));
    dialog.resize(900, 640);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    verifyInterfaceLayout(dialog, u"options-zh-%1.png"_s.arg(layoutScaleSuffix()));
    dialog.reject();
}

void OptionsInterfaceChecks::themeVariantsLayout()
{
    for (const auto style : {Remote::StyleChoice::System, Remote::StyleChoice::Fusion})
    {
        for (const auto scheme : {Remote::ColorScheme::Light, Remote::ColorScheme::Dark})
        {
            Remote::setStyleChoice(style);
            Remote::setColorScheme(scheme);
            QTemporaryDir directory;
            QVERIFY(directory.isValid());
            QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
            Remote::Connection connection;
            Remote::OptionsDialog dialog(&connection, nullptr, &settings);
            dialog.resize(900, 640);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            const QString styleName = (style == Remote::StyleChoice::System) ? u"system"_s : u"fusion"_s;
            const QString schemeName = (scheme == Remote::ColorScheme::Dark) ? u"dark"_s : u"light"_s;
            verifyInterfaceLayout(dialog, u"options-%1-%2-%3.png"_s
                .arg(styleName, schemeName, layoutScaleSuffix()));
            dialog.reject();
        }
    }
    Remote::setStyleChoice(Remote::StyleChoice::Fusion);
    Remote::setColorScheme(Remote::ColorScheme::Light);
}

void OptionsInterfaceChecks::categoriesAreGroupedAndComplete()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    dialog.resize(1000, 780);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    auto *navigation = dialog.findChild<QListWidget *>(u"tabSelection"_s);
    auto *stack = dialog.findChild<QStackedWidget *>(u"tabOption"_s);
    QVERIFY(navigation && stack);
    QCOMPARE(stack->count(), 10);
    QCOMPARE(navigation->count(), stack->count() + 2);
    const auto *initialItem = navigation->currentItem();
    QVERIFY(initialItem);
    QVERIFY(initialItem->data(Qt::UserRole).isValid());
    QCOMPARE(initialItem->data(Qt::UserRole).toInt(), 0);
    QCOMPARE(navigation->currentRow(), 1);
    QCOMPARE(stack->currentWidget()->objectName(), u"tabAppearancePage"_s);

    // Two non-selectable section captions: "This client" and "Connected server".
    for (const int row : {0, 3})
    {
        auto *caption = navigation->item(row);
        QVERIFY(caption);
        QCOMPARE(caption->flags() & Qt::ItemIsSelectable, Qt::NoItemFlags);
        QVERIFY(!caption->data(Qt::UserRole).isValid());
        QVERIFY(!caption->text().isEmpty());
    }

    const QStringList expectedPages {
        u"tabAppearancePage"_s, u"tabBehaviorPage"_s, u"tabDownloadsPage"_s,
        u"tabAutomationPage"_s, u"tabConnectionPage"_s, u"tabSpeedPage"_s,
        u"tabBitTorrentPage"_s, u"tabRSSPage"_s, u"tabWebUIPage"_s,
        u"tabAdvancedPage"_s};
    int page = 0;
    for (int row = 0; row < navigation->count(); ++row)
    {
        auto *item = navigation->item(row);
        const QVariant pageIndex = item->data(Qt::UserRole);
        if (!pageIndex.isValid())
            continue;
        QVERIFY(pageIndex.toInt() >= 0 && pageIndex.toInt() < stack->count());
        QWidget *widget = stack->widget(pageIndex.toInt());
        QCOMPARE(widget->objectName(), expectedPages.at(page));
        navigation->setCurrentRow(row);
        QTRY_COMPARE(stack->currentIndex(), pageIndex.toInt());
        QVERIFY(widget->isVisible());
        auto *notice = widget->findChild<QLabel *>(u"settingsAvailabilityNotice_"_s + widget->objectName());
        QVERIFY2(notice && notice->isVisible(), qPrintable(widget->objectName()));
        if (widget->objectName() == u"tabAdvancedPage"_s)
        {
            QVERIFY(widget->findChild<QWidget *>(u"remoteAdvancedPreferences"_s));
        }
        else
        {
            auto *scroll = widget->findChild<QScrollArea *>();
            QVERIFY2(scroll && scroll->widget(), qPrintable(widget->objectName()));
            QVERIFY2(scroll->verticalScrollBar()->maximum() >= 0, qPrintable(widget->objectName()));
        }
        ++page;
    }
    QCOMPARE(page, expectedPages.size());
    dialog.reject();
}

void OptionsInterfaceChecks::allCategoriesRender_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<bool>("dark");
    QTest::newRow("en-light") << u"en"_s << false;
    QTest::newRow("en-dark") << u"en"_s << true;
    QTest::newRow("zh-light") << u"zh_CN"_s << false;
    QTest::newRow("zh-dark") << u"zh_CN"_s << true;
}

void OptionsInterfaceChecks::allCategoriesRender()
{
    QFETCH(QString, language);
    QFETCH(bool, dark);
    Remote::Localization localization(*qApp);
    QVERIFY(localization.installSavedLanguage(language));
    Remote::setColorScheme(dark ? Remote::ColorScheme::Dark : Remote::ColorScheme::Light);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    dialog.resize(1000, 780);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    auto *navigation = dialog.findChild<QListWidget *>(u"tabSelection"_s);
    auto *stack = dialog.findChild<QStackedWidget *>(u"tabOption"_s);
    QVERIFY(navigation && stack);
    if ((qEnvironmentVariable("QT_SCALE_FACTOR", u"1"_s) == u"1")
        && (qEnvironmentVariableIntValue("QBITRA_LAYOUT_FONT_DELTA") == 0))
    {
        for (int row = 0; row < navigation->count(); ++row)
        {
            const QRect rect = navigation->visualItemRect(navigation->item(row));
            // Icon-mode rows deliberately request the full available width.
            QVERIFY2((rect.top() >= 0) && (rect.bottom() < navigation->viewport()->height()),
                qPrintable(navigation->item(row)->text()));
        }
    }
    const QString layoutDirectory = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
    for (int row = 0; row < navigation->count(); ++row)
    {
        auto *item = navigation->item(row);
        const QVariant pageIndex = item->data(Qt::UserRole);
        if (!pageIndex.isValid())
            continue;
        navigation->setCurrentRow(row);
        QTRY_VERIFY(stack->currentWidget()->isVisible());
        QCOMPARE(stack->currentIndex(), pageIndex.toInt());
        QWidget *page = stack->currentWidget();
        auto *notice = page->findChild<QLabel *>(u"settingsAvailabilityNotice_"_s + page->objectName());
        QVERIFY(notice && notice->isVisible());
        QVERIFY2(notice->height() >= notice->heightForWidth(notice->width()) - 2,
            qPrintable(page->objectName()));
        if (auto *scroll = page->findChild<QScrollArea *>())
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        if (page->objectName() == u"tabAutomationPage"_s)
        {
            auto *folders = page->findChild<QTreeView *>(u"scanFoldersView"_s);
            QVERIFY(folders);
            const auto *header = folders->header();
            for (int column = 0; column < header->count(); ++column)
                QVERIFY(header->sectionSize(column) >= header->sectionSizeHint(column));
        }
        if (!layoutDirectory.isEmpty())
        {
            const QString name = u"%1-%2-%3-%4"_s.arg(page->objectName(), language,
                dark ? u"dark"_s : u"light"_s, layoutScaleSuffix());
            QVERIFY(dialog.grab().save(QDir(layoutDirectory).filePath(u"options-page-%1.png"_s.arg(name))));
        }
    }
    dialog.reject();
    Remote::setColorScheme(Remote::ColorScheme::Light);
}

void OptionsInterfaceChecks::keyboardScrollsToFocusedControl()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    dialog.resize(760, 420);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(QTest::qWaitForWindowActive(&dialog));

    auto *dateLabel = dialog.findChild<QLabel *>(u"labelNumberDateFormat"_s);
    QVERIFY(dateLabel);
    QScrollArea *scroll = nullptr;
    for (QWidget *widget = dateLabel->parentWidget(); widget; widget = widget->parentWidget())
    {
        if (auto *candidate = qobject_cast<QScrollArea *>(widget))
        {
            scroll = candidate;
            break;
        }
    }
    QVERIFY(scroll);
    auto *customize = dialog.findChild<QPushButton *>(u"buttonCustomizeUITheme"_s);
    auto *language = combo(dialog, u"comboLanguage"_s);
    QVERIFY(customize && language);
    language->setFocus(Qt::OtherFocusReason);
    QTRY_COMPARE(QApplication::focusWidget(), language);
    for (int step = 0; (step < 25) && (QApplication::focusWidget() != customize); ++step)
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), customize);
    const QRect focused(customize->mapTo(scroll->viewport(), QPoint()), customize->size());
    QVERIFY2(scroll->viewport()->rect().contains(focused),
        qPrintable(u"Focused control is outside the viewport: %1x%2 inside %3x%4"_s
            .arg(focused.width()).arg(focused.height())
            .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())));
    dialog.reject();
}

void OptionsInterfaceChecks::themeEditorCancelDoesNotWriteFiles()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    dialog.show();
    QTest::qWait(50);
    auto *editor = openThemeEditor(dialog);
    QVERIFY(editor);
    QPointer<Remote::UIThemeDialog> guard(editor);
    editor->reject();
    QVERIFY(!editor->isVisible());
    QTest::qWait(20);
    QVERIFY(!guard);
    dialog.reject();

    const QDir themeDirectory(Remote::UIThemeManager::instance()->defaultThemeDirectory());
    QVERIFY(!themeDirectory.exists()
        || themeDirectory.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty());
    QVERIFY(!settings.contains(u"GUI/UseCustomUITheme"_s));
}

void OptionsInterfaceChecks::connectionDisplayDiscardsLegacyPreferences()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    for (const QString &key : {u"Name"_s, u"Status"_s, u"Address"_s, u"Version"_s,
        u"Updated"_s, u"Compact"_s, u"DetailedTitle"_s})
        settings.setValue(u"GUI/ConnectionBar/"_s + key, true);
    settings.setValue(u"GUI/ConnectionBar/Visibility"_s, 2);
    settings.setValue(u"GUI/ConnectionBar/AddressFormat"_s, 1);
    settings.setValue(u"GUI/ConnectionBar/Order"_s, QStringList {u"Version"_s, u"Address"_s});
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    dialog.show();
    QComboBox *visibility = nullptr;
    QComboBox *format = nullptr;
    for (auto *field : dialog.findChildren<QComboBox *>())
    {
        if (field->findText(u"Always visible"_s) >= 0) visibility = field;
        if (field->findText(u"Host and port"_s) >= 0) format = field;
    }
    QVERIFY(visibility && format);
    QCOMPARE(visibility->currentText(), u"Always visible"_s);
    QCOMPARE(visibility->itemText(1), u"Only when connection or data is not ready"_s);
    QCOMPARE(format->currentText(), u"Host and port"_s);
    for (const QString &text : {u"Show address in the summary"_s,
        u"Show last synchronization in the summary"_s, u"Show connection details in the window title"_s})
    {
        QCheckBox *check = nullptr;
        for (auto *candidate : dialog.findChildren<QCheckBox *>())
            if (candidate->text() == text) check = candidate;
        QVERIFY2(check, qPrintable(text));
        QVERIFY(!check->isChecked());
    }
    for (auto *list : dialog.findChildren<QListWidget *>())
        for (int row = 0; row < list->count(); ++row)
            QVERIFY(list->item(row)->text() != u"Server versions");
    for (auto *check : dialog.findChildren<QCheckBox *>())
        QVERIFY(check->text() != u"Compact spacing");
}

void OptionsInterfaceChecks::connectionDisplayCommitCancelAndReset()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings settings(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
    Remote::Connection connection;
    const auto openForm = [&connection, &settings]
    {
        auto *dialog = new Remote::OptionsDialog(&connection, nullptr, &settings);
        dialog->show();
        return dialog;
    };
    {
        QScopedPointer<Remote::OptionsDialog> dialog(openForm());
        QVERIFY(QTest::qWaitForWindowExposed(dialog.data()));
        auto *visibility = displayCombo(*dialog, u"Always visible"_s);
        auto *format = displayCombo(*dialog, u"Host and port"_s);
        auto *address = displayCheck(*dialog, u"Show address in the summary"_s);
        auto *updated = displayCheck(*dialog, u"Show last synchronization in the summary"_s);
        auto *details = displayCheck(*dialog, u"Show connection details in the window title"_s);
        QVERIFY(visibility && format && address && updated && details);
        QCOMPARE(visibility->currentText(), u"Always visible"_s);
        QCOMPARE(format->currentText(), u"Host and port"_s);
        QVERIFY(!address->isChecked() && !updated->isChecked() && !details->isChecked());

        const auto choose = [](QComboBox *field, const QString &text)
        {
            field->setCurrentIndex(field->findText(text));
        };
        choose(visibility, u"Only when connection or data is not ready"_s);
        choose(format, u"Full URL"_s);
        address->setChecked(true);
        updated->setChecked(true);
        details->setChecked(true);
        auto *reset = displayButton(*dialog, u"Restore connection bar defaults"_s);
        QVERIFY(reset);
        reset->click();
        // Restoring defaults only resets the form; it does not write anything.
        QCOMPARE(visibility->currentText(), u"Always visible"_s);
        QCOMPARE(format->currentText(), u"Host and port"_s);
        QVERIFY(!address->isChecked() && !updated->isChecked() && !details->isChecked());
        QVERIFY(!settings.contains(u"GUI/ConnectionSummary/Visibility"_s));

        choose(visibility, u"Hidden"_s);
        choose(format, u"Full URL"_s);
        address->setChecked(true);
        updated->setChecked(true);
        details->setChecked(true);
        dialog->reject();
        // Cancelling does not commit anything that was not applied.
        QVERIFY(!settings.contains(u"GUI/ConnectionSummary/Visibility"_s));
        QVERIFY(!settings.contains(u"GUI/ConnectionSummary/ShowAddress"_s));
        QVERIFY(!settings.contains(u"GUI/ConnectionSummary/ShowLastSynchronization"_s));
        QVERIFY(!settings.contains(u"GUI/ConnectionSummary/AddressFormat"_s));
        QVERIFY(!settings.contains(u"GUI/ConnectionSummary/DetailedTitle"_s));
    }
    {
        QScopedPointer<Remote::OptionsDialog> dialog(openForm());
        QVERIFY(QTest::qWaitForWindowExposed(dialog.data()));
        auto *visibility = displayCombo(*dialog, u"Always visible"_s);
        auto *format = displayCombo(*dialog, u"Host and port"_s);
        auto *address = displayCheck(*dialog, u"Show address in the summary"_s);
        auto *updated = displayCheck(*dialog, u"Show last synchronization in the summary"_s);
        auto *details = displayCheck(*dialog, u"Show connection details in the window title"_s);
        QVERIFY(visibility && format && address && updated && details);
        visibility->setCurrentIndex(visibility->findText(u"Only when connection or data is not ready"_s));
        format->setCurrentIndex(format->findText(u"Full URL"_s));
        address->setChecked(true);
        updated->setChecked(true);
        details->setChecked(true);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
        buttons->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 1);
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/AddressFormat"_s).toInt(), 1);
        QVERIFY(settings.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
        QVERIFY(settings.value(u"GUI/ConnectionSummary/ShowLastSynchronization"_s).toBool());
        QVERIFY(settings.value(u"GUI/ConnectionSummary/DetailedTitle"_s).toBool());
        dialog->reject();
    }
    {
        // A new reader and connection represent a restart; only display preferences survive.
        QSettings reopened(directory.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection restarted;
        QScopedPointer<Remote::OptionsDialog> dialog(new Remote::OptionsDialog(&restarted, nullptr, &reopened));
        dialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(dialog.data()));
        auto *visibility = displayCombo(*dialog, u"Always visible"_s);
        auto *format = displayCombo(*dialog, u"Host and port"_s);
        auto *address = displayCheck(*dialog, u"Show address in the summary"_s);
        auto *updated = displayCheck(*dialog, u"Show last synchronization in the summary"_s);
        auto *details = displayCheck(*dialog, u"Show connection details in the window title"_s);
        QVERIFY(visibility && format && address && updated && details);
        QCOMPARE(visibility->currentText(), u"Only when connection or data is not ready"_s);
        QCOMPARE(format->currentText(), u"Full URL"_s);
        QVERIFY(address->isChecked() && updated->isChecked() && details->isChecked());
        auto *reset = displayButton(*dialog, u"Restore connection bar defaults"_s);
        QVERIFY(reset);
        reset->click();
        QCOMPARE(visibility->currentText(), u"Always visible"_s);
        QVERIFY(!address->isChecked());
        QCOMPARE(reopened.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 1);
        dialog->reject();
        QVERIFY(reopened.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
    }
}

void OptionsInterfaceChecks::connectionDisplaySaveFailurePreservesDraft()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    // A directory at the settings path makes every write fail.
    const QString path = directory.filePath(u"client.ini"_s);
    QVERIFY(QDir().mkpath(path));
    QSettings settings(path, QSettings::IniFormat);
    Remote::Connection connection;
    Remote::OptionsDialog dialog(&connection, nullptr, &settings);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto *visibility = displayCombo(dialog, u"Always visible"_s);
    auto *address = displayCheck(dialog, u"Show address in the summary"_s);
    QVERIFY(visibility && address);
    visibility->setCurrentIndex(visibility->findText(u"Hidden"_s));
    address->setChecked(true);
    auto *buttons = dialog.findChild<QDialogButtonBox *>();
    QVERIFY(buttons);
    buttons->button(QDialogButtonBox::Apply)->click();
    QLabel *failure = nullptr;
    for (auto *label : dialog.findChildren<QLabel *>())
        if (label->isVisible() && label->text().startsWith(u"Client settings could not be saved"))
            failure = label;
    QVERIFY2(failure, "The save failure must be reported in the dialog");
    // The unapplied draft is preserved and no default value is claimed.
    QCOMPARE(visibility->currentText(), u"Hidden"_s);
    QVERIFY(address->isChecked());
    QVERIFY(dialog.isVisible());
    QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
    // Repairing the same location allows retry without losing the draft.
    QVERIFY(QDir().rmdir(path));
    buttons->button(QDialogButtonBox::Apply)->click();
    QCOMPARE(visibility->currentText(), u"Hidden"_s);
    QVERIFY(address->isChecked());
    QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
    QSettings saved(path, QSettings::IniFormat);
    QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
    QVERIFY(saved.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
    dialog.reject();
}

QTEST_MAIN(OptionsInterfaceChecks)
#include "options_interface_checks.moc"
