// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include <memory>
#include <utility>

#include <QApplication>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QMessageBox>
#include <QMetaType>
#include <QProcess>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QTextStream>
#include <QTimer>

#include "remote/aboutdialog.h"
#include "remote/appearance.h"
#include "remote/branding.h"
#include "remote/connectionmanagerdialog.h"
#include "remote/localization.h"
#include "remote/mainwindow.h"
#include "remote/torrentactivation.h"
#include "remote/uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QIcon trayIcon(const bool monochrome)
    {
        constexpr QSize size {64, 64};
        const QIcon branded = Remote::applicationIcon();
        QIcon icon = Remote::themedIcon(u"qbittorrent-tray"_s);
        QImage image = icon.pixmap(size).toImage();
        // The shared default resource still shows the upstream logo.
        static const QImage upstream = QIcon(u":/icons/qbittorrent-tray.svg"_s).pixmap(size).toImage();
        if (image.isNull() || (image == upstream))
        {
            icon = branded;
            image = icon.pixmap(size).toImage();
        }
        if (!monochrome)
            return icon;

        image.convertTo(QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y)
        {
            auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x)
            {
                const int gray = qGray(pixels[x]);
                pixels[x] = qRgba(gray, gray, gray, qAlpha(pixels[x]));
            }
        }
        return QPixmap::fromImage(image);
    }

    struct TorrentStatus
    {
        static TorrentStatus fromTorrent(const QJsonObject &torrent)
        {
            const QString state = torrent.value(u"state"_s).toString();
            const double progress = torrent.value(u"progress"_s).toDouble(-1);
            const qint64 remaining = torrent.value(u"amount_left"_s).toInteger(-1);
            return {torrent.value(u"completion_on"_s).toInteger(-1),
                (remaining > 0) || ((progress >= 0) && (progress < 1)),
                (progress >= 1) && (remaining <= 0),
                (state == u"error") || (state == u"missingFiles")};
        }

        qint64 completedOn;
        bool incomplete;
        bool complete;
        bool error;
    };

    struct TorrentNotices
    {
        QStringList completed;
        QStringList errors;

        void show(QSystemTrayIcon &tray) const
        {
            if (completed.isEmpty() && errors.isEmpty())
                return;
            QString title = QCoreApplication::translate("DesktopNotifications", "Download completed");
            QStringList lines;
            if (completed.size() == 1)
                lines.append(QCoreApplication::translate("DesktopNotifications", "'%1' has finished downloading.")
                    .arg(completed.first()));
            else if (!completed.isEmpty())
                lines.append(QCoreApplication::translate("DesktopNotifications", "%1 torrents finished downloading.")
                    .arg(completed.size()));
            if (!errors.isEmpty())
            {
                title = completed.isEmpty()
                    ? QCoreApplication::translate("DesktopNotifications", "Torrent I/O error")
                    : QCoreApplication::translate("DesktopNotifications", "Torrent updates");
                lines.append((errors.size() == 1)
                    ? QCoreApplication::translate("DesktopNotifications", "'%1' reported an I/O error or missing files.")
                        .arg(errors.first())
                    : QCoreApplication::translate("DesktopNotifications", "%1 torrents reported I/O errors or missing files.")
                        .arg(errors.size()));
            }
            tray.showMessage(title, lines.join(u'\n'), errors.isEmpty() ? QSystemTrayIcon::Information : QSystemTrayIcon::Warning);
        }
    };

    class TorrentNotificationTracker
    {
    public:
        void reset()
        {
            m_hasBaseline = false;
            m_statuses.clear();
        }

        void setInitialSnapshot(const QHash<QString, QJsonObject> &torrents)
        {
            if (m_hasBaseline)
                return;
            m_statuses.reserve(torrents.size());
            for (auto it = torrents.cbegin(); it != torrents.cend(); ++it)
                m_statuses.insert(it.key(), Observation(TorrentStatus::fromTorrent(it.value())));
            m_hasBaseline = true;
        }

        TorrentNotices update(const QHash<QString, QJsonObject> &torrents,
            const QStringList &updated, const QStringList &removed)
        {
            TorrentNotices notices;
            if (!m_hasBaseline)
                return notices;
            for (const QString &id : removed)
                m_statuses.remove(id);
            for (const QString &id : updated)
            {
                const auto torrent = torrents.constFind(id);
                if (torrent == torrents.cend())
                    continue;
                const TorrentStatus current = TorrentStatus::fromTorrent(torrent.value());
                const auto previous = m_statuses.find(id);
                if (previous == m_statuses.end())
                {
                    m_statuses.insert(id, Observation(current));
                    if (current.error)
                        notices.errors.append(torrent->value(u"name"_s).toString(id));
                    continue;
                }
                const QString name = torrent->value(u"name"_s).toString(id);
                // Completion fields can arrive separately. A recheck alone does not advance the timestamp.
                previous->sawIncomplete |= current.incomplete;
                if (previous->sawIncomplete && current.complete && (current.completedOn > 0)
                    && (current.completedOn != previous->knownCompletion))
                {
                    notices.completed.append(name);
                    previous->knownCompletion = current.completedOn;
                    previous->sawIncomplete = false;
                }
                if (current.error && !previous->inError)
                    notices.errors.append(name);
                previous->inError = current.error;
            }
            return notices;
        }

    private:
        struct Observation
        {
            explicit Observation(const TorrentStatus status)
                : knownCompletion {status.completedOn}
                , sawIncomplete {status.incomplete}
                , inError {status.error}
            {
            }

            qint64 knownCompletion;
            bool sawIncomplete;
            bool inError;
        };

        QHash<QString, Observation> m_statuses;
        bool m_hasBaseline = false;
    };
}

