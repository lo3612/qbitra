// SPDX-License-Identifier: GPL-3.0-or-later

#include <QProcess>
#include "remote/appearance.h"
#include "remote/localization.h"
#include "remote/mainwindow.h"
#include "remote/optionsdialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTest>
#include <QTimer>

using namespace Qt::Literals::StringLiterals;

void check(const bool passed, const char *message)
{
    if (!passed)
        qFatal("%s", message);
}

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    application.setQuitOnLastWindowClosed(false);
    const QString config = qEnvironmentVariable("QBITRA_RESTART_TEST_CONFIG");
    check(!config.isEmpty(), "Test configuration path is missing");
    QSettings settings(config, QSettings::IniFormat);
    const auto langKey = u"GUI/Language"_s;
    Remote::Localization localization(application);
    if (application.arguments().size() == 1)
    {
        check(settings.value(langKey).toString() == u"zh_CN", "Child did not read the saved language");
        check(settings.contains(u"GUI/Geometry"_s), "Child did not read saved window state");
        check(localization.install(Remote::Localization::languageFromKey(settings.value(langKey).toString())),
            "Child could not install the saved language");
        check(QCoreApplication::translate("Remote::MainWindow", "Restart Qbitra") == u"重启 Qbitra",
            "Restart title was not translated");
        check(QCoreApplication::translate("Remote::MainWindow", "Restart now") == u"立即重启",
            "Restart now was not translated");
        check(QCoreApplication::translate("Remote::MainWindow", "Restart later") == u"稍后重启",
            "Restart later was not translated");
        QFile marker(config + u".child"_s);
        check(marker.open(QIODevice::WriteOnly), "Could not open child marker");
        marker.write("Child started in Simplified Chinese and loaded saved window state.\n");
        return 0;
    }

    settings.setValue(langKey, u"en"_s);
    settings.sync();
    check(localization.install(Remote::Localization::Language::English), "Could not install English");
    Remote::initializeAppearance(&settings);
    Remote::Connection connection;
    Remote::MainWindow window(&connection, nullptr, &settings);
    bool restartRequested = false;
    QObject::connect(&window, &Remote::MainWindow::restartRequested, &application, [&]
    {
        restartRequested = true;
        application.quit();
    });
    window.show();

    const auto openOptions = [&]
    {
        window.findChild<QAction *>(u"actionOptions"_s)->trigger();
        auto *options = window.findChild<Remote::OptionsDialog *>(u"remoteOptionsDialog"_s);
        check(options && options->isVisible(), "Could not open Options");
        return options;
    };
    const auto selectLanguage = [](Remote::OptionsDialog *options, const QString &code)
    {
        auto *combo = options->findChild<QComboBox *>(u"comboLanguage"_s);
        combo->setCurrentIndex(combo->findData(code));
    };
    const auto click = [](Remote::OptionsDialog *options, QDialogButtonBox::StandardButton button)
    {
        auto *push = options->findChild<QDialogButtonBox *>(u"buttonBox"_s)->button(button);
        check(push && push->isEnabled(), "Options button was disabled");
        push->click();
    };

    QTimer::singleShot(10000, &application, [] { qFatal("Restart did not exit the original event loop"); });
    QTimer::singleShot(0, &application, [&]
    {
        auto *options = openOptions();
        selectLanguage(options, u"zh_CN"_s);
        click(options, QDialogButtonBox::Cancel);
        QTest::qWait(20);
        check(!QApplication::activeModalWidget(), "Cancel showed a restart prompt");
        check(settings.value(langKey).toString() == u"en", "Cancel saved the language");
        qInfo("PASS: cancelling Options leaves the original language saved and shows no prompt");

        options = openOptions();
        auto *checkBox = options->findChild<QCheckBox *>(u"checkAltRowColors"_s);
        checkBox->toggle();
        click(options, QDialogButtonBox::Apply);
        QTest::qWait(20);
        check(!QApplication::activeModalWidget(), "Unrelated change showed a restart prompt");
        qInfo("PASS: saving an unrelated setting shows no restart prompt");

        bool later = false;
        selectLanguage(options, u"zh_CN"_s);
        click(options, QDialogButtonBox::Apply);
        QTimer::singleShot(60, &application, [&]
        {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            check(prompt && prompt->windowTitle() == u"Restart Qbitra", "Apply did not show the restart prompt");
            check(prompt->defaultButton() == prompt->button(QMessageBox::No), "Restart later is not the default");
            check(settings.value(langKey).toString() == u"zh_CN", "Apply prompted before saving");
            QTest::keyClick(prompt, Qt::Key_Escape);
            later = true;
        });
        QTest::qWait(120);
        check(later && options->isVisible() && !QApplication::activeModalWidget(), "Restart later did not keep Options open");
        check(localization.effectiveLanguage() == Remote::Localization::Language::English, "Restart later changed the running language");
        qInfo("PASS: Apply saves the new language and Escape defers restart while Options stays open");

        selectLanguage(options, u"system"_s);
        click(options, QDialogButtonBox::Apply);
        QTimer::singleShot(60, &application, []
        {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            check(prompt, "A second distinct language setting did not show the restart prompt");
            prompt->button(QMessageBox::No)->click();
        });
        QTest::qWait(120);

        selectLanguage(options, u"zh_CN"_s);
        const QPointer<Remote::OptionsDialog> closingOptions(options);
        click(options, QDialogButtonBox::Ok);
        QTimer::singleShot(60, &application, [&]
        {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            check(prompt, "OK did not show the restart prompt");
            check(!closingOptions || !closingOptions->isVisible(), "OK left Options visible");
            check(prompt->button(QMessageBox::Yes)->text() == u"Restart now", "Restart now button is missing");
            prompt->button(QMessageBox::Yes)->click();
        });
        QTest::qWait(120);
    });
    const int status = application.exec();
    check(restartRequested, "The main window did not request a restart");
    check(QProcess::startDetached(application.applicationFilePath(), {}), "Could not start the test child");
    qInfo("PASS: Restart now exits the original event loop");
    return status;
}
