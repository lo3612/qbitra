// SPDX-License-Identifier: GPL-3.0-or-later

#include "remote/credentialstore.h"
#include "remote/connectionbar.h"
#include "remote/serverprofiles.h"
#define main qbitraEntryPoint
#include "remote/main.cpp"
#undef main

#include <QAction>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QMenu>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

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
}

class DesktopChecks final : public QObject
{
    Q_OBJECT

private slots:
    void sharedConnectionSettingsRules()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath(u"ui.ini"_s), QSettings::IniFormat);
        const QStringList defaults {u"Name"_s, u"Status"_s, u"Address"_s, u"Version"_s, u"Updated"_s};
        QCOMPARE(Remote::connectionBarFieldOrder(nullptr), defaults);
        settings.setValue(u"GUI/ConnectionBar/Order"_s,
            QStringList {u"Version"_s, u"Name"_s, u"Version"_s, u"Unknown"_s});
        QCOMPARE(Remote::connectionBarFieldOrder(&settings),
            QStringList({u"Version"_s, u"Name"_s, u"Status"_s, u"Address"_s, u"Updated"_s}));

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