static int runApplication(QApplication &application, QStringList pendingSources, bool &restartRequested);

int main(int argc, char *argv[])
{
    // QSettings parses saved splitter sizes before the details widget is constructed.
    qRegisterMetaType<QList<int>>();
    QApplication application(argc, argv);
    application.setApplicationName(u"Qbitra"_s);
    application.setWindowIcon(Remote::applicationIcon());
    const QStringList arguments = application.arguments();
    if ((arguments.size() == 2) && (arguments.at(1) == u"--version"))
    {
        QTextStream(stdout) << "Qbitra " << Remote::AboutDialog::clientVersion() << Qt::endl;
        return 0;
    }
    const bool verifyLicenses = (arguments.size() == 3) && (arguments.at(1) == u"--verify-license-bundle");
    if (verifyLicenses)
    {
        if (!Remote::AboutDialog::verifyLegalDocuments(arguments.at(2)))
        {
            QTextStream(stderr) << "The deployed license bundle differs from the documents embedded in Qbitra."
                << Qt::endl;
            return 1;
        }
        return 0;
    }

    QStringList pendingSources;
    for (qsizetype i = 1; i < arguments.size(); ++i)
    {
        const QString source = Remote::TorrentActivation::normalizeSource(arguments.at(i));
        if (source.isEmpty())
        {
            QTextStream(stderr) << "Usage: Qbitra [TORRENT_FILE_OR_MAGNET ...] | Qbitra --version | Qbitra --verify-license-bundle DIRECTORY"
                << Qt::endl;
            return 2;
        }
        pendingSources.append(source);
    }

    bool restartRequested = false;
    const int result = runApplication(application, std::move(pendingSources), restartRequested);
    // The window and its instance lock have been destroyed before launching the replacement.
    if (restartRequested && !QProcess::startDetached(application.applicationFilePath(), {}))
    {
        QMessageBox::warning(nullptr, QCoreApplication::translate("Remote::MainWindow", "Restart Qbitra"),
            QCoreApplication::translate("Remote::MainWindow", "Could not restart Qbitra. Please restart it manually."));
        return 1;
    }
    return result;
}

