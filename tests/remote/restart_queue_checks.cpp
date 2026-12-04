// SPDX-License-Identifier: GPL-3.0-or-later


#include <QAction>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>
#define main qbitraMainUnderTest
#include "remote/main.cpp"
#undef main
#include "remote/addtorrentdialog.h"
#include "remote/optionsdialog.h"
class RestartQueueChecks : public QObject
{
    Q_OBJECT
private slots:
    void queuedSourcesSurviveTwoRestarts()
    {
        QTemporaryDir dir;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        const QString startup = u"magnet:?xt=urn:btih:"_s + QString(40, u'a');
        const QString queued = u"magnet:?xt=urn:btih:"_s + QString(40, u'b');
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, u"qbitra"_s, u"RemoteGUI"_s);
        settings.setValue(u"GUI/Language"_s, u"en"_s);
        for (int pass = 0; pass < 2; ++pass)
        {
            bool triggered = false;
            bool restart = false;
            QTimer::singleShot(50, qApp, [&]
            {
                for (auto *widget : QApplication::topLevelWidgets())
                {
                    if (auto *window = qobject_cast<Remote::MainWindow *>(widget))
                    {
                        if (pass == 0) window->openExternalTorrent(queued);
                        triggered = true;
                        emit window->restartRequested();
                        return;
                    }
                }
                qApp->quit();
            });
            QCOMPARE(runApplication(*qApp, pass == 0 ? QStringList {startup} : QStringList {}, restart), 0);
            QVERIFY(triggered && restart);
            settings.sync();
            QCOMPARE(settings.value(u"Restart/PendingSources"_s).toStringList(), (QStringList {startup, queued}));
        }
    }
    void activeAddDialogDefersLanguageRestart()
    {
        Remote::Connection connection;
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"settings.ini"_s), QSettings::IniFormat);
        Remote::MainWindow window(&connection, nullptr, &settings);
        auto *draft = new Remote::AddTorrentDialog(&connection, Remote::AddTorrentDialog::Mode::URLs, &window);
        draft->setURLs({u"magnet:?xt=urn:btih:"_s + QString(40, u'c')});
        draft->show();
        window.findChild<QAction *>(u"actionOptions"_s)->trigger();
        auto *options = window.findChild<Remote::OptionsDialog *>();
        QVERIFY(options);
        QSignalSpy restart(&window, &Remote::MainWindow::restartRequested);
        QTimer timer;
        int prompts = 0;
        connect(&timer, &QTimer::timeout, &window, [&]
        {
            if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            {
                ++prompts;
                if (message->standardButtons().testFlag(QMessageBox::Yes)) message->button(QMessageBox::Yes)->click();
                else message->accept();
            }
        });
        timer.start(10);
        emit options->interfaceLanguageChanged();
        QTRY_COMPARE(prompts, 2);
        QVERIFY(restart.isEmpty());
        QVERIFY(draft->isVisible());
    }
    void capabilityExplanationIsAvailableWithoutConnection()
    {
        Remote::Connection connection;
        Remote::MainWindow window(&connection);
        bool inspected = false;
        QTimer::singleShot(50, &window, [&]
        {
            const auto closeModal = qScopeGuard([]
            {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                    dialog->reject();
            });
            auto *dialog = window.findChild<QDialog *>(u"serverCapabilitiesDialog"_s);
            QVERIFY(dialog);
            auto *table = dialog->findChild<QTreeWidget *>(u"serverCapabilitiesTable"_s);
            QVERIFY(table && table->topLevelItemCount() >= 14);
            for (int row = 0; row < table->topLevelItemCount(); ++row)
            {
                const auto *item = table->topLevelItem(row);
                QCOMPARE(item->text(1), item->data(0, Qt::UserRole).isValid() ? u"Not connected"_s : u"Client limitation"_s);
            }
            const QString capture = qEnvironmentVariable("QBITRA_FIX_CAPTURE_DIR");
            if (!capture.isEmpty()) dialog->grab().save(capture + u"/capabilities.png");
            inspected = true;
        });
        auto *action = window.findChild<QAction *>(u"actionServerCapabilities"_s);
        QVERIFY(action && action->isEnabled());
        action->trigger();
        QVERIFY(inspected);
    }
};
QTEST_MAIN(RestartQueueChecks)
#include "restart_queue_checks.moc"
