// SPDX-License-Identifier: GPL-3.0-or-later

#include <QHostAddress>
#include <QNetworkProxy>
#include <QTemporaryDir>
#include <QTest>

#include <QDialog>
#include <QJsonArray>
#include <QFileDialog>
#include <QItemSelectionModel>
#include <QMenu>
#include <QAction>
#include <QPushButton>
#include <QScopeGuard>
#include "remote/contentwidget.h"
#include "remote/contentmodel.h"
#include "remote/mainwindow.h"
#include <QTreeWidget>

#include "downloadfixture.h"

using Remote::Connection;
using Remote::Operation;
using namespace Qt::Literals::StringLiterals;
using namespace RemoteTests::DownloadFixture;

class DownloadQueueChecks : public QObject
{
    Q_OBJECT
private slots:
    void capabilitiesFollowConnectedServerVersion()
    {
        for (const QByteArray api : {QByteArray("2.8.3"), QByteArray("2.16.2")})
        {
            Mock mock;
            mock.apiVersion = api;
            QVERIFY(mock.listen(QHostAddress::LocalHost));
            Connection connection;
            connection.connectToServer(mock.options());
            QTRY_COMPARE(connection.state(), Connection::State::Connected);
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
                QVERIFY(table);
                const QString expected = api == "2.16.2" ? u"Available"_s : u"Unavailable"_s;
                bool matched = table->topLevelItem(0)->text(1) == expected && table->topLevelItem(1)->text(1) == expected;
                inspected = matched;
            });
            window.findChild<QAction *>(u"actionServerCapabilities"_s)->trigger();
            QVERIFY(inspected);
        }
    }
    void batchDownloadPausesResumesAndAvoidsNameCollisions()
    {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        Mock mock;
        const QByteArray payload = makePayload(256 * 1024);
        mock.contentLength = payload.size();
        mock.initial = payload.first(64 * 1024);
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(mock.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::ContentWidget content;
        content.bindConnection(&connection);
        content.setTorrentID(torrentID);
        QVERIFY(content.applySnapshot(QJsonArray {
            QJsonObject {{u"index"_s, 0}, {u"name"_s, u"first/same.bin"_s}, {u"size"_s, payload.size()}, {u"progress"_s, 1.0}, {u"priority"_s, 1}},
            QJsonObject {{u"index"_s, 1}, {u"name"_s, u"second/same.bin"_s}, {u"size"_s, payload.size()}, {u"progress"_s, 1.0}, {u"priority"_s, 1}}}));
        content.show();
        content.selectAll();
        QTemporaryDir folder;
        bool menuHandled = false;
        bool folderChosen = false;
        QTimer picker;
        connect(&picker, &QTimer::timeout, &content, [&]
        {
            if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()))
            {
                dialog->selectFile(folder.path());
                folderChosen = true;
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
                return;
            }
            if (menuHandled) return;
            for (auto *menu : content.findChildren<QMenu *>())
            {
                if (!menu->isVisible()) continue;
                const auto closeMenu = qScopeGuard([menu] { menu->close(); });
                auto *action = menu->findChild<QAction *>(u"remoteDownloadFileAction"_s);
                QVERIFY(action && action->isEnabled());
                menuHandled = true;
                QTimer::singleShot(30, &content, [&]
                {
                    const auto closeModal = qScopeGuard([]
                    {
                        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                            dialog->reject();
                    });
                    auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                    QVERIFY(dialog);
                    dialog->selectFile(folder.path());
                    folderChosen = true;
                    QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
                });
                action->trigger();
                return;
            }
        });
        picker.start(10);
        emit content.customContextMenuRequested(QPoint(10, 10));
        picker.stop();
        QVERIFY(menuHandled && folderChosen);
        QTRY_VERIFY(content.hasFileDownloads() && mock.initialSent);
        auto *resume = content.findChild<QPushButton *>(u"resumeFileDownload"_s);
        QVERIFY(resume);
        QSignalSpy finished(&connection, &Connection::fileDownloadFinished);
        resume->click();
        QCOMPARE(resume->text(), u"Resume"_s);
        const QString capture = qEnvironmentVariable("QBITRA_FIX_CAPTURE_DIR");
        if (!capture.isEmpty()) content.findChild<QDialog *>(u"remoteFileDownloadProgress"_s)->grab().save(capture + u"/downloads-paused.png");
        QTRY_VERIFY(mock.stream.isNull());
        QVERIFY(!QFileInfo::exists(folder.filePath(u"same.bin"_s)));
        mock.initial = payload;
        resume->click();
        QTRY_COMPARE(finished.size(), 2);
        QVERIFY(!content.hasFileDownloads());
        QCOMPARE(readFile(folder.filePath(u"same.bin"_s)), payload);
        QCOMPARE(readFile(folder.filePath(u"same (2).bin"_s)), payload);
        QCOMPARE(fileCount(folder.path()), 2);
        QCOMPARE(mock.resourceRequests.size(), 3);
    }
};
QTEST_MAIN(DownloadQueueChecks)
#include "download_queue_checks.moc"