static int runApplication(QApplication &application, QStringList pendingSources, bool &restartRequested)
{
    auto settings = std::make_unique<QSettings>(QSettings::IniFormat, QSettings::UserScope, u"qbitra"_s, u"RemoteGUI"_s);
    QTimer activationDrain;
    activationDrain.setSingleShot(true);
    bool activationRequested = false;
    const auto scheduleActivation = [&]
    {
        if ((activationRequested || !pendingSources.isEmpty()) && !activationDrain.isActive())
            activationDrain.start(0);
    };
    Remote::TorrentActivation activation(settings->fileName(), [&](QStringList sources)
    {
        activationRequested = true;
        pendingSources.append(sources);
        scheduleActivation();
    });
    using ForwardResult = Remote::TorrentActivation::ForwardResult;
    const auto result = activation.routeStartupSources(pendingSources);
    if (result == ForwardResult::Accepted)
        return 0;
    if (result != ForwardResult::Primary)
    {
        QTextStream(stderr) << "Could not activate or start Qbitra." << Qt::endl;
        return 1;
    }
    // Only the primary instance consumes requests saved by a language restart.
    pendingSources.append(settings->value(u"Restart/PendingSources"_s).toStringList());
    pendingSources.removeDuplicates();
    settings->remove(u"Restart/PendingSources"_s);
    settings->sync();
    application.installEventFilter(&activation);

    Remote::Connection connection;
    Remote::Localization localization(application);
    if (!localization.installSavedLanguage(settings->value(u"GUI/Language"_s, u"system"_s).toString()))
        QTextStream(stderr) << "Cannot load the selected language. Using English." << Qt::endl;
    Remote::setNumberDateInterfaceLanguage(localization.effectiveLanguageKey());
    Remote::setNumberDateFormatMode(settings->value(u"GUI/NumberDateFormat"_s, u"system"_s).toString());
    Remote::initializeAppearance(settings.get());
    Remote::MainWindow window(&connection, nullptr, settings.get());
    QObject::connect(&window, &Remote::MainWindow::restartRequested, &application, [&]
    {
        restartRequested = true;
        application.quit();
    });

    bool hasEnteredMainWindow = false;
    // The first window must be independent of the main window kept hidden until login.
    Remote::ConnectionManagerDialog connectionManager(&connection, settings.get());
    auto *trayMenu = window.createTrayMenu();
    TorrentNotificationTracker notifications;
    QSystemTrayIcon tray(Remote::applicationIcon());
    const auto showMainWindow = [&]
    {
        if (window.isMinimized())
            window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
        window.show();
        window.raise();
        window.activateWindow();
    };
    const auto updateTray = [&]
    {
        const bool locked = window.isUILocked();
        tray.setIcon(trayIcon(settings->value(u"GUI/TrayIconStyle"_s).toInt() == 1));
        tray.setVisible((hasEnteredMainWindow || locked)
            && (locked ? QSystemTrayIcon::isSystemTrayAvailable() : window.trayEnabled()));
    };
    const auto showConnectionManager = [&]
    {
        // The connection dialog can be the application's only visible window.
        const bool quitOnLastWindowClosed = application.quitOnLastWindowClosed();
        application.setQuitOnLastWindowClosed(false);
        const int result = connectionManager.exec();
        application.setQuitOnLastWindowClosed(quitOnLastWindowClosed);
        if (result == QDialog::Accepted)
        {
            const bool first = !hasEnteredMainWindow;
            hasEnteredMainWindow = true;
            updateTray();
            if (!window.isUILocked())
            {
                const int startup = (first && pendingSources.isEmpty()) ? settings->value(u"GUI/StartupWindow"_s, 0).toInt() : 0;
                if (startup == 2 && tray.isVisible())
                    return;
                if (startup == 1)
                {
                    window.showMinimized();
                    return;
                }
                showMainWindow();
                scheduleActivation();
            }
        }
        else if (!hasEnteredMainWindow)
        {
            application.quit();
        }
        else
        {
            scheduleActivation();
        }
    };
    QObject::connect(&window, &Remote::MainWindow::connectionRequested, &application, showConnectionManager);
    QObject::connect(&window, &Remote::MainWindow::connectionProfileRequested, &application, [&](const QString &id)
    {
        if (hasEnteredMainWindow)
        {
            connectionManager.startInlineProfile(id, &window);
            scheduleActivation();
            return;
        }
        connectionManager.selectProfile(id);
        showConnectionManager();
    });
    const auto restoreWindow = [&]
    {
        if (!window.unlockUI())
            return;
        updateTray();
        if (!hasEnteredMainWindow)
            showConnectionManager();
        else
            showMainWindow();
        scheduleActivation();
    };
    QObject::connect(&activationDrain, &QTimer::timeout, &window, [&]
    {
        const bool bringToFront = std::exchange(activationRequested, false);
        if (auto *modal = QApplication::activeModalWidget())
        {
            if (bringToFront)
            {
                modal->raise();
                modal->activateWindow();
            }
            if (!pendingSources.isEmpty() && !window.isUILocked() && !connectionManager.isVisible())
                activationDrain.start(200);
            return;
        }
        if (bringToFront)
            restoreWindow();
        if (!hasEnteredMainWindow || window.isUILocked() || connectionManager.isVisible()
            || !connection.runtimeState().initialSyncCompleted || pendingSources.isEmpty())
            return;

        showMainWindow();
        // Showing the window can run handlers that switch sessions. Check
        // the current session again before removing each source from the queue.
        while (!pendingSources.isEmpty() && !window.isUILocked() && !QApplication::activeModalWidget()
            && connection.runtimeState().initialSyncCompleted)
        {
            window.openExternalTorrent(pendingSources.takeFirst());
        }
        scheduleActivation();
    });
    const auto toggleWindow = [&]
    {
        // The unlock dialog owns the foreground while the main window is locked.
        if (QApplication::activeModalWidget())
            return;
        if (window.isVisible() && !window.isMinimized())
            window.hide();
        else
            restoreWindow();
    };
    QObject::connect(&window, &Remote::MainWindow::trayVisibilityRequested, &window, toggleWindow);
    QObject::connect(&window, &Remote::MainWindow::trayExitRequested, &application, [&]
    {
        if (!QApplication::activeModalWidget() && window.unlockUI())
            application.quit();
    });
    tray.setContextMenu(trayMenu);
    tray.setToolTip(window.windowTitle());
    QObject::connect(&window, &QWidget::windowTitleChanged, &tray, &QSystemTrayIcon::setToolTip);
    QObject::connect(&window, &Remote::MainWindow::traySettingsChanged, &tray, updateTray);
    QObject::connect(Remote::UIThemeManager::instance(), &Remote::UIThemeManager::themeChanged, &tray, updateTray);
    QObject::connect(&tray, &QSystemTrayIcon::activated, &window, [&](const QSystemTrayIcon::ActivationReason reason)
    {
        if (reason == QSystemTrayIcon::Trigger)
            toggleWindow();
    });

    QObject::connect(&connection, &Remote::Connection::stateChanged, &tray, [&](const Remote::Connection::State state)
    {
        if (state != Remote::Connection::State::Connected)
            notifications.reset();
    });
    QObject::connect(&connection, &Remote::Connection::sessionReset, &tray, [&] { notifications.reset(); });
    QObject::connect(&connection, &Remote::Connection::synchronized, &tray, [&]
    {
        if (!connection.currentNotification())
            return;
        notifications.setInitialSnapshot(connection.store()->torrents());
        scheduleActivation();
    });
    QObject::connect(connection.store(), &Remote::SyncStore::changed, &tray,
        [&](const QStringList &updated, const QStringList &removed)
    {
        const auto notices = notifications.update(connection.store()->torrents(), updated, removed);
        if (tray.isVisible() && !window.isUILocked() && QSystemTrayIcon::supportsMessages())
            notices.show(tray);
    });

    QTimer::singleShot(0, &application, [&]
    {
        if (connectionManager.isVisible() || hasEnteredMainWindow)
            return;
        if (window.isUILocked())
        {
            if (QSystemTrayIcon::isSystemTrayAvailable())
            {
                updateTray();
                return;
            }
            if (!window.unlockUI())
            {
                application.quit();
                return;
            }
        }
        showConnectionManager();
    });
    for (;;)
    {
        const int exitCode = application.exec();
        if (!restartRequested)
            return exitCode;
        QStringList savedSources = pendingSources + window.pendingTorrentSources();
        savedSources.removeDuplicates();
        settings->setValue(u"Restart/PendingSources"_s, savedSources);
        settings->sync();
        if (settings->status() == QSettings::NoError)
            return exitCode;
        restartRequested = false;
        QMessageBox::warning(&window, QCoreApplication::translate("Remote::MainWindow", "Restart Qbitra"),
            QCoreApplication::translate("Remote::MainWindow", "Cannot save pending torrent requests. Restart was canceled."));
    }
}
