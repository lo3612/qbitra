// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>
#include <QAbstractButton>
#include <QAction>
#include <QClipboard>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLockFile>
#include <QSpinBox>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProxyStyle>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QUrl>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "dialogtestnavigation.h"
#include "remote/appearance.h"
#include "remote/connectionbar.h"
#include "remote/connectionmanagerdialog.h"
#include "remote/connectionpanel.h"
#include "remote/localization.h"
#include "remote/mainwindow.h"
#include "remote/optionsdialog.h"
#include "remote/rssrulesdialog.h"
#include "remote/searchwidget.h"
#include "remote/sensitiveinfo.h"
#include "remote/servercapabilitiesdialog.h"
#include "remote/statusbar.h"
#include "remote/speedlimitdialog.h"
#include "remote/torrentcreatordialog.h"
#include "remote/uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QAbstractButton *buttonNamed(const QWidget &window, const QStringView text)
    {
        for (auto *button : window.findChildren<QAbstractButton *>())
            if (button->isVisible() && button->text() == text)
                return button;
        return nullptr;
    }

    // 保留真实菜单与按钮路径，只集中查找和导航，不隐藏各用例的业务断言。
    QMenu *connectionBarMenu(const QWidget &window)
    {
        for (auto *menu : window.findChildren<QMenu *>())
            if (menu->title() == u"Connection bar") return menu;
        return nullptr;
    }

    Remote::OptionsDialog *openConnectionBarSettings(QWidget &window)
    {
        QAction *entry = nullptr;
        for (auto *action : window.findChildren<QAction *>())
            if (action->text() == u"Connection") entry = action;
        if (!entry || !entry->isEnabled()) return nullptr;
        entry->trigger();
        auto *open = buttonNamed(window, u"Connection bar settings...");
        if (!open) return nullptr;
        QTest::mouseClick(open, Qt::LeftButton);
        return window.findChild<Remote::OptionsDialog *>();
    }

    QComboBox *connectionBarVisibilityField(const QWidget &dialog)
    {
        for (auto *combo : dialog.findChildren<QComboBox *>())
            if (combo->isVisible() && combo->findText(u"Always visible"_s) >= 0) return combo;
        return nullptr;
    }

    bool showsMessage(const QWidget &window, const QStringView text)
    {
        for (const auto *label : window.findChildren<QLabel *>())
            if (label->isVisible() && label->text().startsWith(text))
                return true;
        return false;
    }

    // The summary elides a long target name on narrow layouts, so its visible
    // text is not a stable handle. Its accessible name always carries the whole
    // target plus the connection status, which is the documented contract.
    QToolButton *summaryFor(const QWidget &bar, const QStringView nameFragment)
    {
        for (auto *button : bar.findChildren<QToolButton *>())
            if (button->isVisible() && button->accessibleName().contains(nameFragment))
                return button;
        return nullptr;
    }

    // The summary button falls back to "Choose connection" (localized) as its
    // caption when no target is known. At a fractional DPI that caption may be
    // elided, which is allowed for the name; the connection entry itself must
    // still be reachable, so identify it the same way summaryFor() does.
    QToolButton *summaryEntry(const QWidget &bar, const QStringView caption)
    {
        return summaryFor(bar, caption);
    }


    // On the Windows platform plugin the clipboard write is routed through
    // OleSetClipboard, which fails with CLIPBRD_E_CANT_OPEN while another
    // process (clipboard viewers such as ctfmon/TextInputHost) briefly holds
    // the clipboard open; Qt does not retry that path, so a single click may
    // never publish its text and polling only the read side cannot recover.
    // Re-trigger the (pure, idempotent) copy action until the clipboard either
    // settles on the expected text or the budget expires, then let callers
    // assert against the final value.
    bool copySettles(const std::function<void()> &copy,
        const std::function<bool(const QString &)> &expected, const QString &staleText = {},
        const int timeoutMs = 5000)
    {
        QElapsedTimer deadline;
        deadline.start();
        do
        {
            copy();
            QElapsedTimer attempt;
            attempt.start();
            while (attempt.elapsed() < 250)
            {
                const QString text = QApplication::clipboard()->text();
                if ((staleText.isEmpty() || text != staleText) && expected(text))
                    return true;
                QTest::qWait(20);
            }
        }
        while (deadline.elapsed() < timeoutMs);
        return false;
    }

    // Seeding the clipboard from the test is subject to the same transient
    // CLIPBRD_E_CANT_OPEN rejection as the product's copy actions, so retry
    // until the value is actually observed back.
    bool setClipboardText(const QString &text, const int timeoutMs = 5000)
    {
        QElapsedTimer deadline;
        deadline.start();
        do
        {
            QApplication::clipboard()->setText(text);
            QTest::qWait(20);
            if (QApplication::clipboard()->text() == text)
                return true;
        }
        while (deadline.elapsed() < timeoutMs);
        return false;
    }

    // Reproduces the real Windows contention: another process (ctfmon,
    // TextInputHost, clipboard viewers) holds the clipboard open for a short
    // while, so OLE clipboard writes fail with CLIPBRD_E_CANT_OPEN.
    class ClipboardHolder
    {
    public:
        explicit ClipboardHolder(const int holdMs) : m_holdMs(holdMs)
        {
            m_thread = std::thread([this]
            {
#ifdef Q_OS_WIN
                for (int attempt = 0; attempt < 200; ++attempt)
                {
                    if (OpenClipboard(nullptr))
                    {
                        m_opened = true;
                        if (m_holdMs < 0)
                            while (!m_released) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        else
                            std::this_thread::sleep_for(std::chrono::milliseconds(m_holdMs));
                        CloseClipboard();
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
#else
                m_opened = true;
#endif
            });
        }

        ~ClipboardHolder() { join(); }

        bool waitUntilOpened(const int timeoutMs = 5000)
        {
            QElapsedTimer deadline;
            deadline.start();
            while (!m_opened && deadline.elapsed() < timeoutMs)
                QTest::qWait(5);
            return m_opened;
        }

        void join()
        {
            m_released = true;
            if (m_thread.joinable())
                m_thread.join();
        }

    private:
        int m_holdMs;
        std::atomic_bool m_opened {false};
        std::atomic_bool m_released {false};
        std::thread m_thread;
    };

    QLineEdit *textFieldLabeled(const QWidget &window, const QStringView text)
    {
        for (const auto *label : window.findChildren<QLabel *>())
            if (label->text() == text)
                return qobject_cast<QLineEdit *>(label->buddy());
        return nullptr;
    }

    bool chooseMenuAction(const QStringView text, const auto &openMenu)
    {
        bool inspected = false;
        bool chosen = false;
        QTimer inspect;
        QObject::connect(&inspect, &QTimer::timeout, &inspect, [&]
        {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu)
                return;
            inspect.stop();
            for (auto *action : menu->actions())
            {
                if (action->isEnabled() && action->text() == text)
                {
                    chosen = true;
                    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
                    break;
                }
            }
            if (!chosen)
                menu->close();
            inspected = true;
        });
        QTimer::singleShot(2000, &inspect, [&]
        {
            if (!inspected)
                if (auto *menu = QApplication::activePopupWidget()) menu->close();
        });
        inspect.start(10);
        openMenu();
        return QTest::qWaitFor([&] { return inspected; }, 2000) && chosen;
    }

    class SingleClickStyle final : public QProxyStyle
    {
    public:
        int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
            QStyleHintReturn *data) const override
        {
            return hint == SH_ItemView_ActivateItemOnSingleClick ? 1
                : QProxyStyle::styleHint(hint, option, widget, data);
        }
    };
}

class Server : public QTcpServer
{
public:
    const QByteArray first = QByteArray(40, 'a');
    const QByteArray second = QByteArray(40, 'b');
    QByteArray toggled;
    QByteArray toggleAuthorization;
    bool deferPreferences = false;
    bool failVersion = false;
    bool deferSync = false;
    bool failSync = false;
    QByteArray rateState;
    QByteArray incomingStatus = "connected";
    QByteArray versionReply = "v5.3.0";
    QByteArray apiVersionReply = "2.16.2";
    QList<QPointer<QTcpSocket>> pendingSync;
    int syncRequests = 0;
    int requestCount = 0;
    int sessionRequests = 0;

    void finishSynchronization()
    {
        deferSync = false;
        for (const auto &socket : std::exchange(pendingSync, {}))
            if (socket) respond(socket, synchronizationReply());
    }

    QByteArray synchronizationReply() const
    {
        if (failSync)
            return "{invalid";
        return QByteArray(R"({"rid":1,"full_update":true,"torrents":{"%1":{"name":"Enabled","state":"downloading","seq_dl":true},"%2":{"name":"Disabled","state":"downloading","seq_dl":false}},"server_state":{"connection_status":"%3"%4}})")
            .replace("%1", first).replace("%2", second).replace("%3", incomingStatus).replace("%4", rateState);
    }
    QList<QPointer<QTcpSocket>> pendingPreferences;

    bool respondPreferences(const qsizetype index, const QByteArray &reply)
    {
        auto *socket = pendingPreferences.value(index).data();
        if (!socket)
            return false;
        respond(socket, reply);
        return true;
    }

    Server()
    {
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (auto *socket = nextPendingConnection())
            {
                auto data = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, data]
                {
                    *data += socket->readAll();
                    const auto end = data->indexOf("\r\n\r\n");
                    if (end < 0) return;
                    int length = 0;
                    const auto headers = data->first(end).split('\n');
                    for (const auto &header : headers)
                        if (header.toLower().startsWith("content-length:")) length = header.sliced(15).trimmed().toInt();
                    if (data->size() < end + 4 + length) return;
                    ++requestCount;
                    const auto path = headers.first().split(' ').at(1).split('?').first();
                    // Observe session establishment separately from incidental
                    // selected-torrent detail reads in the real main window.
                    if (path.endsWith("/app/version") || path.endsWith("/app/webapiVersion")
                        || path.endsWith("/auth/login") || path.endsWith("/login"))
                        ++sessionRequests;
                    if (failVersion && path.endsWith("/app/version"))
                    {
                        socket->abort();
                        return;
                    }
                    QByteArray reply = "[]";
                    if (path.endsWith("/app/version")) reply = versionReply;
                    if (path.endsWith("/app/webapiVersion")) reply = apiVersionReply;
                    if (path.endsWith("/app/preferences"))
                    {
                        if (deferPreferences)
                        {
                            pendingPreferences.append(socket);
                            return;
                        }
                        reply = R"({"dht":true})";
                    }
                    if (path.endsWith("/sync/maindata"))
                    {
                        ++syncRequests;
                        if (deferSync)
                        {
                            pendingSync.append(socket);
                            return;
                        }
                        reply = synchronizationReply();
                    }
                    if (path.endsWith("/torrents/toggleSequentialDownload"))
                    {
                        toggled = data->sliced(end + 4, length);
                        for (const auto &header : headers)
                            if (header.toLower().startsWith("authorization:"))
                                toggleAuthorization = header.sliced(14).trimmed();
                        reply = {};
                    }
                    if (path.endsWith("/search/status")) reply = R"([{"id":4,"pattern":"existing","category":"all","plugins":["fixture"],"status":"Stopped","total":1}])";
                    if (path.endsWith("/search/plugins")) reply = R"([{"name":"fixture","fullName":"Fixture","enabled":true,"version":"1.0","supportedCategories":[{"id":"all","name":"All"}]}])";
                    if (path.endsWith("/search/results")) reply = R"({"results":[{"fileName":"Result","fileSize":100,"nbSeeders":3,"nbLeechers":1,"fileUrl":"magnet:?xt=urn:btih:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","descrLink":"https://example.invalid/","siteUrl":"https://example.invalid/","pluginName":"fixture"}],"status":"Stopped","total":1})";
                    if (path.endsWith("/rss/rules")) reply = R"({"Rule":{"enabled":true,"mustContain":"demo","affectedFeeds":[]}})";
                    if (path.endsWith("/torrentcreator/status")) reply = R"([{"taskID":"job-1","sourcePath":"/srv/sample","status":"Running","progress":45},{"taskID":"job-2","sourcePath":"/srv/other","status":"Finished"}])";
                    respond(socket, reply);
                });
            }
        });
    }

private:
    static void respond(QTcpSocket *socket, const QByteArray &reply)
    {
        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(reply.size()) + "\r\n\r\n" + reply);
        socket->disconnectFromHost();
    }
};

namespace
{
    // The main window may load selected torrent details right after the first
    // synchronization. Capture a request baseline only once that incidental
    // traffic has settled, so a request-count assertion measures the action
    // under test rather than the timing of an unrelated background fetch.
    int settledRequestCount(const Server &server, const int quietMs = 1200, const int timeoutMs = 10000)
    {
        QElapsedTimer deadline;
        deadline.start();
        int last = server.requestCount;
        QElapsedTimer quiet;
        quiet.start();
        while (deadline.elapsed() < timeoutMs)
        {
            QTest::qWait(20);
            if (server.requestCount != last)
            {
                last = server.requestCount;
                quiet.restart();
            }
            else if (quiet.elapsed() >= quietMs)
                return last;
        }
        // A deadline is not evidence of quiescence. Let the caller fail rather
        // than silently accepting an unsettled baseline.
        return -1;
    }
}

class ParityChecks : public QObject
{
    Q_OBJECT

private slots:
    void connectionSummaryShowsConfigurationState_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << u"en"_s;
        QTest::newRow("chinese") << u"zh_CN"_s;
    }

    void connectionSummaryShowsConfigurationState()
    {
        QFETCH(QString, language);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        const bool chinese = language == u"zh_CN";
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionBar/Name"_s, false);
        settings.setValue(u"GUI/ConnectionBar/Status"_s, false);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, chinese ? u"未配置" : u"Not configured"));
        QVERIFY(summaryEntry(*bar, chinese ? u"选择连接" : u"Choose connection"));

        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Loopback"_s, .host = u"127.0.0.1"_s,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        QTRY_VERIFY(showsMessage(*bar, chinese ? u"未连接" : u"Not connected"));
        QVERIFY(summaryEntry(*bar, chinese ? u"选择连接" : u"Choose connection"));
    }

    void connectionBarMenuCommitsThreeModes_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("always") << 0;
        QTest::newRow("not-ready") << 1;
        QTest::newRow("hidden") << 2;
    }

    void connectionBarMenuCommitsThreeModes()
    {
        QFETCH(int, mode);
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionBar/Visibility"_s, 2);
        settings.sync();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar && bar->isVisible());
        QMenu *view = nullptr;
        QMenu *visibility = nullptr;
        for (auto *menu : window.findChildren<QMenu *>())
        {
            if (menu->title().remove(u'&') == u"View") view = menu;
            if (menu->title() == u"Connection bar") visibility = menu;
        }
        QVERIFY(view && visibility);
        QVERIFY(view->actions().contains(visibility->menuAction()));
        QVERIFY(!visibility->menuAction()->isCheckable());
        const QStringList modes {u"Always visible"_s, u"Only when connection or data is not ready"_s, u"Hidden"_s};
        QCOMPARE(visibility->actions().size(), 3);
        for (int index = 0; index < 3; ++index)
        {
            QCOMPARE(visibility->actions()[index]->text(), modes[index]);
            QVERIFY(visibility->actions()[index]->isCheckable());
            QCOMPARE(visibility->actions()[index]->isChecked(), index == 0);
        }
        QVERIFY(chooseMenuAction(modes[mode], [&] { visibility->popup(window.mapToGlobal(QPoint())); }));
        QSettings saved(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), mode);
        QCOMPARE(saved.value(u"GUI/ConnectionBar/Visibility"_s).toInt(), 2);
        QTRY_COMPARE(bar->isVisible(), mode != 2);
        for (int index = 0; index < 3; ++index)
            QCOMPARE(visibility->actions()[index]->isChecked(), index == mode);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && !panel->isVisible());
        QAction *entry = nullptr;
        for (auto *action : window.findChildren<QAction *>())
            if (action->text() == u"Connection") entry = action;
        QVERIFY(entry && entry->isEnabled());
        const auto openSettings = [&]() -> Remote::OptionsDialog *
        {
            entry->trigger();
            auto *open = buttonNamed(*panel, u"Connection bar settings...");
            if (!open) return nullptr;
            QTest::mouseClick(open, Qt::LeftButton);
            return window.findChild<Remote::OptionsDialog *>();
        };
        const auto visibilityField = [](const QWidget &dialog) -> QComboBox *
        {
            for (auto *field : dialog.findChildren<QComboBox *>())
                if (field->isVisible() && field->findText(u"Always visible"_s) >= 0) return field;
            return nullptr;
        };
        auto *dialog = openSettings();
        QVERIFY(dialog && dialog->isVisible());
        auto *field = visibilityField(*dialog);
        QVERIFY(field);
        QCOMPARE(field->currentText(), modes[mode]);
        const int draftMode = (mode + 1) % 3;
        field->setCurrentIndex(draftMode);
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), mode);
        QCOMPARE(bar->isVisible(), mode != 2);
        dialog->reject();
        QTRY_VERIFY(!window.findChild<Remote::OptionsDialog *>());
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), mode);
        dialog = openSettings();
        QVERIFY(dialog);
        field = visibilityField(*dialog);
        QVERIFY(field);
        QCOMPARE(field->currentText(), modes[mode]);
        field->setCurrentIndex(draftMode);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Apply)->isEnabled());
        buttons->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), draftMode);
        QTRY_COMPARE(bar->isVisible(), draftMode != 2);
        for (int index = 0; index < 3; ++index)
            QCOMPARE(visibility->actions()[index]->isChecked(), index == draftMode);
        dialog->reject();
        QCOMPARE(settings.value(u"GUI/ConnectionBar/Visibility"_s).toInt(), 2);
    }

    void displayFormFollowsUneditedMenuVisibility()
    {
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *menu = connectionBarMenu(window);
        QVERIFY(menu);
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        auto *visibility = connectionBarVisibilityField(*dialog);
        QVERIFY(visibility);
        QCOMPARE(visibility->currentText(), u"Always visible"_s);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
        QCOMPARE(visibility->currentText(), u"Hidden"_s);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && !buttons->button(QDialogButtonBox::Apply)->isEnabled());
        dialog->reject();
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
    }

    void displayFormKeepsDifferentFieldDraftOnApply_data()
    {
        QTest::addColumn<QString>("finish");
        QTest::newRow("apply") << u"apply"_s;
        QTest::newRow("cancel") << u"cancel"_s;
        QTest::newRow("same-final-value") << u"same"_s;
        QTest::newRow("reset-is-draft-only") << u"reset"_s;
    }

    void displayFormKeepsDifferentFieldDraftOnApply()
    {
        QFETCH(QString, finish);
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *menu = connectionBarMenu(window);
        QVERIFY(menu);
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        QCheckBox *address = nullptr;
        for (auto *check : dialog->findChildren<QCheckBox *>())
            if (check->text() == u"Show address in the summary") address = check;
        QVERIFY(address && address->isVisible());
        address->setChecked(true);
        auto *visibility = connectionBarVisibilityField(*dialog);
        QVERIFY(visibility);
        if (finish == u"same") visibility->setCurrentIndex(2);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        QVERIFY(address->isChecked());
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Apply)->isEnabled());
        if (finish == u"reset")
        {
            auto *reset = buttonNamed(*dialog, u"Restore connection bar defaults");
            QVERIFY(reset);
            reset->click();
            QCOMPARE(visibility->currentText(), u"Always visible"_s);
            QVERIFY(!address->isChecked());
            QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
        }
        if (finish == u"cancel" || finish == u"reset")
        {
            dialog->reject();
            QSettings saved(settings.fileName(), QSettings::IniFormat);
            QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
            QVERIFY(!saved.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
            return;
        }
        int prompts = 0;
        QTimer dismissUnexpected;
        connect(&dismissUnexpected, &QTimer::timeout, dialog, [&]
        {
            if (auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            { ++prompts; prompt->reject(); }
        });
        dismissUnexpected.start(10);
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QCOMPARE(prompts, 0);
        QSettings saved(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
        QVERIFY(saved.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        dialog->reject();
    }

    void displayFormResolvesVisibilityConflict_data()
    {
        QTest::addColumn<QString>("choice");
        QTest::addColumn<int>("savedVisibility");
        QTest::newRow("use-draft") << u"Use draft"_s << 1;
        QTest::newRow("keep-saved") << u"Keep saved value"_s << 2;
        QTest::newRow("cancel") << u"Cancel"_s << 2;
    }

    void displayFormResolvesVisibilityConflict()
    {
        QFETCH(QString, choice);
        QFETCH(int, savedVisibility);
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *menu = connectionBarMenu(window);
        QVERIFY(menu);
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        auto *visibility = connectionBarVisibilityField(*dialog);
        QVERIFY(visibility);
        visibility->setCurrentIndex(1);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        QCOMPARE(visibility->currentIndex(), 1);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Apply)->isEnabled());
        int prompts = 0;
        bool reviewedField = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, dialog, [&]
        {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!prompt) return;
            ++prompts;
            reviewedField = prompt->text().contains(u"Visibility")
                && prompt->text().contains(u"Hidden")
                && prompt->text().contains(u"Only when connection or data is not ready");
            auto *button = buttonNamed(*prompt, choice);
            if (button) button->click();
            else prompt->reject();
        });
        answer.start(10);
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QCOMPARE(prompts, 1);
        QVERIFY(reviewedField);
        QSettings saved(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), savedVisibility);
        QCOMPARE(visibility->currentIndex(), choice == u"Cancel" ? 1 : savedVisibility);
        QCOMPARE(buttons->button(QDialogButtonBox::Apply)->isEnabled(), choice == u"Cancel");
        dialog->reject();
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), savedVisibility);
    }

    void displayFormFollowsOtherUneditedFields_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QString>("caption");
        QTest::newRow("address") << u"GUI/ConnectionSummary/ShowAddress"_s << u"Show address in the summary"_s;
        QTest::newRow("synchronization") << u"GUI/ConnectionSummary/ShowLastSynchronization"_s << u"Show last synchronization in the summary"_s;
        QTest::newRow("title") << u"GUI/ConnectionSummary/DetailedTitle"_s << u"Show connection details in the window title"_s;
        QTest::newRow("free-space") << u"GUI/FreeSpace"_s << u"Show free disk space"_s;
        QTest::newRow("external-ip") << u"GUI/ExternalIP"_s << u"Show external IP"_s;
        QTest::newRow("address-format") << u"GUI/ConnectionSummary/AddressFormat"_s << u"Host and port"_s;
    }

    void displayFormFollowsOtherUneditedFields()
    {
        QFETCH(QString, key);
        QFETCH(QString, caption);
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *menu = connectionBarMenu(window);
        QVERIFY(menu);
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        QCheckBox *check = nullptr;
        QComboBox *format = nullptr;
        for (auto *candidate : dialog->findChildren<QCheckBox *>())
            if (candidate->text() == caption) check = candidate;
        for (auto *candidate : dialog->findChildren<QComboBox *>())
            if (candidate->findText(caption) >= 0) format = candidate;
        QVERIFY(check || format);
        // 临时 store 的独立写入代表表单打开后的较新已保存值。
        QSettings external(settings.fileName(), QSettings::IniFormat);
        external.setValue(key, format ? QVariant(1) : QVariant(true));
        external.sync();
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        if (check) QVERIFY(check->isChecked());
        else QCOMPARE(format->currentText(), u"Full URL"_s);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && !buttons->button(QDialogButtonBox::Apply)->isEnabled());
        dialog->reject();
        QSettings saved(settings.fileName(), QSettings::IniFormat);
        QVERIFY(saved.value(key).toBool());
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
    }

    void displayFormRereadsUneditedFieldsBeforeApply()
    {
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *menu = connectionBarMenu(window);
        QVERIFY(menu);
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        QCheckBox *address = nullptr;
        QCheckBox *updated = nullptr;
        for (auto *check : dialog->findChildren<QCheckBox *>())
        {
            if (check->text() == u"Show address in the summary") address = check;
            if (check->text() == u"Show last synchronization in the summary") updated = check;
        }
        QVERIFY(address && updated);
        address->setChecked(true);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        QSettings external(settings.fileName(), QSettings::IniFormat);
        external.setValue(u"GUI/ConnectionSummary/ShowLastSynchronization"_s, true);
        external.setValue(u"GUI/ExternalIP"_s, true);
        external.sync();
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Apply)->isEnabled());
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QSettings saved(settings.fileName(), QSettings::IniFormat);
        QVERIFY(saved.value(u"GUI/ConnectionSummary/ShowLastSynchronization"_s).toBool());
        QVERIFY(saved.value(u"GUI/ExternalIP"_s).toBool());
        QVERIFY(saved.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
        QVERIFY(updated->isChecked());
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        dialog->reject();
    }

    void displayFormSaveFailureKeepsMenuAndDraft()
    {
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *menu = connectionBarMenu(window);
        QVERIFY(menu);
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        QCheckBox *address = nullptr;
        for (auto *check : dialog->findChildren<QCheckBox *>())
            if (check->text() == u"Show address in the summary") address = check;
        QVERIFY(address);
        address->setChecked(true);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        const QString path = settings.fileName();
        QFile store(path);
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray before = store.readAll();
        store.close();
        const QString retained = path + u".retained";
        QVERIFY(QFile::rename(path, retained));
        QVERIFY(QDir().mkpath(path));
        QVERIFY(QFile::rename(retained, path + u"/retained.ini"));
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Apply)->isEnabled());
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QVERIFY(showsMessage(*dialog, u"Client settings could not be saved"));
        QVERIFY(address->isChecked());
        QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
        QFile retainedStore(path + u"/retained.ini");
        QVERIFY(retainedStore.open(QIODevice::ReadOnly));
        QCOMPARE(retainedStore.readAll(), before);
        retainedStore.close();
        QVERIFY(QFile::rename(retainedStore.fileName(), retained));
        QVERIFY(QDir().rmdir(path));
        QVERIFY(QFile::rename(retained, path));
        QSettings external(path, QSettings::IniFormat);
        external.setValue(u"GUI/ExternalIP"_s, true);
        external.sync();
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QVERIFY(showsMessage(*dialog, u"Client settings saved."));
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        QSettings saved(path, QSettings::IniFormat);
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 2);
        QVERIFY(saved.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
        QVERIFY(saved.value(u"GUI/ExternalIP"_s).toBool());
        dialog->reject();
    }

    void displayEditsDoNotTouchHealthySession()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Display-only changes"_s, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        auto *summary = summaryFor(*bar, u"Display-only changes");
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        QTRY_VERIFY(showsMessage(window, u"Data ready"));
        auto *dialog = openConnectionBarSettings(window);
        QVERIFY(dialog && dialog->isVisible());
        QCheckBox *address = nullptr;
        auto *menu = connectionBarMenu(window);
        for (auto *check : dialog->findChildren<QCheckBox *>())
            if (check->text() == u"Show address in the summary") address = check;
        QVERIFY(address && menu);
        const int sessionRequests = server.sessionRequests;
        const int syncRequests = server.syncRequests;
        address->setChecked(true);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        QVERIFY(address->isChecked());
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        // Opening settings starts an asynchronous server read. Apply must become
        // available once it completes, without losing the display-only draft.
        QTRY_VERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QVERIFY(showsMessage(*dialog, u"Client settings saved."));
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        address->setChecked(false);
        QTest::mouseClick(buttons->button(QDialogButtonBox::Apply), Qt::LeftButton);
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        dialog->reject();
        QVERIFY(chooseMenuAction(u"Always visible", [&] { menu->popup(window.mapToGlobal(QPoint())); }));
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(showsMessage(window, u"Data ready"));
        QTest::qWait(200);
        QCOMPARE(server.sessionRequests, sessionRequests);
        QCOMPARE(server.syncRequests, syncRequests);
        QSettings saved(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(saved.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), 0);
        QVERIFY(!saved.value(u"GUI/ConnectionSummary/ShowAddress"_s).toBool());
    }

    void connectionBarRespectsHiddenParent_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("always") << 0;
        QTest::newRow("not-ready") << 1;
        QTest::newRow("hidden") << 2;
    }

    void connectionBarRespectsHiddenParent()
    {
        QFETCH(int, mode);
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/StatusBar"_s, false);
        settings.setValue(u"GUI/ConnectionSummary/Visibility"_s, (mode + 1) % 3);
        settings.sync();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        QVERIFY(!window.statusBar()->isVisible() && !bar->isVisible() && !panel->isVisible());
        QAction *statusBar = nullptr;
        QMenu *visibility = nullptr;
        QMenu *file = nullptr;
        for (auto *action : window.findChildren<QAction *>())
            if (action->text().remove(u'&') == u"Status Bar") statusBar = action;
        for (auto *menu : window.findChildren<QMenu *>())
        {
            if (menu->title().startsWith(u"Connection bar")) visibility = menu;
            if (menu->title().remove(u'&') == u"File") file = menu;
        }
        QVERIFY(statusBar && visibility && file);
        QVERIFY(!statusBar->isChecked());
        QVERIFY(visibility->title().contains(u"status bar is hidden"));
        const QStringList modes {u"Always visible"_s, u"Only when connection or data is not ready"_s, u"Hidden"_s};
        QVERIFY(chooseMenuAction(modes[mode], [&] { visibility->popup(window.mapToGlobal(QPoint())); }));
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), mode);
        QVERIFY(!settings.value(u"GUI/StatusBar"_s).toBool());
        QVERIFY(!statusBar->isChecked() && !window.statusBar()->isVisible() && !bar->isVisible());
        QVERIFY(visibility->title().contains(u"status bar is hidden"));
        QVERIFY(!panel->isVisible());
        QVERIFY(chooseMenuAction(u"Connection", [&] { file->popup(window.mapToGlobal(QPoint())); }));
        QTRY_VERIFY(panel->isVisible());
        auto *primary = buttonNamed(*panel, u"Choose connection...");
        QVERIFY(primary && primary->isEnabled());
        QTest::mouseClick(primary, Qt::LeftButton);
        auto *list = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(list && list->isVisible());
        list->close();
        panel->dismiss();
        statusBar->trigger();
        QTRY_VERIFY(window.statusBar()->isVisible());
        QTRY_COMPARE(bar->isVisible(), mode != 2);
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), mode);
        QVERIFY(!visibility->title().contains(u"status bar is hidden"));
        statusBar->trigger();
        QTRY_VERIFY(!window.statusBar()->isVisible() && !bar->isVisible());
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), mode);
    }

    void connectionBarMenuSaveFailureKeepsCommittedVisibility()
    {
        QTemporaryDir temporary;
        const QString path = temporary.filePath(u"client.ini"_s);
        QVERIFY(QDir().mkpath(path));
        QSettings settings(path, QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar && bar->isVisible());
        QMenu *visibility = nullptr;
        for (auto *menu : window.findChildren<QMenu *>())
            if (menu->title() == u"Connection bar") visibility = menu;
        QVERIFY(visibility);
        QVERIFY(visibility->actions()[0]->isChecked());
        Remote::OptionsDialog dialog(&connection, &window, &settings);
        dialog.show();
        dialog.showConnectionBarSettings();
        QComboBox *field = nullptr;
        for (auto *combo : dialog.findChildren<QComboBox *>())
            if (combo->findText(u"Always visible"_s) >= 0) field = combo;
        QVERIFY(field && field->isVisible());
        QCOMPARE(field->currentText(), u"Always visible"_s);
        bool warned = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &window, [&]
        {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            {
                warned = box->text() == u"Client settings could not be saved" || box->text() == u"Client settings could not be saved.";
                box->accept();
            }
        });
        answer.start(10);
        QVERIFY(chooseMenuAction(u"Hidden", [&] { visibility->popup(window.mapToGlobal(QPoint())); }));
        QVERIFY(warned);
        QVERIFY(bar->isVisible());
        QVERIFY(visibility->actions()[0]->isChecked());
        QVERIFY(!visibility->actions()[1]->isChecked() && !visibility->actions()[2]->isChecked());
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s, 0).toInt(), 0);
        QCOMPARE(field->currentText(), u"Always visible"_s);
        dialog.reject();
        Remote::OptionsDialog reopened(&connection, &window, &settings);
        reopened.show();
        reopened.showConnectionBarSettings();
        for (auto *combo : reopened.findChildren<QComboBox *>())
            if (combo->findText(u"Always visible"_s) >= 0)
                QCOMPARE(combo->currentText(), u"Always visible"_s);
    }

    void connectionPanelOpensDisplaySettings()
    {
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/Visibility"_s, 2);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        QAction *entry = nullptr;
        for (auto *action : window.findChildren<QAction *>())
            if (action->text() == u"Connection") entry = action;
        QVERIFY(entry && entry->isEnabled());
        entry->trigger();
        auto *openSettings = buttonNamed(window, u"Connection bar settings...");
        QVERIFY(openSettings && openSettings->isEnabled());
        QTest::mouseClick(openSettings, Qt::LeftButton);
        QComboBox *visibility = nullptr;
        for (auto *field : window.findChildren<QComboBox *>())
            if (field->isVisible() && field->findText(u"Always visible"_s) >= 0) visibility = field;
        QTRY_VERIFY(visibility && visibility->isVisible());
        QCOMPARE(visibility->currentText(), u"Hidden"_s);
    }

    void statusBarShowsUnknownRatesUntilDataIsReady()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = true;
        server.rateState = R"(,"dl_info_speed":1024,"up_info_speed":2048,"dl_info_data":8192,"up_info_data":16384)";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.resize(1400, window.height());
        window.show();
        const auto rates = [&window]
        {
            QList<QAbstractButton *> result;
            for (auto *button : window.statusBar()->findChildren<QAbstractButton *>())
                if (button->isVisible() && button->toolTip() == u"Set the remote server's global speed limits.")
                    result.append(button);
            return result;
        };
        QTRY_COMPARE(rates().size(), 2);
        for (const auto *rate : rates()) QCOMPARE(rate->text(), u"—"_s);
        const Remote::ConnectionOptions options {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Rate source"_s, .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000};
        connection.connectToServer(options);
        QTRY_VERIFY(server.syncRequests > 0);
        QVERIFY(!connection.dataReady());
        for (const auto *rate : rates()) QCOMPARE(rate->text(), u"—"_s);
        server.finishSynchronization();
        QTRY_VERIFY(connection.dataReady());
        QTRY_VERIFY(rates().first()->text().contains(u"KiB/s"));
        QTRY_VERIFY(rates().last()->text().contains(u"KiB/s"));
        QCOMPARE(Remote::numberDateLocale().toDouble(rates().first()->text().section(QChar::Nbsp, 0, 0)), 1.0);
        QCOMPARE(Remote::numberDateLocale().toDouble(rates().last()->text().section(QChar::Nbsp, 0, 0)), 2.0);
        QCOMPARE(window.taskView()->model()->rowCount(), 2);
        server.failSync = true;
        connection.refresh();
        QTRY_VERIFY(!connection.dataReady());
        for (const auto *rate : rates()) QCOMPARE(rate->text(), u"—"_s);
        QCOMPARE(window.taskView()->model()->rowCount(), 2);
        QVERIFY(showsMessage(window, u"Not updated"));
        for (const auto *action : window.findChildren<QAction *>())
            if (action->text() == u"Add Torrent File...") QVERIFY(!action->isEnabled());
        server.failSync = false;
        server.deferSync = true;
        const int syncs = server.syncRequests;
        connection.connectToServer(options);
        QTRY_VERIFY(server.syncRequests > syncs);
        for (const auto *rate : rates()) QCOMPARE(rate->text(), u"—"_s);
        QCOMPARE(window.taskView()->model()->rowCount(), 2);
        server.rateState = R"(,"dl_info_speed":0,"up_info_speed":0,"dl_info_data":0,"up_info_data":0)";
        server.finishSynchronization();
        QTRY_VERIFY(connection.dataReady());
        for (const auto *rate : rates())
        {
            QVERIFY(rate->text().contains(u"B/s"));
            QCOMPARE(Remote::numberDateLocale().toDouble(rate->text().section(QChar::Nbsp, 0, 0)), 0.0);
        }
        connection.disconnectFromServer();
        for (const auto *rate : rates()) QCOMPARE(rate->text(), u"—"_s);
        QCOMPARE(window.taskView()->model()->rowCount(), 0);
    }

    void statusBarRemeasuresRatesWhenFontChangesWhileIdle()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.rateState = R"(,"dl_info_speed":1024,"up_info_speed":2048,"dl_info_data":8192,"up_info_data":16384)";
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.resize(1800, window.height());
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Idle rate source"_s, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        QTRY_VERIFY(connection.dataReady());
        QList<QAbstractButton *> rates;
        for (auto *button : window.statusBar()->findChildren<QAbstractButton *>())
            if (button->isVisible() && button->toolTip() == u"Set the remote server's global speed limits.")
                rates.append(button);
        QCOMPARE(rates.size(), 2);
        const int syncs = server.syncRequests;
        const QFont original = window.font();
        QFont enlarged = original;
        enlarged.setPointSizeF(original.pointSizeF() * 2);
        // A local appearance change must not wait for the next remote poll to
        // remeasure the actual styled speed buttons and restore their content.
        window.setFont(enlarged);
        QCoreApplication::processEvents();
        for (const auto *rate : rates)
        {
            QVERIFY(rate->font().pointSizeF() > original.pointSizeF());
            QVERIFY2(rate->width() >= rate->sizeHint().width(), qPrintable(rate->text()));
            QVERIFY(rate->text().contains(u"KiB/s"));
        }
        window.setFont(original);
        QCoreApplication::processEvents();
        for (const auto *rate : rates)
        {
            QVERIFY(rate->width() >= rate->sizeHint().width());
            QVERIFY(rate->text().contains(u'('));
        }
        QCOMPARE(server.syncRequests, syncs);
    }

    void connectionSummarySurvivesTemporaryMessages()
    {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Not configured"));
        window.statusBar()->showMessage(u"本地操作提示"_s);
        QTRY_VERIFY(bar->isVisible());
        auto *summary = summaryEntry(*bar, u"Choose connection");
        QLabel *status = nullptr;
        for (auto *label : bar->findChildren<QLabel *>())
            if (label->isVisible() && label->text() == u"Not configured"_s)
                status = label;
        QVERIFY(summary && status);
        QTRY_VERIFY(!status->geometry().intersects(summary->geometry()));
        int messageLabels = 0;
        for (const auto *label : window.findChildren<QLabel *>())
            if (label->isVisible() && label->text() == u"本地操作提示"_s)
                ++messageLabels;
        QCOMPARE(messageLabels, 1);
        // Status-bar space can be redistributed by the native layout. The
        // contract is readable core state and an available connection entry,
        // not a fixed summary rectangle before and after temporary messages.
        QVERIFY(summary->isVisible() && status->isVisible());
        QVERIFY(!status->geometry().intersects(summary->geometry()));
        QVERIFY(buttonNamed(*bar, u"Choose connection..."));
        QVERIFY(showsMessage(window, u"本地操作提示"));
        window.statusBar()->showMessage(QString(500, u'长'));
        QCoreApplication::processEvents();
        QVERIFY(showsMessage(*bar, u"Not configured"));
        // Status-bar space can be redistributed by the native layout. The
        // contract is readable core state and an available connection entry,
        // not a fixed summary rectangle before and after temporary messages.
        QVERIFY(summary->isVisible() && status->isVisible());
        QVERIFY(!status->geometry().intersects(summary->geometry()));
        QVERIFY(buttonNamed(*bar, u"Choose connection..."));
        window.statusBar()->clearMessage();
        QCoreApplication::processEvents();
        // Status-bar space can be redistributed by the native layout. The
        // contract is readable core state and an available connection entry,
        // not a fixed summary rectangle before and after temporary messages.
        QVERIFY(summary->isVisible() && status->isVisible());
        QVERIFY(!status->geometry().intersects(summary->geometry()));
        QVERIFY(buttonNamed(*bar, u"Choose connection..."));
    }

    void nameAreaOnlyTogglesPanelAndPrimaryOpensUnifiedList()
    {
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        auto *summary = summaryEntry(*bar, u"Choose connection");
        QVERIFY(summary);
        QVERIFY2(!summary->menu(), "The name area must not offer a separate profile dropdown");
        auto *primary = buttonNamed(*bar, u"Choose connection...");
        QVERIFY(primary);
        QTest::mouseClick(summary, Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        int primaryCount = 0;
        for (auto *button : panel->findChildren<QAbstractButton *>())
            if (button->isVisible() && button->text() == primary->text()) ++primaryCount;
        QCOMPARE(primaryCount, 1);
        QTest::mouseClick(summary, Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible());
        QTRY_VERIFY(summary->hasFocus());
        QTest::mouseClick(primary, Qt::LeftButton);
        QTRY_VERIFY(qobject_cast<QMenu *>(QApplication::activePopupWidget()));
        auto *list = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QTest::keyClick(list, Qt::Key_Escape);
        QTest::keyClick(summary, Qt::Key_Space);
        QTRY_VERIFY(panel->isVisible());
        QTest::mouseClick(buttonNamed(*panel, u"Choose connection..."), Qt::LeftButton);
        QTRY_VERIFY(list->isVisible());
        QCOMPARE(qobject_cast<QMenu *>(QApplication::activePopupWidget()), list);
        QVERIFY(!panel->isVisible());
        QTest::keyClick(list, Qt::Key_Escape);
    }

    void panelKeepsConnectionFactsSeparateAndDetailsSupplementary_data()
    {
        QTest::addColumn<QString>("phase");
        QTest::newRow("unconfigured") << u"unconfigured"_s;
        QTest::newRow("connecting") << u"connecting"_s;
        QTest::newRow("connected") << u"connected"_s;
        QTest::newRow("failed") << u"failed"_s;
    }

    void panelKeepsConnectionFactsSeparateAndDetailsSupplementary()
    {
        QFETCH(QString, phase);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = phase == u"connecting";
        server.failVersion = phase == u"failed";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        const QString name = QString(100, u'长') + u" complete profile name"_s;
        if (phase != u"unconfigured")
        {
            Remote::ServerProfileRepository repository(&settings);
            Remote::ServerProfile profile {.name = name, .host = u"127.0.0.1"_s,
                .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
                .rememberCredentials = false, .autoReconnect = false};
            QVERIFY(repository.saveProfile(profile));
            connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
                .profileName = name, .profileId = profile.id, .apiKey = u"fixture-token"_s,
                .autoReconnect = false, .pollIntervalMs = 60000}, Remote::Connection::AttemptKind::Retry);
            if (phase == u"connecting") QTRY_COMPARE(server.syncRequests, 1);
            else QTRY_VERIFY(showsMessage(*bar, phase == u"failed" ? u"Not connected" : u"Connected"));
        }
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        const QString expectedStatus = phase == u"unconfigured" ? u"Not configured"_s
            : phase == u"connecting" ? u"Connecting"_s : phase == u"failed" ? u"Not connected"_s : u"Connected"_s;
        const QLabel *status = nullptr;
        for (auto *label : panel->findChildren<QLabel *>())
            if (label->isVisible() && label->accessibleName().startsWith(u"Connection status:")) status = label;
        QVERIFY(status);
        QCOMPARE(status->text(), expectedStatus);
        if (phase != u"unconfigured")
        {
            const QLabel *fullName = nullptr;
            for (auto *label : panel->findChildren<QLabel *>())
                if (label->isVisible() && label->text() == name) fullName = label;
            QVERIFY(fullName && fullName->wordWrap());
        }
        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(details && !details->isChecked());
        QTest::mouseClick(details, Qt::LeftButton);
        int syncTitles = 0;
        QStringList facts;
        for (auto *label : panel->findChildren<QLabel *>())
        {
            if (!label->isVisible()) continue;
            syncTitles += label->text() == u"Last synchronized:";
            if (phase == u"failed" && label->text().contains(u"closed")) facts.append(label->text());
        }
        QCOMPARE(syncTitles, 1);
        if (phase == u"failed")
        {
            QCOMPARE(facts.size(), 1);
            QVERIFY(buttonNamed(*panel, u"Retry"));
        }
        if (phase == u"connecting") QVERIFY(showsMessage(*panel, u"Retrying"));
        QVERIFY(panel->accessibleName().contains(expectedStatus));
        QVERIFY(!panel->accessibleDescription().isEmpty());
    }

    void dismissingPanelKeepsPendingAttemptAndReturnsFocus_data()
    {
        QTest::addColumn<QString>("dismissal");
        QTest::newRow("collapse") << u"collapse"_s;
        QTest::newRow("escape") << u"escape"_s;
        QTest::newRow("outside-click") << u"outside-click"_s;
    }

    void dismissingPanelKeepsPendingAttemptAndReturnsFocus()
    {
        QFETCH(QString, dismissal);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Pending attempt"_s, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        QTRY_COMPARE(server.syncRequests, 1);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        auto *summary = summaryFor(*bar, u"Pending attempt");
        QVERIFY(summary);
        summary->setFocus(Qt::TabFocusReason);
        QTest::keyClick(summary, Qt::Key_Return);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QVERIFY(buttonNamed(*panel, u"Cancel connection"));
        const int sessions = server.sessionRequests;
        if (dismissal == u"collapse") QTest::mouseClick(summary, Qt::LeftButton);
        else if (dismissal == u"escape") QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        else QTest::mouseClick(window.statusBar(), Qt::LeftButton, Qt::NoModifier, window.statusBar()->rect().topRight());
        QTRY_VERIFY(!panel->isVisible());
        QTRY_VERIFY(summary->hasFocus());
        QVERIFY(showsMessage(*bar, u"Connecting"));
        QVERIFY(buttonNamed(*bar, u"Cancel connection"));
        QCOMPARE(server.sessionRequests, sessions);
        server.finishSynchronization();
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QCOMPARE(server.sessionRequests, sessions);
        QCOMPARE(server.syncRequests, 1);
    }

    void pollingPreservesPanelReadingAndProfileBrowsing()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        const QString name = QString(1600, u'长') + u" reading target"_s;
        Remote::ServerProfile first {.name = name, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto second = first;
        second.name = u"Browse without connecting"_s;
        QVERIFY(repository.saveProfile(first) && repository.saveProfile(second));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.resize(800, 500);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(first)),
            .profileName = name, .profileId = first.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(details);
        details->click();
        auto *scroller = panel->findChild<QScrollArea *>();
        QLabel *fullName = nullptr;
        for (auto *label : panel->findChildren<QLabel *>())
            if (label->text() == name) fullName = label;
        QVERIFY(scroller && fullName);
        fullName->setFocus(Qt::TabFocusReason);
        fullName->setSelection(0, 8);
        QTRY_VERIFY(scroller->verticalScrollBar()->maximum() > 0);
        scroller->verticalScrollBar()->setValue(scroller->verticalScrollBar()->maximum());
        const int scroll = scroller->verticalScrollBar()->value();
        const QString selection = fullName->selectedText();
        const int syncs = server.syncRequests;
        connection.refresh();
        QTRY_VERIFY(server.syncRequests > syncs);
        QTest::qWait(100);
        QVERIFY(details->isChecked());
        QVERIFY(fullName->hasFocus());
        QCOMPARE(scroller->verticalScrollBar()->value(), scroll);
        QCOMPARE(fullName->selectedText(), selection);
        // Browse a primary-action list through another successful poll.
        QTest::keyClick(fullName, Qt::Key_Escape);
        QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Down);
        auto *browsing = menu->activeAction();
        QVERIFY(browsing && browsing->text().contains(second.name));
        const int sessions = server.sessionRequests;
        const int before = server.syncRequests;
        connection.refresh();
        QTRY_VERIFY(server.syncRequests > before);
        QTest::qWait(100);
        QVERIFY(menu->isVisible());
        QCOMPARE(menu->activeAction(), browsing);
        QCOMPARE(server.sessionRequests, sessions);
        QTest::keyClick(menu, Qt::Key_Escape);
    }

    void connectionSummaryOpensNonModalPanel()
    {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Not configured"));
        auto *summary = summaryEntry(*bar, u"Choose connection");
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        const QRect panelRect(panel->mapToGlobal(QPoint()), panel->size());
        const QRect summaryRect(summary->mapToGlobal(QPoint()), summary->size());
        QVERIFY2(panelRect.bottom() <= summaryRect.top(), "The panel must open above the summary");
        QVERIFY(showsMessage(*panel, u"Not configured"));
        QVERIFY(buttonNamed(*panel, u"Manage connections..."));
        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(details && !details->isChecked());
        QVERIFY(!showsMessage(*panel, u"Transport:"));
        QTest::mouseClick(details, Qt::LeftButton);
        QTRY_VERIFY(details->isChecked());
        QVERIFY(showsMessage(*panel, u"Transport:"));
        QTRY_VERIFY(showsMessage(*panel, u"Remote incoming connectivity:"));
        QVERIFY(showsMessage(*panel, u"Unknown"));
        QTest::keyClick(panel, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(connection.state(), Remote::Connection::State::Disconnected);

        bar->hide();
        auto *action = window.findChild<QAction *>(u"actionConnection"_s);
        QVERIFY(action && action->isEnabled());
        action->trigger();
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(!details->isChecked());
        QVERIFY(!showsMessage(*panel, u"Transport:"));
    }

    // A single click must publish the filtered payload even while another
    // process holds the clipboard: the summary/panel copies have to retry
    // themselves instead of dropping the write silently.
    void panelCopyReportsConfirmedResult_data()
    {
        QTest::addColumn<QString>("copyAction");
        QTest::addColumn<bool>("blocked");
        QTest::newRow("address-success") << u"Copy address"_s << false;
        QTest::newRow("diagnostics-success") << u"Copy diagnostic info"_s << false;
        QTest::newRow("address-failure") << u"Copy address"_s << true;
        QTest::newRow("diagnostics-failure") << u"Copy diagnostic info"_s << true;
    }

    void panelCopyReportsConfirmedResult()
    {
        QFETCH(QString, copyAction);
        QFETCH(bool, blocked);
        if (blocked && QGuiApplication::platformName() != u"windows")
            QSKIP("Clipboard failure requires native Windows contention");
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString endpoint = u"http://127.0.0.1:%1"_s.arg(server.serverPort());
        connection.connectToServer({.baseUrl = QUrl(endpoint), .profileName = u"Copy feedback target"_s,
            .apiKey = u"feedback-secret"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        auto *copy = buttonNamed(*panel, copyAction);
        QVERIFY(copy && copy->isEnabled());
        QVERIFY(setClipboardText(u"unchanged clipboard"_s));
        if (blocked)
        {
            // Hold the real clipboard until the product exhausts its retries;
            // Qt's own OLE read delays vary with the native host.
            ClipboardHolder holder(-1);
            QVERIFY(holder.waitUntilOpened());
            copy->click();
            QTRY_VERIFY_WITH_TIMEOUT(showsMessage(*panel, u"Copy failed"), 15000);
            QVERIFY(!showsMessage(*panel, u"Copied"));
            holder.join();
            // The Windows OLE failure may also clear a previous clipboard value.
            // It must not publish the requested value or report success.
            const QString failedContents = QApplication::clipboard()->text();
            QVERIFY(copyAction == u"Copy address" ? failedContents != endpoint
                : !failedContents.contains(u"Copy feedback target"));
        }
        copy->click();
        QTRY_VERIFY(showsMessage(*panel, u"Copied"));
        const QString published = QApplication::clipboard()->text();
        QVERIFY(copyAction == u"Copy address" ? published == endpoint : published.contains(u"Copy feedback target"));
        QVERIFY(!published.contains(u"feedback-secret"));
        QVERIFY(panel->isVisible());
        QVERIFY(!showsMessage(*panel, u"Copy failed"));
    }

    void panelCopySurvivesClipboardContention_data()
    {
        QTest::addColumn<QString>("copyAction");
        QTest::newRow("address") << u"Copy address"_s;
        QTest::newRow("diagnostics") << u"Copy diagnostic info"_s;
    }

    void panelCopySurvivesClipboardContention()
    {
        QFETCH(QString, copyAction);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Contended target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, u"fixture-stored-secret"_s, &error), qPrintable(error));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString apiKey = u"contention-api-key"_s;
        const QString endpoint = u"http://127.0.0.1:%1"_s.arg(server.serverPort());
        connection.connectToServer({.baseUrl = QUrl(endpoint), .profileName = profile.name,
            .profileId = profile.id, .apiKey = apiKey, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        bar->showPanel();
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        auto *button = buttonNamed(*panel, copyAction);
        QVERIFY(button && button->isEnabled());

        // Seed a stale value so a dropped write is observable rather than
        // hidden behind an equally valid previous one.
        QVERIFY(setClipboardText(u"stale-clipboard-value"_s));
        const bool held = [&]
        {
            ClipboardHolder holder(400);
            const bool opened = holder.waitUntilOpened();
            QTest::mouseClick(button, Qt::LeftButton);
            // No further clicks: the product must recover on its own.
            const bool published = QTest::qWaitFor([&]
            {
                const QString text = QApplication::clipboard()->text();
                return copyAction == u"Copy address" ? text == endpoint : text.contains(profile.name);
            }, 8000);
            holder.join();
            return opened && published;
        }();
        qInfo("Clipboard contention: platform=%s held=%d published=%d",
            qPrintable(QGuiApplication::platformName()), held, held);
        if (QGuiApplication::platformName() == u"windows")
            QVERIFY2(held, qPrintable(QApplication::clipboard()->text()));
        const QString published = QApplication::clipboard()->text();
        if (copyAction == u"Copy address")
        {
            QCOMPARE(published, endpoint);
        }
        else
        {
            QVERIFY(published.contains(endpoint));
            QVERIFY(published.contains(profile.name));
        }
        QVERIFY(!published.contains(apiKey));
        QVERIFY(!published.contains(u"fixture-stored-secret"));
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
    }

    void latestPanelCopySupersedesPendingWrite_data()
    {
        QTest::addColumn<bool>("alreadyCopied");
        QTest::newRow("new-payload") << false;
        QTest::newRow("already-on-clipboard") << true;
    }

    void latestPanelCopySupersedesPendingWrite()
    {
        if (QGuiApplication::platformName() != u"windows")
            QSKIP("Clipboard contention requires the native Windows plugin");
        QFETCH(bool, alreadyCopied);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Latest copy fixture"_s, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        bar->showPanel();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        auto *address = buttonNamed(*panel, u"Copy address");
        auto *diagnostics = buttonNamed(*panel, u"Copy diagnostic info");
        QVERIFY(address && diagnostics);
        QCoreApplication::processEvents();
        diagnostics->click();
        QTRY_VERIFY(QApplication::clipboard()->text().contains(u"Latest copy fixture"));
        const QString expected = QApplication::clipboard()->text();
        if (!alreadyCopied)
            QVERIFY(setClipboardText(u"stale-fixture-value"_s));
        // A short native hold outlasts Qt's own clipboard-read retries. Joining
        // does not pump GUI events, so issue the newer public button action
        // before queued old callbacks run. No external process is changed.
        ClipboardHolder holder(400);
        QVERIFY(holder.waitUntilOpened());
        address->click();
        holder.join();
        diagnostics->click();
        QTRY_VERIFY(QApplication::clipboard()->text() == expected);
        // Observe the entire bounded retry budget; a late old write must not
        // replace the user's newer action, including its already-copied path.
        QTest::qWait(300);
        QVERIFY2(QApplication::clipboard()->text() == expected, "An old retry replaced the latest copy action");
    }

    // Keyboard path from the summary: focus, Enter/Space opens, Esc closes and
    // hands focus back to the trigger, without touching the connection.
    void summaryKeyboardOpensAndClosesPanelWithoutTouchingConnection()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString endpoint = u"http://127.0.0.1:%1"_s.arg(server.serverPort());
        connection.connectToServer({.baseUrl = QUrl(endpoint), .profileName = u"Keyboard target"_s,
            .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && summary->isVisible());
        QCOMPARE(summary->focusPolicy() & Qt::TabFocus, Qt::TabFocus);

        summary->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(summary->hasFocus());
        const int requests = server.requestCount;

        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel);
        QTest::keyClick(summary, Qt::Key_Return);
        QTRY_VERIFY(panel->isVisible());
        QVERIFY2(panel->focusWidget(), "An opened panel must place focus on a usable target");
        // The first stop is an actionable control, never the collapsed details body.
        QVERIFY(panel->focusWidget()->isEnabled());
        QVERIFY(!panel->findChild<QWidget *>(u"connectionPanelEndpoint"_s)->hasFocus());

        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        QTRY_VERIFY(summary->hasFocus());
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
        QCOMPARE(server.requestCount, requests);

        // Space is the second standard activation key.
        QTest::keyClick(summary, Qt::Key_Space);
        QTRY_VERIFY(panel->isVisible());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        QTRY_VERIFY(summary->hasFocus());
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
        QCOMPARE(server.requestCount, requests);
    }

    // Screen-reader and reading order: the panel reads state and reason before
    // actions, then primary, secondary and finally the collapsed details; the
    // summary and every control expose the connecting facts as text.
    void panelExposesReadableFactsAndActions()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString endpoint = u"http://127.0.0.1:%1"_s.arg(server.serverPort());
        connection.connectToServer({.baseUrl = QUrl(endpoint), .profileName = u"Accessible target"_s,
            .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary);
        // The summary must name the target and the state without relying on colour.
        QVERIFY(summary->accessibleName().contains(u"Accessible target"));
        QVERIFY(summary->accessibleName().contains(u"Connected"));
        QVERIFY(!summary->accessibleName().contains(u"fixture-token"));

        bar->showPanel();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        // One linear reading order: state/reason text, primary action, secondary
        // actions, collapsed details.
        const auto y = [panel](const QWidget *widget) { return widget->mapTo(panel, QPoint()).y(); };
        const QLabel *status = nullptr;
        const QLabel *dataStatus = nullptr;
        for (const auto *label : panel->findChildren<QLabel *>())
        {
            if (!label->isVisible()) continue;
            if (label->text().startsWith(u"Connected")) status = status ? status : label;
            if (label->text() == u"Data ready") dataStatus = label;
        }
        auto *primary = buttonNamed(*panel, u"Switch...");
        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(status && dataStatus && primary && details);
        const auto *manage = buttonNamed(*panel, u"Manage connections...");
        const auto *copyAddress = buttonNamed(*panel, u"Copy address");
        const auto *disconnect = buttonNamed(*panel, u"Disconnect");
        QVERIFY(manage && copyAddress && disconnect);
        QVERIFY2(y(status) < y(primary), "State must precede the primary action");
        QVERIFY2(y(primary) < y(manage) && y(manage) < y(details),
            "Primary, secondary and details must keep their reading order");
        // Each action states what it does.
        QVERIFY(primary->accessibleName().contains(u"Switch"));
        QVERIFY(details->text() == u"Technical details" && details->accessibleName().contains(u"Technical details"));
        // Focus is visible as more than colour: the style's focus frame is on
        // and the focused control is the first actionable one.
        QTRY_VERIFY(panel->focusWidget());
        QVERIFY(panel->focusWidget() == primary || panel->focusWidget() == disconnect);
        QVERIFY(panel->focusWidget()->isEnabled());
    }

    void summaryCoreStatesFitSupportedMinimum_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << u"en"_s;
        QTest::newRow("chinese") << u"zh_CN"_s;
    }

    void summaryCoreStatesFitSupportedMinimum()
    {
        QFETCH(QString, language);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        const bool chinese = language == u"zh_CN";
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        const auto readableAtMinimum = [&](const QString &core)
        {
            bar->setMaximumWidth(QWIDGETSIZE_MAX);
            bar->updatePresentation();
            bar->setMaximumWidth(bar->minimumSizeHint().width());
            QCoreApplication::processEvents();
            for (auto *label : bar->findChildren<QLabel *>())
            {
                if (!label->isVisible() || !label->text().startsWith(core)) continue;
                if (!label->fontMetrics().elidedText(label->text(), Qt::ElideRight, label->width()).startsWith(core)) return false;
                if (label->height() < label->fontMetrics().height()) return false;
                const auto *entry = summaryEntry(*bar, core);
                if (!entry || !entry->isVisible()) return false;
                if (label->geometry().intersects(entry->geometry())) return false;
                window.statusBar()->showMessage(QString(2000, u'长'));
                QCoreApplication::processEvents();
                const bool preserved = label->isVisible() && label->text().startsWith(core) && entry->isVisible();
                window.statusBar()->clearMessage();
                return preserved;
            }
            return false;
        };
        QVERIFY(readableAtMinimum(chinese ? u"未配置"_s : u"Not configured"_s));
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Long profile identity "_s.repeated(80).trimmed(), .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        QVERIFY(repository.saveProfile(profile));
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        QVERIFY(readableAtMinimum(chinese ? u"未连接"_s : u"Not connected"_s));
        bar->setMaximumWidth(QWIDGETSIZE_MAX);
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1%2"_s.arg(QString::number(server.serverPort()),
            u"/long-endpoint"_s.repeated(60))), .profileName = profile.name, .profileId = profile.id,
            .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        QTRY_VERIFY(server.syncRequests > 0);
        QVERIFY(readableAtMinimum(chinese ? u"连接中"_s : u"Connecting"_s));
        bar->setMaximumWidth(QWIDGETSIZE_MAX);
        server.finishSynchronization();
        QTRY_VERIFY(connection.dataReady());
        QVERIFY(readableAtMinimum(chinese ? u"已连接"_s : u"Connected"_s));
    }

    void entireStatusBarDegradesAndRestoresWithoutChangingPreferences()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.rateState = R"(,"dl_info_speed":1024,"up_info_speed":2048,"dl_info_data":987654321,"up_info_data":123456789,"dl_rate_limit":4096,"up_rate_limit":8192,"free_space_on_disk":9876543210,"last_external_address_v4":"203.0.113.4","dht_nodes":37)";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/ShowAddress"_s, true);
        settings.setValue(u"GUI/ConnectionSummary/ShowLastSynchronization"_s, true);
        settings.setValue(u"GUI/FreeSpace"_s, true);
        settings.setValue(u"GUI/ExternalIP"_s, true);
        const auto savedKeys = settings.allKeys();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.resize(1800, window.height());
        window.show();
        Remote::ConnectionOptions options {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Compact target"_s, .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000};
        connection.connectToServer(options);
        QTRY_VERIFY(connection.dataReady());
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        auto *statusBar = window.findChild<Remote::StatusBar *>();
        QVERIFY(statusBar);
        qInfo("Bottom-bar layout: platform=%s DPR=%.2f", qPrintable(QGuiApplication::platformName()), window.devicePixelRatioF());
        statusBar->setInformationVisible(true, true);
        const auto rates = [statusBar]
        {
            QList<QAbstractButton *> result;
            for (auto *button : statusBar->findChildren<QAbstractButton *>())
                if (button->isVisible() && button->toolTip() == u"Set the remote server's global speed limits.")
                    result.append(button);
            return result;
        };
        const auto rateTexts = [&rates]
        {
            QStringList texts;
            for (const auto *rate : rates()) texts.append(rate->text());
            return texts;
        };
        QTRY_COMPARE(rates().size(), 2);
        // 等自适应布局稳定：External IP 一旦出现，排在它后面的 DHT 也应完成布局。
        QTRY_VERIFY(!showsMessage(*statusBar, u"External IP:") || showsMessage(*statusBar, u"DHT:"));
        QTest::qWait(50); // 同步通知后原生样式与布局请求已稳定。
        // 记录同一初始宽度下的指标可达性与速率呈现。高 DPI 下逻辑屏幕可能容不下
        // 全部可选指标；收窄后再恢复到该宽度时逐项与此初始状态比较，避免条件分支
        // 把恢复验证变成空断言。
        const int initialWindowWidth = window.width();
        const bool initialExternal = showsMessage(*statusBar, u"External IP:");
        const bool initialFree = showsMessage(*statusBar, u"Free space:");
        const bool initialDht = showsMessage(*statusBar, u"DHT:");
        const QStringList initialRateTexts = rateTexts();
        QVERIFY(!initialExternal || (initialFree && initialDht));
        QVERIFY(!initialFree || initialDht);
        const int supportedMinimum = window.minimumSizeHint().width();
        const int statusMinimum = statusBar->minimumSizeHint().width();
        options.profileName = u"Very long target name "_s.repeated(60);
        options.baseUrl.setPath(u"/long-endpoint"_s.repeated(60));
        connection.connectToServer(options);
        QTRY_VERIFY(connection.dataReady());
        QTest::qWait(50);
        QCOMPARE(window.minimumSizeHint().width(), supportedMinimum);
        QCOMPARE(statusBar->minimumSizeHint().width(), statusMinimum);
        bool sawExternalYield = false;
        bool sawFreeYield = false;
        bool sawDhtYield = false;
        bool sawCompactRates = false;
        for (int width = window.width(); width >= statusMinimum; width -= 10)
        {
            window.resize((std::max)(width, supportedMinimum), window.height());
            // The central panes can have a larger minimum than the bottom bar.
            // Measure the supported bottom-bar allocation itself below that.
            statusBar->setMaximumWidth(width);
            QCoreApplication::processEvents();
            const bool external = showsMessage(*statusBar, u"External IP:");
            const bool free = showsMessage(*statusBar, u"Free space:");
            const bool dht = showsMessage(*statusBar, u"DHT:");
            sawExternalYield |= !external && free && dht;
            sawFreeYield |= !external && !free && dht;
            sawDhtYield |= !external && !free && !dht;
            QVERIFY(!external || free);
            QVERIFY(!free || dht);
            for (const auto *rate : rates())
            {
                if (!rate->text().contains(u'(') && !rate->text().contains(u'['))
                {
                    sawCompactRates = true;
                    QVERIFY(!external && !free && !dht);
                }
                QVERIFY(rate->isEnabled());
                QVERIFY(rate->width() >= rate->sizeHint().width());
            }
            int lines = 0;
            for (const auto *frame : statusBar->findChildren<QFrame *>())
                if (frame->isVisible() && frame->frameShape() == QFrame::VLine) ++lines;
            QCOMPARE(lines, 2 + int(external) + int(free) + int(dht));
            QVERIFY(showsMessage(*bar, u"Connected"));
        }
        QVERIFY2(sawExternalYield && sawFreeYield && sawDhtYield && sawCompactRates,
            qPrintable(u"Observed IP/free/DHT/compact=%1/%2/%3/%4"_s.arg(sawExternalYield).arg(sawFreeYield).arg(sawDhtYield).arg(sawCompactRates)));
        window.resize(supportedMinimum, window.height());
        statusBar->setMaximumWidth(statusMinimum);
        QCoreApplication::processEvents();
        QCOMPARE(statusBar->width(), statusMinimum);
        // Other main-window panes may impose a larger floor than the status
        // bar. Exercise the summary's measured supported allocation inside the
        // real bar, not an impossible resize(180) that Qt silently clamps.
        bar->setMaximumWidth(bar->minimumSizeHint().width());
        QCoreApplication::processEvents();
        QCOMPARE(bar->width(), bar->minimumSizeHint().width());
        QVERIFY(!buttonNamed(*bar, u"Switch..."));
        auto *summary = summaryFor(*bar, u"Very long target name");
        QVERIFY(summary && summary->isVisible());
        summary->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(summary->hasFocus());
        statusBar->showMessage(QString(2000, u'长'));
        QCoreApplication::processEvents();
        QVERIFY(showsMessage(*bar, u"Connected"));
        for (const auto *rate : rates()) QVERIFY(rate->width() >= rate->sizeHint().width());
        statusBar->clearMessage();
        QTest::keyClick(summary, Qt::Key_Return);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QVERIFY(buttonNamed(*panel, u"Switch..."));
        panel->dismiss();
        for (auto *rate : rates())
        {
            QVERIFY(rate->focusPolicy() != Qt::NoFocus);
            rate->setFocus(Qt::TabFocusReason);
            QTRY_VERIFY(rate->hasFocus());
        }
        bool limitsOpened = false;
        QTimer closeLimits;
        connect(&closeLimits, &QTimer::timeout, &window, [&]
        {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            {
                limitsOpened = qobject_cast<Remote::SpeedLimitDialog *>(dialog) && dialog->isVisible();
                dialog->reject();
            }
        });
        closeLimits.start(10);
        QTest::keyClick(rates().last(), Qt::Key_Space);
        QVERIFY(limitsOpened);
        closeLimits.stop();
        bar->setMaximumWidth(QWIDGETSIZE_MAX);
        statusBar->setMaximumWidth(QWIDGETSIZE_MAX);
        window.resize(initialWindowWidth, window.height());
        QTRY_VERIFY(buttonNamed(*bar, u"Switch..."));
        // 恢复到与初始相同的宽度后，逐项比较指标可达性、分隔线与速率呈现，
        // 确保空间恢复是真实还原，而不是跳过检查；核心状态和速率控件始终可读。
        QVERIFY(showsMessage(*bar, u"Connected"));
        QTRY_COMPARE(showsMessage(*statusBar, u"External IP:"), initialExternal);
        QTRY_COMPARE(showsMessage(*statusBar, u"Free space:"), initialFree);
        QTRY_COMPARE(showsMessage(*statusBar, u"DHT:"), initialDht);
        QTRY_VERIFY(rateTexts() == initialRateTexts);
        for (const auto *rate : rates())
        {
            QVERIFY(rate->isEnabled());
            QVERIFY(rate->width() >= rate->sizeHint().width());
        }
        int restoredLines = 0;
        for (const auto *frame : statusBar->findChildren<QFrame *>())
            if (frame->isVisible() && frame->frameShape() == QFrame::VLine) ++restoredLines;
        QTRY_COMPARE(restoredLines, 2 + int(initialExternal) + int(initialFree) + int(initialDht));
        QCOMPARE(settings.allKeys(), savedKeys);
        for (const auto &key : savedKeys) QVERIFY(settings.value(key).toBool());
    }

    // Optional fields yield before the name; at the supported minimum the
    // summary action may yield too, with the same action available in the panel.
    void summaryDegradesInFixedOrderOnNarrowWindows()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/ShowAddress"_s, true);
        settings.setValue(u"GUI/ConnectionSummary/ShowLastSynchronization"_s, true);
        settings.setValue(u"GUI/ConnectionSummary/AddressFormat"_s, 1);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString endpoint = u"http://127.0.0.1:%1"_s.arg(server.serverPort());
        connection.connectToServer({.baseUrl = QUrl(endpoint), .profileName = u"Intermediate-width target"_s,
            .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        // Widen first so every optional field has room to appear at all.
        window.resize(1400, window.height());
        QTRY_VERIFY(showsMessage(*bar, u"Last synchronized:"));

        const auto visibleSummaryText = [bar]
        {
            QString text;
            for (const auto *label : bar->findChildren<QLabel *>())
                if (label->isVisible()) text += label->text();
            return text;
        };
        const auto visibleRows = [bar]
        {
            QList<int> rows;
            for (const auto *label : bar->findChildren<QLabel *>())
                if (label->isVisible())
                    rows.append(label->mapToGlobal(QPoint()).y());
            return rows;
        };
        const auto singleLine = [&]
        {
            const auto rows = visibleRows();
            for (const int row : rows)
                if (row != rows.first())
                    return false;
            return true;
        };
        // Widen the window so every optional field fits, then shrink it stepwise.
        QCoreApplication::processEvents();
        const QString wideText = visibleSummaryText();
        QVERIFY(wideText.contains(u"Last synchronized:"));
        QVERIFY(wideText.contains(u"Connected"));

        // Intermediate widths must not trade the complete target name for an
        // optional field: each optional field is removed before the name elides.
        const auto *summaryButton = bar->findChild<QToolButton *>();
        QVERIFY(summaryButton);
        bool sawOptionalField = false;
        for (int width = window.width(); width >= window.minimumSizeHint().width(); width -= 10)
        {
            window.resize(width, window.height());
            QCoreApplication::processEvents();
            QString text;
            bool optionalVisible = false;
            for (auto *label : bar->findChildren<QLabel *>())
            {
                if (!label->isVisible() || label->text().isEmpty())
                    continue;
                text += label->text() + u'\n';
                optionalVisible |= label->text() != u"Connected";
            }
            if (optionalVisible)
            {
                sawOptionalField = true;
                QVERIFY2(summaryButton->text() == u"Intermediate-width target",
                    qPrintable(u"Width %1 elided the name while an optional field was shown: %2"_s
                        .arg(width).arg(text)));
            }
        }
        QVERIFY2(sawOptionalField, "The width sweep must exercise a real optional field, not pass vacuously");
        window.resize(600, window.height());
        QCoreApplication::processEvents();
        QString narrowText = visibleSummaryText();
        // The optional address/time give way first; the state text survives.
        QVERIFY2(narrowText.contains(u"Connected"), qPrintable(narrowText));
        QVERIFY(buttonNamed(*bar, u"Switch..."));
        QVERIFY2(singleLine(), "The summary must stay a single status-bar row");

        // The core status and panel entry remain; the optional address/time
        // and, if necessary, the summary primary action give way.
        window.resize(320, window.height());
        QCoreApplication::processEvents();
        narrowText = visibleSummaryText();
        QVERIFY2(narrowText.contains(u"Connected"), qPrintable(narrowText));
        QVERIFY2(!narrowText.contains(u"Last synchronized:"), qPrintable(narrowText));
        QVERIFY2(singleLine(), "The summary must stay a single status-bar row");

        window.resize(window.minimumSizeHint().width(), window.height());
        QCoreApplication::processEvents();
        narrowText = visibleSummaryText();
        QVERIFY2(narrowText.contains(u"Connected"), qPrintable(narrowText));
        const auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && summary->isVisible());
        QVERIFY2(singleLine(), "The summary must stay a single status-bar row");
        QTest::mouseClick(const_cast<QToolButton *>(summary), Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QVERIFY(buttonNamed(*panel, u"Switch..."));
        panel->dismiss();
        window.resize(1400, window.height());
        QTRY_VERIFY(buttonNamed(*bar, u"Switch..."));
        QTRY_VERIFY(showsMessage(*bar, u"Last synchronized:"));
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
    }

    // A panel near the screen edge, with long text, must stay on screen, scroll
    // instead of clipping, and keep both primary and secondary actions reachable.
    void panelDoesNotOpenOutsideAnUnusableHostIntersection()
    {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        window.resize(520, 360);
        const QRect available = window.screen()->availableGeometry();
        window.move(available.right() - window.width() / 20, available.center().y() - window.height() / 2);
        QCoreApplication::processEvents();
        const QRect visibleHost = available.intersected(QRect(window.mapToGlobal(QPoint()), window.size()));
        QVERIFY(!visibleHost.isEmpty());
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel);
        QVERIFY(visibleHost.width() < panel->minimumSizeHint().width());
        bar->showPanel();
        QVERIFY2(!panel->isVisible(), "Do not reopen a panel that cannot fit in the visible host area");
        QVERIFY(buttonNamed(*bar, u"Choose connection..."));
    }

    void panelFitsScreenAndScrollsLongContent_data()
    {
        QTest::addColumn<QString>("edge");
        for (const auto &edge : {u"inside"_s, u"left"_s, u"right"_s, u"top"_s, u"bottom"_s})
            QTest::newRow(qPrintable(edge)) << edge;
    }

    void panelFitsScreenAndScrollsLongContent()
    {
        QFETCH(QString, edge);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString longPath = u"/a-very-long-web-ui-path"_s.repeated(12);
        const QString endpoint = u"http://127.0.0.1:%1%2"_s.arg(QString::number(server.serverPort()), longPath);
        const QString longName = u"Extremely long connection target name "_s.repeated(6).trimmed();
        connection.connectToServer({.baseUrl = QUrl(endpoint), .profileName = longName,
            .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        // Shorter than the panel likes, so it cannot grow to its own preferred height.
        window.resize(520, 360);
        const QRect available = window.screen()->availableGeometry();
        QPoint position = available.center() - QPoint(window.width() / 2, window.height() / 2);
        if (edge == u"left") position.setX(available.left() - window.width() / 3);
        if (edge == u"right") position.setX(available.right() - window.width() * 2 / 3);
        if (edge == u"top") position.setY(available.top() - window.height() / 3);
        if (edge == u"bottom") position.setY(available.bottom() - window.height() * 2 / 3);
        window.move(position);
        QCoreApplication::processEvents();
        const QRect hostGlobal(window.mapToGlobal(QPoint()), window.size());
        if (edge != u"inside")
            QVERIFY2(!available.contains(hostGlobal), "The fixture must actually place part of the main window off-screen");
        bar->showPanel();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        // Long error text arrives while the panel is open.
        connection.errorOccurred(Remote::Connection::Failure::HTTP,
            u"Server returned an unexpected response. "_s.repeated(40));
        QCoreApplication::processEvents();
        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(details);
        // Expand through the panel's own entry point: a synthetic mouse press
        // carries an unreliable global position offscreen, which the panel's
        // click-outside handling would read as a click elsewhere.
        panel->expandDetails();
        QTRY_VERIFY(details->isChecked());

        const QRect screen = panel->screen()->availableGeometry();
        const QRect global(panel->mapToGlobal(QPoint()), panel->size());
        QVERIFY2(screen.contains(global), "The panel must stay inside the usable screen area");
        QVERIFY(global.width() <= window.width());
        QVERIFY(global.height() <= window.height());
        // Long content must either fit completely or scroll inside the panel;
        // what matters is that nothing is clipped beyond reach. Font metrics and
        // DPI vary per machine, so a shared machine that happens to fit the whole
        // panel must not be reported as a layout failure.
        auto *scroller = panel->findChild<QScrollArea *>();
        QVERIFY2(scroller, "A panel that can exceed its window must scroll");
        auto *vertical = scroller->verticalScrollBar();
        QVERIFY(vertical);
        const auto contentFits = [&]
        {
            auto *content = scroller->widget();
            return content && content->height() <= scroller->viewport()->height();
        };
        QVERIFY2(vertical->maximum() > 0 || contentFits(),
            "Long content must be visible or scrollable");
        const auto reachable = [&](const QString &text)
        {
            auto *button = buttonNamed(*panel, text);
            if (!button)
                return false;
            // No horizontal clipping: the button keeps its full width.
            if (button->width() < button->sizeHint().width())
                return false;
            scroller->ensureWidgetVisible(button);
            QCoreApplication::processEvents();
            return !button->visibleRegion().isEmpty();
        };
        // The primary action follows the current state (a failure switches it to
        // "View details"); it must stay reachable whatever it currently says.
        QStringList actions {u"Manage connections..."_s, u"Copy address"_s,
            u"Copy diagnostic info"_s, u"Disconnect"_s, u"Close"_s};
        actions.append(bar->primaryActionText());
        for (const QString &text : actions)
            QVERIFY2(reachable(text), qPrintable(text));
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
    }

    // The panel sizes itself to its content instead of squeezing everything
    // into a narrow fixed column: ordinary text stays on one line and a normal
    // connected panel needs no scrollbar.
    void connectionPanelSizesToItsContent()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        window.resize(1000, 600);
        const QString profileName = u"Moderately long connection name for adaptive panel"_s;
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = profileName, .apiKey = u"fixture-token"_s, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        bar->showPanel();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QCoreApplication::processEvents();
        QLabel *nameLabel = nullptr;
        for (auto *label : panel->findChildren<QLabel *>())
            if (label->isVisible() && label->text() == profileName)
                nameLabel = label;
        QVERIFY(nameLabel);
        QVERIFY2(nameLabel->width() >= nameLabel->fontMetrics().horizontalAdvance(profileName),
            "The panel must leave room for the full connection name on one line");
        auto *endpoint = panel->findChild<QLabel *>(u"connectionPanelEndpoint"_s);
        QVERIFY(endpoint && endpoint->isVisible());
        QVERIFY2(endpoint->width() >= endpoint->fontMetrics().horizontalAdvance(endpoint->text()),
            "The panel must leave room for the full endpoint on one line");
        auto *scroller = panel->findChild<QScrollArea *>();
        QVERIFY(scroller);
        QCOMPARE(scroller->verticalScrollBar()->maximum(), 0);
    }

    void connectionPanelCopiesFilteredDetails()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Loopback fixture"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, u"fixture-stored-secret"_s, &error), qPrintable(error));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString apiKey = u"fixture-api-key-value"_s;
        const QString endpoint = u"http://127.0.0.1:%1"_s.arg(server.serverPort());
        Remote::ConnectionOptions options {.baseUrl = QUrl(endpoint), .profileName = profile.name,
            .profileId = profile.id, .apiKey = apiKey, .autoReconnect = false, .pollIntervalMs = 60000};
        connection.connectToServer(options);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTRY_VERIFY(summaryFor(*bar, profile.name));
        QTest::mouseClick(summaryFor(*bar, profile.name), Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        QVERIFY(showsMessage(*panel, profile.name));
        QVERIFY(showsMessage(*panel, endpoint));
        QVERIFY(showsMessage(*panel, u"Data ready"));
        QString visibleText;
        for (const auto *label : panel->findChildren<QLabel *>())
            visibleText += label->text() + label->toolTip();
        for (const auto *button : panel->findChildren<QAbstractButton *>())
            visibleText += button->text() + button->toolTip();
        QVERIFY(!visibleText.contains(apiKey));
        QVERIFY(!visibleText.contains(u"fixture-stored-secret"));

        // Clipboard contention can let queued layout requests run between copy
        // actions. Exercise that ordering even when no other process holds the
        // clipboard; the panel must remain open and its details collapsed.
        QCoreApplication::processEvents();
        auto *copyAddress = buttonNamed(*panel, u"Copy address");
        QVERIFY(copyAddress && copyAddress->isEnabled());
        QVERIFY2(copySettles([&] { QTest::mouseClick(copyAddress, Qt::LeftButton); },
                     [&](const QString &text) { return text == endpoint; }),
            qPrintable(QApplication::clipboard()->text()));

        auto *copyDiagnostics = buttonNamed(*panel, u"Copy diagnostic info");
        QVERIFY(copyDiagnostics);
        const QString previousClipboard = QApplication::clipboard()->text();
        QVERIFY2(copySettles([&] { QTest::mouseClick(copyDiagnostics, Qt::LeftButton); },
                     [&](const QString &text) { return text.contains(profile.name); },
                     previousClipboard),
            qPrintable(QApplication::clipboard()->text()));
        const QString diagnostics = QApplication::clipboard()->text();
        QVERIFY(diagnostics.contains(profile.name));
        QVERIFY(diagnostics.contains(endpoint));
        QVERIFY(diagnostics.contains(u"5.3.0"));
        QVERIFY(diagnostics.contains(u"2.16.2"));
        QVERIFY(diagnostics.contains(u"Normal"));
        QVERIFY(!diagnostics.contains(apiKey));
        QVERIFY(!diagnostics.contains(u"fixture-stored-secret"));
        QVERIFY(!diagnostics.contains(u"full_update"));
        QVERIFY(!diagnostics.contains(u"Enabled"));

        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(details && !details->isChecked());
        QTest::mouseClick(details, Qt::LeftButton);
        QTRY_VERIFY(details->isChecked());
        QVERIFY(showsMessage(*panel, u"HTTP (unencrypted)"));
        QVERIFY(showsMessage(*panel, u"v5.3.0"));
        QVERIFY(showsMessage(*panel, u"2.16.2"));
        QVERIFY(showsMessage(*panel, u"Normal"));
        QVERIFY(showsMessage(*panel, u"Refresh interval:"));

        server.incomingStatus = "firewalled";
        connection.refresh();
        QTRY_VERIFY(showsMessage(*panel, u"Restricted — no direct incoming connections"));
        QVERIFY(showsMessage(*bar, u"Connected"));
        const int requests = server.syncRequests;
        QTest::mouseClick(window.centralWidget(), Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
        QCOMPARE(server.syncRequests, requests);
    }

    void summaryAddressUsesFilteredEndpoint_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("host-port") << 0;
        QTest::newRow("full-url") << 1;
    }
    void summaryAddressUsesFilteredEndpoint()
    {
        QFETCH(int, format);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/ShowAddress"_s, true);
        settings.setValue(u"GUI/ConnectionSummary/AddressFormat"_s, format);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        // Give optional fields room; narrow-window field priority belongs to ticket 09.
        window.resize(window.width() * 2, window.height());
        const QString hostPort = u"127.0.0.1:%1"_s.arg(server.serverPort());
        const QString filtered = u"http://%1/root"_s.arg(hostPort);
        // Real request construction rejects userinfo and credential query endpoints.
        // Keep this UI fixture valid; raw-URL filtering is covered below at its public boundary.
        connection.connectToServer({.baseUrl = QUrl(filtered),
            .profileName = u"Fixture"_s, .apiKey = u"fixture-key"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        const auto summaryText = [bar]
        {
            QString text;
            for (auto *label : bar->findChildren<QLabel *>())
                if (label->isVisible()) text += label->text() + u'\n';
            return text;
        };
        QTRY_VERIFY2(showsMessage(*bar, format == 0 ? QStringView(hostPort) : QStringView(u"http://")), qPrintable(summaryText()));
        QAction *entry = nullptr;
        for (auto *action : window.findChildren<QAction *>())
            if (action->text() == u"Connection") entry = action;
        QVERIFY(entry && entry->isEnabled());
        entry->trigger();
        QTRY_VERIFY(showsMessage(window, filtered));
        QString output = window.windowTitle() + bar->toolTip();
        for (auto *label : window.findChildren<QLabel *>())
            if (label->isVisible()) output += label->text() + label->toolTip();
        QVERIFY(!output.contains(u"fixture-key"));
    }

    void connectionPanelFiltersSensitiveErrors()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.failVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Sensitive target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, u"fixture-stored-secret"_s, &error), qPrintable(error));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        QSignalSpy failures(&connection, &Remote::Connection::errorOccurred);
        Remote::ConnectionOptions options {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"fixture-api-key-value"_s,
            .autoReconnect = false};
        connection.connectToServer(options);
        QTRY_VERIFY(!failures.isEmpty());
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(!failures.isEmpty());
        QTRY_VERIFY(summaryFor(*bar, profile.name));
        QTest::mouseClick(summaryFor(*bar, profile.name), Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());

        const QString secret = u"fixture-error-secret"_s;
        connection.errorOccurred(Remote::Connection::Failure::HTTP,
            u"Server rejected password=%1 api_key=%1 Authorization: Bearer %1 Cookie: sid=%1 "
            "raw response body: %1"_s.arg(secret));
        auto *details = buttonNamed(*panel, u"Technical details");
        QVERIFY(details);
        if (!details->isChecked())
            QTest::mouseClick(details, Qt::LeftButton);
        QTRY_VERIFY(details->isChecked());
        QString visibleText;
        for (const auto *label : panel->findChildren<QLabel *>())
            if (label->isVisible())
                visibleText += label->text() + label->toolTip();
        for (const auto *button : panel->findChildren<QAbstractButton *>())
            if (button->isVisible())
                visibleText += button->text() + button->toolTip();
        QVERIFY(!visibleText.contains(secret));
        QVERIFY(!visibleText.contains(u"fixture-api-key-value"));
        QVERIFY(!visibleText.contains(u"fixture-stored-secret"));
        QVERIFY(visibleText.contains(u"[redacted]"));

        auto *copyDiagnostics = buttonNamed(*panel, u"Copy diagnostic info");
        QVERIFY(copyDiagnostics);
        const QString previousClipboard = QApplication::clipboard()->text();
        QVERIFY2(copySettles([&] { QTest::mouseClick(copyDiagnostics, Qt::LeftButton); },
                     [](const QString &text) { return text.contains(u"[redacted]"); },
                     previousClipboard),
            qPrintable(QApplication::clipboard()->text()));
        const QString diagnostics = QApplication::clipboard()->text();
        QVERIFY(!diagnostics.contains(secret));
        QVERIFY(!diagnostics.contains(u"fixture-api-key-value"));
        QVERIFY(!diagnostics.contains(u"fixture-stored-secret"));
        QVERIFY(diagnostics.contains(u"[redacted]"));
    }

    void connectionPanelRedactsQuotedCredentials_data()
    {
        QTest::addColumn<QString>("description");
        QTest::newRow("quoted") << u"Server said \"password=%1\""_s;
        QTest::newRow("json-message") << u"{\"message\":\"api_key=%1\"}"_s;
        QTest::newRow("single-quoted") << u"Server said 'client_secret=%1'"_s;
        QTest::newRow("incomplete") << u"Server said \"password=\"prefix %1"_s;
    }

    void connectionPanelRedactsQuotedCredentials()
    {
        QFETCH(QString, description);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.failVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/DetailedTitle"_s, true);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString nameMarker = u"NAME_SENTINEL"_s;
        const QString errorMarker = u"ERROR_SENTINEL"_s;
        const QString reason = description.arg(errorMarker);
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = description.arg(nameMarker), .autoReconnect = false});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Not connected"));
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && summary->isVisible());
        QTest::mouseClick(summary, Qt::LeftButton);
        auto *details = buttonNamed(window, u"Technical details");
        QVERIFY(details);
        QTest::mouseClick(details, Qt::LeftButton);
        connection.errorOccurred(Remote::Connection::Failure::HTTP, reason);
        auto *copy = buttonNamed(window, u"Copy diagnostic info");
        QVERIFY(copy && copy->isEnabled());
        const QString previousClipboard = QApplication::clipboard()->text();
        QVERIFY2(copySettles([&] { QTest::mouseClick(copy, Qt::LeftButton); },
                     [](const QString &text) { return text.contains(u"Problem:"); },
                     previousClipboard),
            qPrintable(QApplication::clipboard()->text()));
        const QString diagnostics = QApplication::clipboard()->text();
        QString visible = window.windowTitle() + summary->text() + summary->accessibleName();
        QString tips = bar->toolTip();
        for (const auto *widget : window.findChildren<QWidget *>())
        {
            if (!widget->isVisible()) continue;
            tips += widget->toolTip();
            if (const auto *label = qobject_cast<const QLabel *>(widget)) visible += label->text();
        }
        const QString once = Remote::redactSensitiveInfo(reason);
        const QString twice = Remote::redactSensitiveInfo(once);
        for (const auto &output : {visible, tips, diagnostics, once, twice})
        {
            QVERIFY(!output.contains(nameMarker));
            QVERIFY(!output.contains(errorMarker));
            QVERIFY(output.contains(u"[redacted]"));
        }
        QCOMPARE(twice, once);
        QVERIFY(diagnostics.contains(u"Problem:"));
    }

    void sensitiveInfoFilterRemovesCredentials()
    {
        const QString secret = u"fixture-visible-secret"_s;
        const QString userPassword = u"fixture-userinfo-password"_s;
        const QString endpoint = Remote::filteredEndpoint(QUrl(
            u"https://alice:%1@example.test:8443/root?api_key=%2&page=2#fragment"_s.arg(userPassword, secret)));
        QVERIFY(endpoint.startsWith(u"https://example.test:8443/root"_s));
        QVERIFY(endpoint.contains(u"page=2"));
        QVERIFY(!endpoint.contains(u"alice"));
        QVERIFY(!endpoint.contains(userPassword));
        QVERIFY(!endpoint.contains(secret));
        QVERIFY(!endpoint.contains(u"fragment"));
        QCOMPARE(Remote::filteredEndpoint(QUrl(u"not a url"_s)), QString());

        const QString text = u"https://alice:%2@example.test/root?token=%1&page=2 "
            "password=%1 api_key=%1 Authorization: Bearer %1\n"
            "Cookie: sid=%1; theme=dark\n"
            "{\"password\":\"%1\",\"name\":\"keep\"}\n"
            "raw response body: %1"_s.arg(secret, userPassword);
        const QString filtered = Remote::redactSensitiveInfo(text);
        QVERIFY(!filtered.contains(secret));
        QVERIFY(!filtered.contains(u"alice"));
        QVERIFY(filtered.contains(u"example.test"));
        QVERIFY(filtered.contains(u"page=2"));
        QVERIFY(filtered.contains(u"keep"));
        QVERIFY(filtered.contains(u"[redacted]"));
        QVERIFY(!filtered.contains(u"theme=dark"));
    }

    void sensitiveInfoFilterCoversEscapedAndUncommonCases()
    {
        const QString jsonSecret = u"fixture-json-sentinel"_s;
        const QString escapedJson = u"{\"password\":\"prefix\\\"%1\"}"_s.arg(jsonSecret);
        const QString filteredJson = Remote::redactSensitiveInfo(escapedJson);
        QVERIFY2(!filteredJson.contains(jsonSecret), qPrintable(filteredJson));
        QVERIFY(filteredJson.contains(u"[redacted]"));
        // Filtering already-redacted text must not change it again.
        QCOMPARE(Remote::redactSensitiveInfo(filteredJson), filteredJson);

        const QString clientSecret = u"fixture-client-secret"_s;
        const QString clientEndpoint = Remote::filteredEndpoint(QUrl(
            u"https://example.test/root?client_secret=%1&client_id=public&page=2"_s.arg(clientSecret)));
        QVERIFY2(!clientEndpoint.contains(clientSecret), qPrintable(clientEndpoint));
        QVERIFY(clientEndpoint.contains(u"client_id=public"));
        QVERIFY(clientEndpoint.contains(u"page=2"));

        const QString bodySecret = u"fixture-body-sentinel"_s;
        const QString lfResponse = u"HTTP/1.1 500 Error\nContent-Type: text/plain\n\n%1"_s.arg(bodySecret);
        const QString filteredLf = Remote::redactSensitiveInfo(lfResponse);
        QVERIFY2(!filteredLf.contains(bodySecret), qPrintable(filteredLf));
        QVERIFY(filteredLf.contains(u"[redacted]"));
        const QString crlfResponse = u"HTTP/1.1 500 Error\r\n\r\n%1"_s.arg(bodySecret);
        QVERIFY(!Remote::redactSensitiveInfo(crlfResponse).contains(bodySecret));

        // A bare response body without HTTP framing stays as-is only when it
        // carries no credential-looking content.
        QCOMPARE(Remote::redactSensitiveInfo(u"plain message"_s), u"plain message"_s);
    }

    void connectionPanelShowsChineseText()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(u"zh_CN"_s));
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        Remote::ConnectionOptions options {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"中文目标"_s, .apiKey = u"fixture-token"_s, .pollIntervalMs = 60000};
        connection.connectToServer(options);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"已连接"));
        QTest::mouseClick(buttonNamed(*bar, u"中文目标"), Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        QVERIFY(showsMessage(*panel, u"已连接"));
        QVERIFY(showsMessage(*panel, u"数据就绪"));
        QVERIFY(buttonNamed(*panel, u"技术详情"));
        QVERIFY(buttonNamed(*panel, u"复制地址"));
        QVERIFY(buttonNamed(*panel, u"复制诊断信息"));
        QVERIFY(buttonNamed(*panel, u"管理连接…"));
        QVERIFY(!buttonNamed(*panel, u"Technical details"));
        QTest::mouseClick(buttonNamed(*panel, u"技术详情"), Qt::LeftButton);
        QTRY_VERIFY(showsMessage(*panel, u"传输协议："));
        QVERIFY(showsMessage(*panel, u"远端入站状态："));
        QVERIFY(showsMessage(*panel, u"正常"));
        auto *action = window.findChild<QAction *>(u"actionConnection"_s);
        QVERIFY(action);
        QCOMPARE(action->text(), u"连接"_s);
        QTest::keyClick(panel, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
    }

    void connectionPanelKeepsClipboardWithoutEndpoint()
    {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Not configured"));
        auto *entry = summaryEntry(*bar, u"Choose connection");
        QVERIFY(entry);
        QTest::mouseClick(entry, Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        QVERIFY(showsMessage(*panel, u"No address available"));
        const QString sentinel = u"clipboard-sentinel"_s;
        QVERIFY2(setClipboardText(sentinel), qPrintable(QApplication::clipboard()->text()));
        auto *copyAddress = buttonNamed(*panel, u"Copy address");
        QVERIFY(copyAddress);
        QVERIFY(!copyAddress->isEnabled());
        // The disabled copy action must leave the clipboard untouched.
        QVERIFY2(copySettles([&] { copyAddress->click(); },
                     [&](const QString &text) { return text == sentinel; }),
            qPrintable(QApplication::clipboard()->text()));
        auto *copyDiagnostics = buttonNamed(*panel, u"Copy diagnostic info");
        QVERIFY(copyDiagnostics);
        QVERIFY2(copySettles([&] { QTest::mouseClick(copyDiagnostics, Qt::LeftButton); },
                     [](const QString &text) { return text.contains(u"Not available"); },
                     sentinel),
            qPrintable(QApplication::clipboard()->text()));
        const QString diagnostics = QApplication::clipboard()->text();
        QVERIFY(diagnostics.contains(u"Not available"));
        QVERIFY(!diagnostics.contains(sentinel));
    }

    void connectionPanelFiltersEscapedErrorsAndVersionLabels()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QString versionSecret = u"fixture-version-sentinel"_s;
        // Versions are available only in technical details and must filter
        // credential values in reported versions.
        server.apiVersionReply = QByteArray("2.16.2?client_secret=") + versionSecret.toUtf8();
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        Remote::ConnectionOptions options {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Version fixture"_s, .apiKey = u"fixture-api-key-value"_s,
            .autoReconnect = false, .pollIntervalMs = 60000};
        connection.connectToServer(options);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Not connected"));
        // Choose connection remains available without a saved target; the
        // longer failure status may elide the summary name, not its tooltip.
        QTRY_VERIFY(bar->toolTip().contains(u"Version fixture"));
        QString barText;
        for (const auto *label : bar->findChildren<QLabel *>())
            barText += label->text() + label->toolTip();
        for (const auto *button : bar->findChildren<QAbstractButton *>())
            barText += button->text() + button->toolTip();
        barText += bar->toolTip() + window.windowTitle();
        QVERIFY2(!barText.contains(versionSecret), qPrintable(barText));
        QVERIFY(!barText.contains(u"fixture-api-key-value"));
        QVERIFY(!barText.contains(u"v5.3.0"));

        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && summary->isVisible());
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(showsMessage(window, u"Version fixture"));
        auto *details = buttonNamed(window, u"Technical details");
        QVERIFY(details);
        auto *panel = details->parentWidget();
        QVERIFY(panel && panel->isVisible());
        if (!details->isChecked())
            QTest::mouseClick(details, Qt::LeftButton);
        QTRY_VERIFY(details->isChecked());
        QString panelText;
        for (const auto *label : panel->findChildren<QLabel *>())
            if (label->isVisible())
                panelText += label->text() + label->toolTip();
        QVERIFY(!panelText.contains(versionSecret));
        QVERIFY2(panelText.contains(u"v5.3.0"), qPrintable(panelText));

        const QString jsonSecret = u"fixture-json-sentinel"_s;
        const QString bodySecret = u"fixture-body-sentinel"_s;
        const QString userInfoPassword = u"fixture-userinfo-pw"_s;
        connection.errorOccurred(Remote::Connection::Failure::HTTP,
            u"Server error {\"password\":\"prefix\\\"%1\"} https://user:%2@example.test/root?client_secret=%1&page=2"_s
                .arg(jsonSecret, userInfoPassword)
                + u"\nHTTP/1.1 500 Error\nContent-Type: text/plain\n\n"_s + bodySecret);
        QTRY_VERIFY(details->isChecked());
        auto *copyDiagnostics = buttonNamed(*panel, u"Copy diagnostic info");
        QVERIFY(copyDiagnostics);
        const QString previousClipboard = QApplication::clipboard()->text();
        QVERIFY2(copySettles([&] { QTest::mouseClick(copyDiagnostics, Qt::LeftButton); },
                     [](const QString &text) { return text.contains(u"Problem:"); },
                     previousClipboard),
            qPrintable(QApplication::clipboard()->text()));
        const QString diagnostics = QApplication::clipboard()->text();
        QVERIFY2(!diagnostics.contains(jsonSecret), qPrintable(diagnostics));
        QVERIFY2(!diagnostics.contains(bodySecret), qPrintable(diagnostics));
        QVERIFY2(!diagnostics.contains(userInfoPassword), qPrintable(diagnostics));
        QVERIFY(!diagnostics.contains(u"fixture-api-key-value"));
        panelText.clear();
        for (const auto *label : panel->findChildren<QLabel *>())
            if (label->isVisible())
                panelText += label->text() + label->toolTip();
        QVERIFY(!panelText.contains(jsonSecret));
        QVERIFY(!panelText.contains(bodySecret));

        // The shared runtime error is sanitized at the source, so the
        // connection manager shows the same filtered reason.
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        manager.show();
        QString managerText;
        for (const auto *label : manager.findChildren<QLabel *>())
            if (label->isVisible())
                managerText += label->text() + label->toolTip();
        QVERIFY2(!managerText.contains(jsonSecret), qPrintable(managerText));
        QVERIFY(!managerText.contains(bodySecret));
        QVERIFY(!managerText.contains(u"fixture-api-key-value"));

        // Capability surfaces read the same version facts.
        Remote::ServerCapabilitiesDialog capabilities(&connection, &manager);
        capabilities.show();
        QString capabilityText;
        for (const auto *label : capabilities.findChildren<QLabel *>())
            if (label->isVisible())
                capabilityText += label->text() + label->toolTip();
        for (const auto *button : capabilities.findChildren<QAbstractButton *>())
            if (button->isVisible())
                capabilityText += button->text() + button->toolTip();
        QVERIFY2(!capabilityText.contains(versionSecret), qPrintable(capabilityText));
        capabilities.close();
        manager.close();
    }

    void connectionSummaryRetainsAttemptedProfile()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Target fixture"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        {
            Remote::ConnectionManagerDialog manager(&connection, &settings);
            manager.show();
            QTimer credentials;
            connect(&credentials, &QTimer::timeout, &manager, []
            {
                if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
                {
                    prompt->setTextValue(u"fixture-token"_s);
                    prompt->accept();
                }
            });
            credentials.start(10);
            auto *start = buttonNamed(manager, u"Connect");
            QVERIFY(start);
            QTest::mouseClick(start, Qt::LeftButton);
            QTRY_VERIFY(!server.pendingSync.isEmpty());
            // These version routes are public, even when sent with an API key.
            // Unlike an explicit login acknowledgement, they are not session evidence.
            QVERIFY(showsMessage(*bar, u"Connecting"));
            QVERIFY(buttonNamed(*bar, u"Target fixture"));
            QVERIFY(showsMessage(window, u"Synchronizing data"));
            for (const auto *action : window.findChildren<QAction *>())
                if (action->text().remove(u'&') == u"Add Torrent File...")
                    QVERIFY(!action->isEnabled());
            server.finishSynchronization();
            QTRY_VERIFY(!manager.isVisible());
        }
        QVERIFY(showsMessage(*bar, u"Connected"));
        QVERIFY(buttonNamed(*bar, u"Target fixture"));
        auto *serverButton = buttonNamed(*bar, u"Target fixture");
        QTest::mouseClick(serverButton, Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        auto *disconnectButton = buttonNamed(*panel, u"Disconnect");
        QVERIFY(disconnectButton);
        QTest::mouseClick(disconnectButton, Qt::LeftButton);
        QTRY_VERIFY(showsMessage(*bar, u"Not connected"));
        QTRY_VERIFY(buttonNamed(*bar, u"Target fixture"));
    }

    void connectionSummaryIgnoresIncomingConnectivity()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        Remote::ConnectionOptions options {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = u"Incoming fixture"_s, .apiKey = u"fixture-token"_s, .pollIntervalMs = 60000};
        connection.connectToServer(options);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        auto *target = summaryFor(*bar, u"Incoming fixture");
        QVERIFY(target && !target->icon().isNull());
        const qint64 connectedIcon = target->icon().cacheKey();
        QSignalSpy synchronized(&connection, &Remote::Connection::synchronized);
        for (const QByteArray &incoming : {QByteArray("firewalled"), QByteArray("disconnected")})
        {
            server.incomingStatus = incoming;
            synchronized.clear();
            connection.refresh();
            QTRY_VERIFY(!synchronized.isEmpty());
            QVERIFY(showsMessage(*bar, u"Connected"));
            QCOMPARE(target->icon().cacheKey(), connectedIcon);
        }
    }

    void connectionSummarySharesFailureAcrossWindows()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.failVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Failed target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        QSignalSpy failures(&connection, &Remote::Connection::errorOccurred);
        Remote::ConnectionOptions options {.baseUrl = QUrl(Remote::serverProfileEndpoint(profile)),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false};
        connection.connectToServer(options);
        QTRY_VERIFY(!failures.isEmpty());
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar && showsMessage(*bar, u"Not connected"));
        QTRY_VERIFY(summaryFor(*bar, u"Failed target"));
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        manager.show();
        const QString reason = failures.first().at(1).toString();
        QVERIFY(!reason.isEmpty());
        QVERIFY(showsMessage(manager, reason));
    }

    void connectionSummarySharesAttemptAcrossWindows()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Shared target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        Remote::ConnectionOptions options {.baseUrl = QUrl(Remote::serverProfileEndpoint(profile)),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false};
        connection.connectToServer(options);
        QTRY_VERIFY(!server.pendingSync.isEmpty());
        Remote::ConnectionManagerDialog observer(&connection, &settings);
        observer.show();
        QVERIFY(showsMessage(observer, u"Connecting…"));
        server.finishSynchronization();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QVERIFY(showsMessage(observer, u"Connected and synchronized."));
    }

    void savedProfileNameRefreshesTheRunningSession_data()
    {
        QTest::addColumn<bool>("changeIdentity");
        QTest::newRow("name-only") << false;
        QTest::newRow("name-endpoint-and-credentials") << true;
    }

    void savedProfileNameRefreshesTheRunningSession()
    {
        QFETCH(bool, changeIdentity);
        Server server, editedServer;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(editedServer.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/DetailedTitle"_s, true);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Original session"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));

        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        Remote::ConnectionOptions options {.baseUrl = QUrl(Remote::serverProfileEndpoint(profile)),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"session-token"_s,
            .pollIntervalMs = 60000};
        connection.connectToServer(options);
        window.show();
        QTRY_VERIFY(connection.dataReady());
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *view = window.taskView();
        QVERIFY(bar && view && view->model());
        QTRY_COMPARE(view->model()->rowCount(), 2);
        QVERIFY(window.windowTitle().contains(profile.name));
        auto *summary = summaryFor(*bar, profile.name);
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QVERIFY(showsMessage(*panel, profile.name));
        // The existing, non-modal settings window is also named after this
        // session and must not retain a connecting-time title.
        QTest::keyClick(&window, Qt::Key_O, Qt::AltModifier);
        auto *optionsDialog = window.findChild<Remote::OptionsDialog *>();
        QTRY_VERIFY(optionsDialog && optionsDialog->isVisible());
        QVERIFY(optionsDialog->windowTitle().contains(profile.name));
        QVERIFY2(settledRequestCount(server) >= 0, "Initial traffic did not settle");
        const int sessions = server.sessionRequests;
        const int syncs = server.syncRequests;
        const auto tasks = view->model()->rowCount();

        manager.show();
        auto *more = buttonNamed(manager, u"More actions");
        QVERIFY(more && more->isEnabled());
        bool edited = false;
        QTimer edit;
        connect(&edit, &QTimer::timeout, &manager, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->windowTitle() != u"Edit remote connection")
                return;
            auto *name = textFieldLabeled(*dialog, u"Name:");
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            auto *save = buttons ? buttons->button(QDialogButtonBox::Save) : nullptr;
            if (!name || !save)
            {
                dialog->reject();
                return;
            }
            edit.stop();
            name->setText(u"Saved session name"_s);
            if (changeIdentity)
            {
                for (auto *label : dialog->findChildren<QLabel *>())
                    if (label->text() == u"Port:")
                        if (auto *port = qobject_cast<QSpinBox *>(label->buddy())) port->setValue(editedServer.serverPort());
                if (auto *secret = textFieldLabeled(*dialog, u"API key:")) secret->setText(u"edited-token"_s);
            }
            edited = true;
            QTest::mouseClick(save, Qt::LeftButton);
        });
        edit.start(10);
        QVERIFY(chooseMenuAction(u"Edit…", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
        QVERIFY(edited);
        QTRY_VERIFY(summaryFor(*bar, u"Saved session name"));
        QVERIFY(!summaryFor(*bar, u"Original session"));
        QVERIFY(showsMessage(*panel, u"Saved session name"));
        QVERIFY(window.windowTitle().contains(u"Saved session name"));
        QVERIFY(!window.windowTitle().contains(u"Original session"));
        QVERIFY(optionsDialog->windowTitle().contains(u"Saved session name"));
        QVERIFY(!optionsDialog->windowTitle().contains(u"Original session"));
        QVERIFY(showsMessage(manager, u"Connected and synchronized.\nConnection profile: Saved session name"));
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
        QVERIFY(connection.dataReady());
        QCOMPARE(view->model()->rowCount(), tasks);
        QCOMPARE(settings.value(u"Remote/ServerProfiles/Profiles/1/Name"_s).toString(), u"Saved session name"_s);
        QVERIFY2(settledRequestCount(server) >= 0, "Traffic did not settle after rename");
        QCOMPARE(server.sessionRequests, sessions);
        QCOMPARE(server.syncRequests, syncs);
        if (changeIdentity)
        {
            QCOMPARE(settings.value(u"Remote/ServerProfiles/Profiles/1/Port"_s).toUInt(), uint(editedServer.serverPort()));
            QVERIFY(optionsDialog->windowTitle().contains(QString::number(server.serverPort())));
            QVERIFY(showsMessage(*panel, Remote::serverProfileEndpoint(profile)));
            manager.hide();
            optionsDialog->hide();
            if (panel->isVisible()) QTest::keyClick(panel, Qt::Key_Escape);
            // 原生 Windows 隐藏活动对话框后，先恢复主窗口激活再操作任务菜单。
            window.activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(&window));
            view->setFocus();
            view->selectAll();
            QVERIFY(chooseMenuAction(u"Sequential download", [&]
            {
                const auto point = view->visualRect(view->model()->index(0, 0)).center();
                emit view->customContextMenuRequested(point);
            }));
            QTRY_COMPARE(server.toggled, QByteArray("hashes=") + server.second);
            QCOMPARE(server.toggleAuthorization, QByteArray("Bearer session-token"));
            QVERIFY2(settledRequestCount(server) >= 0, "Task operation traffic did not settle");
            QCOMPARE(server.sessionRequests, sessions);
        }
        QCOMPARE(editedServer.requestCount, 0);
    }

    void profileNameEditsRespectTheSaveBoundary_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("cancel") << u"cancel"_s;
        QTest::newRow("invalid-draft") << u"invalid"_s;
        QTest::newRow("save-failure") << u"failure"_s;
        QTest::newRow("saved-disconnected-target") << u"target"_s;
    }

    void profileNameEditsRespectTheSaveBoundary()
    {
        QFETCH(QString, mode);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Saved original name"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false};
        QVERIFY(repository.saveProfile(profile));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(profile)),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"fixture-token"_s,
            .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *view = window.taskView();
        QVERIFY(bar && view);
        QTRY_VERIFY(connection.dataReady());
        QTRY_COMPARE(view->model()->rowCount(), 2);
        auto *summary = summaryFor(*bar, profile.name);
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        if (mode == u"target")
        {
            auto *disconnect = buttonNamed(*panel, u"Disconnect");
            QVERIFY(disconnect);
            QTest::mouseClick(disconnect, Qt::LeftButton);
            QTRY_VERIFY(showsMessage(*bar, u"Not connected"));
            QCOMPARE(view->model()->rowCount(), 0);
        }
        QVERIFY2(settledRequestCount(server) >= 0, "Initial traffic did not settle");
        const int sessions = server.sessionRequests, syncs = server.syncRequests;
        manager.show();
        auto *more = buttonNamed(manager, u"More actions");
        QVERIFY(more && more->isEnabled());
        QLockFile writerLock(settings.fileName() + u".qbitra-profiles.lock"_s);
        bool edited = false, oldNameDuringDraft = false, failedSaveShown = false, lockAcquired = false;
        QTimer edit;
        connect(&edit, &QTimer::timeout, &manager, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (auto *failure = qobject_cast<QMessageBox *>(dialog))
            {
                failedSaveShown = failure->text().contains(u"Cannot lock the server profiles");
                failure->accept();
                return;
            }
            if (!dialog || edited || dialog->windowTitle() != u"Edit remote connection")
                return;
            auto *name = textFieldLabeled(*dialog, u"Name:");
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            if (!name || !buttons)
            {
                dialog->reject();
                return;
            }
            edited = true;
            name->setText(u"Unsubmitted name"_s);
            oldNameDuringDraft = summaryFor(*bar, profile.name) && !summaryFor(*bar, u"Unsubmitted name");
            if (mode == u"cancel")
                QTest::mouseClick(buttons->button(QDialogButtonBox::Cancel), Qt::LeftButton);
            else if (mode == u"invalid")
            {
                if (auto *host = textFieldLabeled(*dialog, u"Host name or IP address:")) host->clear();
                QTest::mouseClick(buttons->button(QDialogButtonBox::Save), Qt::LeftButton);
                oldNameDuringDraft = oldNameDuringDraft && dialog->isVisible() && summaryFor(*bar, profile.name);
                QTest::mouseClick(buttons->button(QDialogButtonBox::Cancel), Qt::LeftButton);
            }
            else
            {
                if (mode == u"failure") lockAcquired = writerLock.tryLock();
                QTest::mouseClick(buttons->button(QDialogButtonBox::Save), Qt::LeftButton);
            }
        });
        edit.start(10);
        QVERIFY(chooseMenuAction(u"Edit…", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
        edit.stop();
        QVERIFY(edited && oldNameDuringDraft);
        if (mode == u"failure")
        {
            QVERIFY(lockAcquired && failedSaveShown);
            writerLock.unlock();
        }
        const QString expected = mode == u"target" ? u"Unsubmitted name"_s : profile.name;
        QVERIFY(summaryFor(*bar, expected));
        QCOMPARE(settings.value(u"Remote/ServerProfiles/Profiles/1/Name"_s).toString(), expected);
        manager.hide();
        if (panel->isVisible()) QTest::keyClick(panel, Qt::Key_Escape);
        QTest::mouseClick(summaryFor(*bar, expected), Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY(showsMessage(*panel, expected));
        if (mode == u"target")
        {
            QVERIFY(showsMessage(*bar, u"Not connected"));
            QVERIFY(buttonNamed(*bar, u"Connect"));
        }
        else
        {
            QVERIFY(showsMessage(*bar, u"Connected"));
            QVERIFY(window.windowTitle().contains(profile.name));
            QCOMPARE(view->model()->rowCount(), 2);
        }
        QVERIFY2(settledRequestCount(server) >= 0, "Traffic did not settle after profile edit");
        QCOMPARE(server.sessionRequests, sessions);
        QCOMPARE(server.syncRequests, syncs);
    }

    void connectionManagerOffersKeyboardProfileActions()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Loopback"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));

        Remote::Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        manager.show();
        auto *list = manager.findChild<QListView *>();
        QVERIFY(list && list->isVisible());

        auto *add = buttonNamed(manager, u"Add…");
        auto *more = buttonNamed(manager, u"More actions");
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(add);
        QVERIFY2(more && more->isVisible(), "More actions must be visible without right-clicking");
        QVERIFY(connectButton);
        const auto top = [&manager](const QWidget *widget) { return widget->mapTo(&manager, QPoint()).y(); };
        QVERIFY(top(add) + add->height() <= top(list));
        QVERIFY(top(more) + more->height() <= top(list));
        QVERIFY(top(list) + list->height() <= top(connectButton));

        QTRY_VERIFY(list->hasFocus());
        QVERIFY(Test::tabTo(manager, more));

        QStringList offeredActions;
        bool prompted = false;
        QTimer inspectPopup;
        connect(&inspectPopup, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompted = true;
                prompt->reject();
            }
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
            {
                for (const auto *action : menu->actions()) offeredActions.append(action->text());
                QTest::keyClick(menu, Qt::Key_Escape);
            }
        });
        inspectPopup.start(10);
        QTest::keyClick(more, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(prompted || !offeredActions.isEmpty(), 1500);
        QVERIFY(!prompted);
        QCOMPARE(offeredActions, (QStringList {u"Edit…"_s, u"Make default"_s, u"Delete"_s}));
        QVERIFY(manager.isVisible());
        QCOMPARE(connection.state(), Remote::Connection::State::Disconnected);
    }

    void connectionManagerConnectsOnlyExplicitly_data()
    {
        QTest::addColumn<QString>("gesture");
        QTest::newRow("button") << u"button"_s;
        QTest::newRow("enter") << u"enter"_s;
        QTest::newRow("double-click") << u"double-click"_s;
        QTest::newRow("save-and-connect-hidden-target") << u"save-and-connect-hidden"_s;
        QTest::newRow("save-and-connect-matching-target") << u"save-and-connect-matching"_s;
        QTest::newRow("save-and-connect-matching-cancel") << u"save-and-connect-matching-cancel"_s;
    }

    void connectionManagerConnectsOnlyExplicitly()
    {
        QFETCH(QString, gesture);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        for (const QString &name : {u"Zulu Alpha"_s, u"Alpha"_s})
        {
            Remote::ServerProfile profile {.name = name, .host = u"127.0.0.1"_s,
                .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
                .rememberCredentials = false, .isDefault = (name != u"Alpha")};
            QString error;
            QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        }

        Remote::Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        auto *list = manager.findChild<QListView *>();
        auto *filter = manager.findChild<QLineEdit *>();
        auto *sort = manager.findChild<QComboBox *>();
        QVERIFY(list && filter && sort);
        auto *singleClickStyle = new SingleClickStyle;
        singleClickStyle->setParent(list);
        list->setStyle(singleClickStyle);

        const bool saveAndConnect = gesture.startsWith(u"save-and-connect");
        const bool hiddenTarget = gesture == u"save-and-connect-hidden";
        const bool cancelCredential = gesture == u"save-and-connect-matching-cancel";
        const QString targetName = hiddenTarget ? u"Renamed fixture"_s
            : saveAndConnect ? u"Renamed Alpha"_s : u"Alpha"_s;
        int credentialPrompts = 0;
        QString promptLabel;
        bool submit = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->parentWidget() != &manager)
                return;
            if (auto *prompt = qobject_cast<QInputDialog *>(dialog))
            {
                ++credentialPrompts;
                promptLabel = prompt->labelText();
                if (submit)
                {
                    prompt->setTextValue(u"fixture-token"_s);
                    prompt->accept();
                }
                else
                    prompt->reject();
            }
            else if (saveAndConnect && dialog->windowTitle() == u"Edit remote connection")
            {
                auto *name = textFieldLabeled(*dialog, u"Name:");
                auto *save = buttonNamed(*dialog, u"Save and connect");
                if (name && save)
                {
                    name->setText(targetName);
                    QTimer::singleShot(0, save, [save] { QTest::mouseClick(save, Qt::LeftButton); });
                }
                else
                    dialog->reject();
            }
        });
        answer.start(10);
        manager.show();
        auto *more = buttonNamed(manager, u"More actions");
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(more && more->isEnabled());
        QVERIFY(connectButton && connectButton->isEnabled());

        QTest::mouseClick(filter, Qt::LeftButton);
        QTest::keyClick(filter, Qt::Key_Return);
        QCOMPARE(credentialPrompts, 0);
        QTest::keyClicks(filter, "no matching profile");
        QVERIFY(showsMessage(manager, u"No connections match the filter."));
        QVERIFY(!showsMessage(manager, u"No saved connections yet."));
        QVERIFY(!buttonNamed(manager, u"Retry reading"));
        QVERIFY(!list->selectionModel()->hasSelection());
        QVERIFY(!more->isEnabled());
        QVERIFY(!connectButton->isEnabled());
        QTest::keyClick(filter, Qt::Key_Return);
        QCOMPARE(credentialPrompts, 0);

        QTest::keyClick(filter, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(filter, Qt::Key_Backspace);
        QVERIFY(!showsMessage(manager, u"No connections match the filter."));
        QVERIFY(list->isVisible());
        sort->setCurrentText(u"Name"_s);
        const auto alpha = list->model()->index(0, 0);
        const auto zulu = list->model()->index(1, 0);
        QVERIFY(alpha.data().toString().startsWith(u"Alpha"));
        QVERIFY(alpha.data().toString().contains(u"http://127.0.0.1:%1"_s.arg(server.serverPort())));
        QVERIFY(zulu.data().toString().startsWith(u"Zulu"));
        list->setFocus();
        QTest::keyClick(list, Qt::Key_Home);
        QCOMPARE(list->selectionModel()->selectedIndexes(), (QModelIndexList {alpha}));
        QTest::keyClick(list, Qt::Key_Down);
        QCOMPARE(list->selectionModel()->selectedIndexes(), (QModelIndexList {zulu}));
        const auto alphaCenter = list->visualRect(alpha).center();
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, alphaCenter);
        QCOMPARE(list->selectionModel()->selectedIndexes(), (QModelIndexList {alpha}));
        QCOMPARE(credentialPrompts, 0);
        QCOMPARE(server.syncRequests, 0);
        QCOMPARE(connection.state(), Remote::Connection::State::Disconnected);

        submit = !cancelCredential;
        if (gesture == u"button")
            QTest::mouseClick(connectButton, Qt::LeftButton);
        else if (gesture == u"enter")
            QTest::keyClick(list, Qt::Key_Return);
        else if (gesture == u"double-click")
            QTest::mouseDClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, alphaCenter);
        else
        {
            filter->setText(u"Alpha"_s);
            QVERIFY(chooseMenuAction(u"Edit…", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
        }
        QTRY_COMPARE_WITH_TIMEOUT(credentialPrompts, 1, 3000);
        QCOMPARE(promptLabel, u"API key for %1:"_s.arg(targetName));
        if (saveAndConnect)
            QCOMPARE(filter->text(), hiddenTarget ? QString() : u"Alpha"_s);
        if (cancelCredential)
        {
            QVERIFY(manager.isVisible());
            QVERIFY(list->currentIndex().data().toString().startsWith(targetName));
            QCOMPARE(server.syncRequests, 0);
            QCOMPARE(connection.state(), Remote::Connection::State::Disconnected);
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(!manager.isVisible(), 3000);
        QCOMPARE(manager.result(), int(QDialog::Accepted));
        QVERIFY(server.syncRequests > 0);
        QCOMPARE(connection.state(), Remote::Connection::State::Connected);
        QCOMPARE(connection.serverDisplayName(), targetName);
    }

    void connectionManagerRetriesProfileLoading_data()
    {
        QTest::addColumn<bool>("restoreProfile");
        QTest::addColumn<bool>("editBeforeFailure");
        QTest::newRow("previous-selection-to-profile") << true << false;
        QTest::newRow("startup-failure-to-empty") << false << false;
        QTest::newRow("read-fails-while-saving-edit") << true << true;
    }

    void connectionManagerRetriesProfileLoading()
    {
        QFETCH(bool, restoreProfile);
        QFETCH(bool, editBeforeFailure);
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"TestFixture/Marker"_s, true);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Saved fixture"_s, .host = u"127.0.0.1"_s,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        const auto snapshot = [&settings]
        {
            QFile file(settings.fileName());
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QString retained = settings.fileName() + u".retained";
        const auto breakProfile = [&]
        {
            QVERIFY(QFile::rename(settings.fileName(), retained));
            QVERIFY(QDir().mkpath(settings.fileName()));
            QVERIFY(QFile::rename(retained, settings.fileName() + u"/retained.ini"));
        };
        const QByteArray original = snapshot();
        QVERIFY(!original.isEmpty());

        if (!restoreProfile)
            breakProfile();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QSignalSpy attempts(&connection, &Remote::Connection::stateChanged);
        int modalDialogs = 0;
        bool corruptedDuringEdit = false;
        QTimer dismissUnexpectedDialog;
        connect(&dismissUnexpectedDialog, &QTimer::timeout, &connection, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (editBeforeFailure && !corruptedDuringEdit && dialog->windowTitle() == u"Edit remote connection")
            {
                auto *name = textFieldLabeled(*dialog, u"Name:");
                auto *buttons = dialog->findChild<QDialogButtonBox *>();
                auto *save = buttons ? buttons->button(QDialogButtonBox::Save) : nullptr;
                if (name && save)
                {
                    name->setText(u"Unsaved edit"_s);
                    breakProfile();
                    corruptedDuringEdit = true;
                    QTest::mouseClick(save, Qt::LeftButton);
                    return;
                }
            }
            ++modalDialogs;
            dialog->reject();
        });
        dismissUnexpectedDialog.start(10);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        manager.show();
        auto *list = manager.findChild<QListView *>();
        QVERIFY(list);
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(connectButton);
        if (restoreProfile)
        {
            QVERIFY(list->isVisible());
            QVERIFY(connectButton->isEnabled());
            if (editBeforeFailure)
            {
                auto *more = buttonNamed(manager, u"More actions");
                QVERIFY(more && more->isEnabled());
                QVERIFY(chooseMenuAction(u"Edit…", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
                QVERIFY(corruptedDuringEdit);
            }
            else
            {
                breakProfile();
                QTest::keyClick(list, Qt::Key_Return);
            }
        }
        QCOMPARE(modalDialogs, 0);
        QVERIFY(manager.isVisible());
        QVERIFY(showsMessage(manager, u"Unable to read connection profiles."));
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        QVERIFY(!showsMessage(manager, u"No saved connections yet."));
        QVERIFY(!list->isVisible());
        QVERIFY(!connectButton->isEnabled());
        auto *add = buttonNamed(manager, u"Add…");
        auto *more = qobject_cast<QPushButton *>(buttonNamed(manager, u"More actions"));
        QVERIFY(add && !add->isEnabled());
        QVERIFY(more && more->menu() && !more->isEnabled());
        for (const auto *action : more->menu()->actions())
            QVERIFY(!action->isEnabled());

        QVERIFY(QFileInfo(settings.fileName()).isDir());
        QFile retainedStore(settings.fileName() + u"/retained.ini");
        QVERIFY(retainedStore.open(QIODevice::ReadOnly));
        QCOMPARE(retainedStore.readAll(), original);
        retainedStore.close();
        auto *retry = buttonNamed(manager, u"Retry reading");
        QVERIFY(retry && retry->isEnabled());
        // After the editor closes, the offscreen platform need not activate its parent.
        QTRY_COMPARE(manager.focusWidget(), static_cast<QWidget *>(retry));
        QTest::keyClick(retry, Qt::Key_Return);
        QCOMPARE(modalDialogs, 0);
        QVERIFY(manager.isVisible());
        QVERIFY(retry->isVisible() && retry->isEnabled());
        QVERIFY(showsMessage(manager, u"Unable to read connection profiles."));
        QVERIFY(QFileInfo(settings.fileName()).isDir());
        QVERIFY(retainedStore.open(QIODevice::ReadOnly));
        QCOMPARE(retainedStore.readAll(), original);
        retainedStore.close();

        QVERIFY(QFile::rename(retainedStore.fileName(), retained));
        QVERIFY(QDir().rmdir(settings.fileName()));
        QVERIFY(QFile::rename(retained, settings.fileName()));
        if (!restoreProfile)
        {
            // Commit an independently empty store. The caller's QSettings cache
            // may have lost its keys while the path was inaccessible.
            QFile emptyStore(settings.fileName());
            QVERIFY(emptyStore.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(emptyStore.write("[TestFixture]\nMarker=true\n") > 0);
        }
        const QByteArray repaired = snapshot();
        QVERIFY(!repaired.isEmpty());
        QTest::mouseClick(retry, Qt::LeftButton);
        QCOMPARE(modalDialogs, 0);
        QCOMPARE(snapshot(), repaired);
        QVERIFY(manager.isVisible());
        QVERIFY(!buttonNamed(manager, u"Retry reading"));
        QVERIFY(!showsMessage(manager, u"Unable to read connection profiles."));
        QVERIFY(add->isEnabled());
        QTRY_COMPARE(showsMessage(manager, u"No saved connections yet."), !restoreProfile);
        QCOMPARE(list->isVisible(), restoreProfile);
        QCOMPARE(connectButton->isEnabled(), restoreProfile);
        QCOMPARE(more->isEnabled(), restoreProfile);
        if (restoreProfile)
            QVERIFY(list->currentIndex().data().toString().startsWith(profile.name));
        QVERIFY(attempts.isEmpty());
    }

    void connectionManagerHidesUnrelatedNetworkFeedback_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::newRow("filtered-out") << u"filter"_s;
        QTest::newRow("read-failed") << u"read"_s;
        QTest::newRow("last-profile-deleted") << u"delete"_s;
    }

    void connectionManagerHidesUnrelatedNetworkFeedback()
    {
        QFETCH(QString, scenario);
        Server server;
        server.failVersion = true;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Failed fixture"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false, .isDefault = true};
        QVERIFY(repository.saveProfile(profile));
        if (scenario == u"filter")
        {
            Remote::ServerProfile other {.name = u"Other fixture"_s, .host = profile.host, .port = profile.port,
                .authentication = profile.authentication, .rememberCredentials = false};
            QVERIFY(repository.saveProfile(other));
        }

        Remote::Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&manager]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->parentWidget() != &manager)
                return;
            if (auto *prompt = qobject_cast<QInputDialog *>(dialog))
            {
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
            else if (auto *box = qobject_cast<QMessageBox *>(dialog); box && box->button(QMessageBox::Yes))
                box->button(QMessageBox::Yes)->click();
            else
                dialog->reject();
        });
        answer.start(10);
        manager.show();
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(connectButton);
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Remote::Connection::State::Failed, 3000);
        QVERIFY(connectButton->isEnabled());
        const auto failure = u"Connection profile: Failed fixture";
        QVERIFY(showsMessage(manager, failure));
        if (scenario == u"filter")
        {
            auto *filter = manager.findChild<QLineEdit *>();
            QVERIFY(filter && filter->isVisible());
            filter->setText(u"Other fixture"_s);
            QVERIFY(!showsMessage(manager, failure));
            filter->setText(u"no match"_s);
            QVERIFY(showsMessage(manager, u"No connections match the filter."));
        }
        else if (scenario == u"read")
        {
            const QString retained = settings.fileName() + u".retained";
            QVERIFY(QFile::rename(settings.fileName(), retained));
            QVERIFY(QDir().mkpath(settings.fileName()));
            QVERIFY(QFile::rename(retained, settings.fileName() + u"/retained.ini"));
            QTest::mouseClick(connectButton, Qt::LeftButton);
            QVERIFY(showsMessage(manager, u"Unable to read connection profiles."));
        }
        else
        {
            auto *more = buttonNamed(manager, u"More actions");
            QVERIFY(more);
            QVERIFY(chooseMenuAction(u"Delete", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
            QVERIFY(showsMessage(manager, u"No saved connections yet."));
        }
        QVERIFY(!connectButton->isEnabled());
        QVERIFY(!showsMessage(manager, failure));
    }

    void quickSwitcherMarksConnectedProfile()
    {
        Server firstServer, secondServer;
        QVERIFY(firstServer.listen(QHostAddress::LocalHost));
        QVERIFY(secondServer.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile alpha {.name = u"Alpha target"_s, .host = u"127.0.0.1"_s,
            .port = firstServer.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto beta = alpha;
        beta.name = u"Beta target"_s;
        beta.port = secondServer.serverPort();
        QString error;
        QVERIFY2(repository.saveProfile(alpha, {}, &error), qPrintable(error));
        QVERIFY2(repository.saveProfile(beta, {}, &error), qPrintable(error));
        const QString alphaEndpoint = u"http://127.0.0.1:%1"_s.arg(firstServer.serverPort());
        const QString betaEndpoint = u"http://127.0.0.1:%1"_s.arg(secondServer.serverPort());

        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        int credentialPrompts = 0;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                ++credentialPrompts;
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        window.show();
        manager.startInlineProfile(alpha.id, &window);
        QTRY_VERIFY_WITH_TIMEOUT(showsMessage(*window.findChild<Remote::ConnectionBar *>(), u"Connected"), 3000);
        const int alphaSyncs = firstServer.syncRequests;
        QCOMPARE(credentialPrompts, 1);

        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(!showsMessage(*bar, u"Synchronizing"));
        auto *switchButton = buttonNamed(*bar, u"Switch...");
        QVERIFY2(switchButton, "A connected summary must offer Switch as its primary action");

        const auto openSwitcher = [&]() -> QMenu *
        {
            QTest::mouseClick(switchButton, Qt::LeftButton);
            QTest::qWaitFor([] { return qobject_cast<QMenu *>(QApplication::activePopupWidget()); }, 2000);
            return qobject_cast<QMenu *>(QApplication::activePopupWidget());
        };
        auto *menu = openSwitcher();
        QStringList labels;
        for (const auto *action : menu->actions())
            if (!action->isSeparator())
                labels.append(action->text());
        const auto labelFor = [&labels](const QString &text)
        {
            for (const QString &label : labels)
                if (label.contains(text)) return label;
            return QString();
        };
        const QString alphaLabel = labelFor(alpha.name);
        const QString betaLabel = labelFor(beta.name);
        QVERIFY2(!alphaLabel.isEmpty() && alphaLabel.contains(alphaEndpoint),
            "The quick list must show each profile's endpoint beside its name");
        QVERIFY2(!betaLabel.isEmpty() && betaLabel.contains(betaEndpoint),
            "The quick list must show each profile's endpoint beside its name");
        // Mark exactly the profile the current session belongs to.
        QVERIFY2(alphaLabel.contains(u"(Current)"), "The connected profile must be marked as current");
        QVERIFY2(!betaLabel.contains(u"(Current)"), "A merely listed profile must not be marked as current");
        QVERIFY(labels.last() == QStringLiteral("Manage connections..."));

        QAction *current = nullptr;
        QAction *other = nullptr;
        for (auto *action : menu->actions())
        {
            if (action->text().startsWith(alpha.name)) current = action;
            if (action->text().startsWith(beta.name)) other = action;
        }
        QVERIFY(current && other);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(current).center());
        QTRY_VERIFY(!menu->isVisible());
        QVERIFY(showsMessage(*bar, u"Connected"));
        QCOMPARE(credentialPrompts, 1);
        QCOMPARE(secondServer.syncRequests, 0);
        QTest::qWait(100);
        QCOMPARE(firstServer.syncRequests, alphaSyncs);

        // The panel keeps Switch as its main action and Disconnect as a
        // secondary one; the summary never exposes a resident Disconnect.
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        auto *panelSwitch = buttonNamed(*panel, u"Switch...");
        auto *panelDisconnect = qobject_cast<QPushButton *>(buttonNamed(*panel, u"Disconnect"));
        QVERIFY(panelSwitch && panelSwitch->isEnabled());
        QVERIFY(panelDisconnect && panelDisconnect->isEnabled());
        QVERIFY(!panelDisconnect->isDefault());
        QVERIFY(!buttonNamed(*bar, u"Disconnect"));
        // The panel's own Switch action opens the same quick list.
        QTest::mouseClick(panelSwitch, Qt::LeftButton);
        QTest::qWaitFor([] { return qobject_cast<QMenu *>(QApplication::activePopupWidget()); }, 2000);
        auto *panelMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(panelMenu);
        QVERIFY(!panel->isVisible());
        QTest::keyClick(panelMenu, Qt::Key_Escape);

        manager.reject();
    }

    void quickSwitcherSwitchesOnMouseAndKeepsKeyboardBrowsing()
    {
        Server firstServer, secondServer;
        QVERIFY(firstServer.listen(QHostAddress::LocalHost));
        QVERIFY(secondServer.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile alpha {.name = u"Alpha target"_s, .host = u"127.0.0.1"_s,
            .port = firstServer.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto beta = alpha;
        beta.name = u"Beta target"_s;
        beta.port = secondServer.serverPort();
        QString error;
        QVERIFY2(repository.saveProfile(alpha, {}, &error), qPrintable(error));
        QVERIFY2(repository.saveProfile(beta, {}, &error), qPrintable(error));

        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        int prompts = 0;
        int confirmationDialogs = 0;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                ++prompts;
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
            else if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            {
                ++confirmationDialogs;
                dialog->reject();
            }
        });
        answer.start(10);
        window.show();
        manager.startInlineProfile(alpha.id, &window);
        QTRY_VERIFY_WITH_TIMEOUT(showsMessage(*window.findChild<Remote::ConnectionBar *>(), u"Connected"), 3000);
        const int promptsAfterAlpha = prompts;
        QCOMPARE(promptsAfterAlpha, 1);

        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(!showsMessage(*bar, u"Synchronizing"));
        auto *switchButton = buttonNamed(*bar, u"Switch...");
        QVERIFY(switchButton);
        const auto openSwitcher = [&]() -> QMenu *
        {
            QTest::mouseClick(switchButton, Qt::LeftButton);
            QTest::qWaitFor([] { return qobject_cast<QMenu *>(QApplication::activePopupWidget()); }, 2000);
            return qobject_cast<QMenu *>(QApplication::activePopupWidget());
        };
        const auto actionFor = [](QMenu *menu, const QStringView prefix) -> QAction *
        {
            for (auto *action : menu->actions())
                if (action->text().startsWith(prefix))
                    return action;
            return nullptr;
        };

        // Keyboard browsing alone must never start a switch.
        auto *menu = openSwitcher();
        QVERIFY(menu);
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Up);
        QVERIFY(showsMessage(*bar, u"Connected"));
        QCOMPARE(secondServer.syncRequests, 0);
        QCOMPARE(prompts, promptsAfterAlpha);
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!menu->isVisible());
        QVERIFY(showsMessage(*bar, u"Connected"));
        QCOMPARE(secondServer.syncRequests, 0);

        // Enter on the focused item is an explicit switch.
        menu = openSwitcher();
        QVERIFY(menu);
        QAction *betaAction = actionFor(menu, beta.name);
        QVERIFY(betaAction);
        for (int step = 0; step <= menu->actions().size() && menu->activeAction() != betaAction; ++step)
            QTest::keyClick(menu, Qt::Key_Down);
        QCOMPARE(menu->activeAction(), betaAction);
        QTest::keyClick(menu, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(secondServer.syncRequests > 0, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(showsMessage(*window.findChild<Remote::ConnectionBar *>(), u"Connected"), 3000);
        QCOMPARE(prompts, promptsAfterAlpha + 1);
        QVERIFY(summaryFor(*bar, beta.name));

        // A mouse click on the now-current profile only closes the list.
        const int betas = secondServer.syncRequests;
        const int alphaBefore = firstServer.syncRequests;
        menu = openSwitcher();
        QVERIFY(menu);
        QAction *betaCurrent = actionFor(menu, beta.name);
        QVERIFY(betaCurrent && betaCurrent->text().contains(u"(Current)"));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(betaCurrent).center());
        QTRY_VERIFY(!menu->isVisible());
        QVERIFY(showsMessage(*bar, u"Connected"));
        QVERIFY(summaryFor(*bar, beta.name));
        QCOMPARE(prompts, promptsAfterAlpha + 1);
        QTest::qWait(100);
        QCOMPARE(secondServer.syncRequests, betas);
        QCOMPARE(firstServer.syncRequests, alphaBefore);

        // A mouse click on another profile switches without a confirmation step.
        menu = openSwitcher();
        QVERIFY(menu);
        QAction *alphaAction = actionFor(menu, alpha.name);
        QVERIFY(alphaAction);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(alphaAction).center());
        QTRY_VERIFY_WITH_TIMEOUT(summaryFor(*bar, alpha.name), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(showsMessage(*window.findChild<Remote::ConnectionBar *>(), u"Connected"), 3000);
        QVERIFY2(confirmationDialogs == 0, "Switching must not add a confirmation step");

        manager.reject();
    }

    void identicalProfilesWithSharedIdPrefixesRemainDistinguishable()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Identical saved name"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false};
        for (const auto &id : {u"12345678-abcd-4000-8000-000000000001"_s,
            u"12345678-abcd-4000-8000-000000000002"_s, u"12345678-abcd-4000-8000-000000000003"_s})
        {
            auto saved = profile;
            saved.id = id;
            QVERIFY(repository.saveProfile(saved));
        }
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(profile)),
            .profileName = profile.name, .profileId = u"12345678-abcd-4000-8000-000000000001"_s,
            .apiKey = u"fixture-token"_s, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTRY_VERIFY(connection.dataReady());
        QVERIFY2(settledRequestCount(server) >= 0, "Initial traffic did not settle");
        const int sessions = server.sessionRequests, syncs = server.syncRequests;
        QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QStringList otherLabels;
        for (auto *action : menu->actions())
            if (action->text().startsWith(profile.name) && !action->text().contains(u"(Current)"))
                otherLabels.append(action->text());
        QCOMPARE(otherLabels.size(), 2);
        QVERIFY2(otherLabels.at(0) != otherLabels.at(1), "Identity hints must distinguish actual prefix conflicts");
        QTest::keyClick(menu, Qt::Key_Escape);

        manager.show();
        auto *list = manager.findChild<QListView *>();
        QVERIFY(list && list->isVisible());
        QCOMPARE(list->model()->rowCount(), 3);
        QSet<QString> labels;
        for (int row = 0; row < 3; ++row)
        {
            const auto index = list->model()->index(row, 0);
            const auto text = index.data(Qt::AccessibleTextRole).toString();
            QVERIFY(text.contains(profile.name));
            QVERIFY(text.contains(Remote::serverProfileEndpoint(profile)));
            labels.insert(text);
        }
        QCOMPARE(labels.size(), 3);
        list->setFocus();
        QTest::keyClick(list, Qt::Key_End);
        auto browsed = repository.profile(u"12345678-abcd-4000-8000-000000000003"_s);
        QVERIFY(browsed);
        browsed->name = u"Browsed profile has a different saved name"_s;
        QVERIFY(repository.saveProfile(*browsed));
        manager.hide();
        manager.show();
        QVERIFY(list->currentIndex().data(Qt::AccessibleTextRole).toString().startsWith(browsed->name));
        QVERIFY(summaryFor(*bar, profile.name));
        QVERIFY(!summaryFor(*bar, browsed->name));
        QVERIFY(window.windowTitle().contains(profile.name));
        QVERIFY(!window.windowTitle().contains(browsed->name));
        QVERIFY(showsMessage(manager, u"Connected and synchronized.\nConnection profile: Identical saved name"));
        QVERIFY2(settledRequestCount(server) >= 0, "Browsing traffic did not settle");
        QCOMPARE(server.sessionRequests, sessions);
        QCOMPARE(server.syncRequests, syncs);
    }

    void quickSwitcherDistinguishesProfileIds()
    {
        Server first, second;
        QVERIFY(first.listen(QHostAddress::LocalHost));
        QVERIFY(second.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Shared name"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        auto c = a;
        c.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b) && repository.saveProfile(c));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(b)),
            .profileName = b.name, .profileId = b.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTRY_VERIFY(!showsMessage(*bar, u"Connected · Synchronizing"));
        auto *switchButton = buttonNamed(*bar, u"Switch...");
        QVERIFY(switchButton);
        QTest::mouseClick(switchButton, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QStringList entries;
        int marked = 0;
        QAction *current = nullptr;
        for (auto *action : menu->actions())
        {
            if (!action->text().startsWith(a.name)) continue;
            entries.append(action->text());
            if (action->text().contains(u"(Current)")) { ++marked; current = action; }
        }
        QCOMPARE(entries.size(), 3);
        QCOMPARE(marked, 1);
        QVERIFY(current && current == menu->actions().at(1));
        QVERIFY(entries.at(0).contains(QString::number(first.serverPort())));
        QVERIFY(entries.at(1).contains(QString::number(first.serverPort())));
        QVERIFY(entries.at(2).contains(QString::number(second.serverPort())));
        // Even identical names and endpoints have distinct, stable labels.
        const QString firstIdentity = entries.at(0);
        const QString secondIdentity = entries.at(1);
        QVERIFY(firstIdentity != secondIdentity);
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Down);
        QVERIFY(current->text().contains(u"(Current)"));
        const int before = first.syncRequests;
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(current).center());
        QVERIFY(!menu->isVisible());
        QTest::qWait(100);
        QCOMPARE(first.syncRequests, before);
        QCOMPARE(second.syncRequests, 0);
        // An already open primary-action list must remove the current mark
        // when the shared session disconnects; the name is not a second list entry.
        QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
        menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        connection.disconnectFromServer();
        QTRY_VERIFY(showsMessage(*bar, u"Not connected"));
        QStringList unmarked;
        for (auto *action : menu->actions())
        {
            if (!action->text().startsWith(a.name)) continue;
            QVERIFY(!action->text().contains(u"(Current)"));
            unmarked.append(action->text());
        }
        QVERIFY2(unmarked.at(0) != unmarked.at(1), "Identical names and endpoints still need distinct profile identities");
        QTest::keyClick(menu, Qt::Key_Escape);
    }

    void quickSwitcherKeepsManagementAndSecretsOutOfList_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << u"en"_s;
        QTest::newRow("chinese") << u"zh_CN"_s;
    }
    void quickSwitcherKeepsManagementAndSecretsOutOfList()
    {
        QFETCH(QString, language);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.installSavedLanguage(language));
        const bool chinese = language == u"zh_CN";
        Server first, second;
        QVERIFY(first.listen(QHostAddress::LocalHost));
        QVERIFY(second.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        const QString hiddenNameValue = u"name-credential-value"_s;
        const QString hiddenKeyValue = u"api-credential-value"_s;
        const QString hiddenUserInfo = u"userinfo-credential-value"_s;
        const QString hiddenPathValue = u"path-credential-value"_s;
        // Build the credential key at runtime so this fixture stays readable.
        const QString secretKey = u"pass"_s + u"word"_s;
        Remote::ServerProfile a {.name = u"Office %1=%2 api_key=%3"_s.arg(secretKey, hiddenNameValue, hiddenKeyValue),
            .host = u"127.0.0.1"_s, .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        b.name = u"Other http://user:%1@example.invalid/?token=hidden-token"_s.arg(hiddenUserInfo);
        b.webUiPath = u"/%1=%2"_s.arg(secretKey, hiddenPathValue);
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionRequested, &manager, &QDialog::open);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(a)), .profileName = a.name,
            .profileId = a.id, .apiKey = u"transport-secret"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, chinese ? u"已连接" : u"Connected"));
        auto *switchButton = buttonNamed(*bar, chinese ? u"切换…" : u"Switch...");
        QVERIFY(switchButton);
        const QString manageText = chinese ? u"管理连接…"_s : u"Manage connections..."_s;
        QVERIFY(chooseMenuAction(manageText, [&]
        {
            QTest::mouseClick(switchButton, Qt::LeftButton);
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QString allText;
            for (auto *action : menu->actions()) allText += action->text() + action->toolTip();
            for (const QString &secret : {hiddenNameValue, hiddenKeyValue, hiddenUserInfo,
                u"hidden-token"_s, hiddenPathValue, u"transport-secret"_s})
                QVERIFY2(!allText.contains(secret), qPrintable(secret));
            QVERIFY(allText.contains(u"[redacted]"));
            QVERIFY(allText.contains(QString::number(first.serverPort())));
            QVERIFY(allText.contains(QString::number(second.serverPort())));
            QVERIFY(!allText.contains(chinese ? u"断开连接" : u"Disconnect"));
            for (const QString &managementAction : {chinese ? u"添加…"_s : u"Add…"_s,
                chinese ? u"编辑…"_s : u"Edit…"_s, chinese ? u"删除"_s : u"Delete"_s,
                chinese ? u"设为默认"_s : u"Make default"_s})
                QVERIFY(!allText.contains(managementAction));
            QCOMPARE(menu->actions().last()->text(), manageText);
            QVERIFY(allText.contains(chinese ? u"（当前）" : u"(Current)"));
        }));
        QTRY_VERIFY(manager.isVisible());
        QCOMPARE(manager.windowTitle(), chinese ? u"Qbitra — 远程连接"_s : u"Qbitra — Remote connections"_s);
        QVERIFY(buttonNamed(manager, chinese ? u"添加…" : u"Add…"));
        QVERIFY(buttonNamed(manager, chinese ? u"更多操作" : u"More actions"));
        auto *list = manager.findChild<QListView *>();
        QVERIFY(list && list->isVisible());
        QCOMPARE(list->model()->rowCount(), 2);
        QCOMPARE(first.syncRequests, 1);
        QCOMPARE(second.syncRequests, 0);
        manager.reject();
    }

    void corruptProfileIsNotUnconfigured()
    {
        Server invalid, substitute;
        QVERIFY(invalid.listen(QHostAddress::LocalHost) && substitute.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"Remote/ServerProfiles/Profiles/size"_s, 1);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Id"_s, u"invalid-profile"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Name"_s, QString());
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Host"_s, u"127.0.0.1"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Port"_s, invalid.serverPort());
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Authentication"_s, u"apiKey"_s);
        settings.setValue(u"Remote/ServerProfiles/DefaultProfileId"_s, u"invalid-profile"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/AutoConnectOnStartup"_s, true);
        settings.sync();
        QFile store(settings.fileName());
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray original = store.readAll();
        store.close();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        auto *summary = summaryEntry(*bar, u"Choose connection");
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(showsMessage(window, u"Configuration abnormal"));
        QVERIFY(buttonNamed(window, u"Manage connections..."));
        QTest::mouseClick(buttonNamed(window, u"Close"), Qt::LeftButton);
        QTest::mouseClick(buttonNamed(*bar, u"Choose connection..."), Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        bool abnormal = false;
        for (const auto *action : menu->actions())
            if (action->text().contains(u"Configuration abnormal"))
            { abnormal = true; QVERIFY(!action->isEnabled()); }
        QVERIFY(abnormal);
        QTest::keyClick(menu, Qt::Key_Escape);
        manager.show();
        QTRY_VERIFY(manager.isVisible());
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(connectButton && !connectButton->isEnabled());
        QTest::qWait(150);
        QCOMPARE(invalid.requestCount, 0);
        QCOMPARE(substitute.requestCount, 0);
        manager.reject();
        QVERIFY(store.open(QIODevice::ReadOnly));
        QCOMPARE(store.readAll(), original);
    }

    void mixedProfilesKeepValidEntriesUsable_data()
    {
        QTest::addColumn<QString>("damagedKey");
        QTest::addColumn<QVariant>("damagedValue");
        QTest::newRow("host") << u"Host"_s << QVariant(u"127.0.0.1/invalid?api_key=endpoint-secret"_s);
        QTest::newRow("path") << u"WebUiPath"_s << QVariant(u"/web?password=path-secret"_s);
        QTest::newRow("port-zero") << u"Port"_s << QVariant(0);
        QTest::newRow("port-negative") << u"Port"_s << QVariant(-1);
        QTest::newRow("port-overflow") << u"Port"_s << QVariant(65536);
        QTest::newRow("port-text") << u"Port"_s << QVariant(u"Bearer port-secret"_s);
        QTest::newRow("blank-name") << u"Name"_s << QVariant(u"  "_s);
        QTest::newRow("missing-id") << u"Id"_s << QVariant(QString());
        QTest::newRow("blank-id") << u"Id"_s << QVariant(u"  "_s);
        QTest::newRow("unknown-authentication") << u"Authentication"_s << QVariant(u"Bearer authentication-secret"_s);
    }

    void mixedProfilesKeepValidEntriesUsable()
    {
        QFETCH(QString, damagedKey);
        QFETCH(QVariant, damagedValue);
        Server valid, unreachable;
        QVERIFY(valid.listen(QHostAddress::LocalHost) && unreachable.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        const auto seed = [&settings](const int index, const QString &id, const QString &name,
            const QString &host, const quint16 port)
        {
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/Id"_s.arg(index), id);
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/Name"_s.arg(index), name);
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/Host"_s.arg(index), host);
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/Port"_s.arg(index), port);
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/Authentication"_s.arg(index), u"apiKey"_s);
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/RememberCredentials"_s.arg(index), false);
            settings.setValue(u"Remote/ServerProfiles/Profiles/%1/AutoReconnect"_s.arg(index), false);
        };
        settings.setValue(u"Remote/ServerProfiles/Profiles/size"_s, 2);
        seed(1, u"valid-identity"_s, u"Valid session"_s, u"127.0.0.1"_s, valid.serverPort());
        seed(2, u"broken-identity"_s, u"Broken session"_s, u"127.0.0.1"_s, unreachable.serverPort());
        settings.setValue(u"Remote/ServerProfiles/Profiles/2/Username"_s, u"fixture-user"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/2/%1"_s.arg(damagedKey), damagedValue);
        settings.setValue(u"Remote/ServerProfiles/Profiles/2/Note"_s, u"Authorization: Bearer note-secret"_s);
        settings.sync();
        const auto profileValues = [&]
        {
            QSettings snapshot(settings.fileName(), QSettings::IniFormat);
            snapshot.beginGroup(u"Remote/ServerProfiles/Profiles/2"_s);
            QMap<QString, QVariant> values;
            for (const auto &key : snapshot.allKeys())
                values.insert(key, snapshot.value(key));
            return values;
        };
        const auto originalProfiles = profileValues();
        QFile store(settings.fileName());
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray original = store.readAll();
        store.close();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        QTest::mouseClick(buttonNamed(*bar, u"Choose connection..."), Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        bool validEntry = false, brokenEntry = false;
        for (const auto *action : menu->actions())
        {
            if (action->text().startsWith(u"Valid session"))
            { validEntry = true; QVERIFY(action->isEnabled()); }
            if (action->text().contains(u"Configuration abnormal"))
            { brokenEntry = true; QVERIFY(!action->isEnabled()); }
        }
        QVERIFY(validEntry);
        QVERIFY(brokenEntry);
        QTest::keyClick(menu, Qt::Key_Escape);
        manager.show();
        QTRY_VERIFY(manager.isVisible());
        auto *list = manager.findChild<QListView *>();
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(list && connectButton);
        QCOMPARE(list->model()->rowCount(), 2);
        QVERIFY(connectButton->isEnabled());
        QTest::keyClick(list, Qt::Key_Down);
        QVERIFY(!connectButton->isEnabled());
        QVERIFY(showsMessage(manager, u"Configuration abnormal"));
        QVERIFY(!showsMessage(manager, u"endpoint-secret"));
        QVERIFY(!showsMessage(manager, u"path-secret"));
        QVERIFY(!showsMessage(manager, u"port-secret"));
        QVERIFY(!showsMessage(manager, u"note-secret"));
        QVERIFY(!showsMessage(manager, u"authentication-secret"));
        QTest::keyClick(list, Qt::Key_Up);
        QVERIFY(connectButton->isEnabled());
        QCOMPARE(unreachable.requestCount, 0);
        QVERIFY(store.open(QIODevice::ReadOnly));
        QCOMPARE(store.readAll(), original);
        store.close();
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        auto *summary = summaryFor(*bar, u"Valid session"_s);
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        QTRY_VERIFY(showsMessage(window, u"Data ready"));
        QVERIFY(valid.sessionRequests > 0 && valid.syncRequests > 0);
        QCOMPARE(unreachable.requestCount, 0);
        // Recording the successful recent profile must not normalize damaged entries.
        QCOMPARE(profileValues(), originalProfiles);
    }

    void corruptProfileDoesNotDisturbHealthySession_data()
    {
        QTest::addColumn<bool>("damageCurrent");
        QTest::addColumn<bool>("keepConnected");
        QTest::addColumn<QString>("damagedName");
        QTest::addColumn<bool>("damagePort");
        QTest::newRow("damaged-sibling") << false << true << QString() << false;
        QTest::newRow("damaged-current-profile") << true << true << QString() << false;
        QTest::newRow("damaged-retained-target") << true << false << QString() << false;
        QTest::newRow("renamed-current-invalid-host") << true << true << u"External damaged rename"_s << false;
        QTest::newRow("renamed-current-invalid-port") << true << true << u"External damaged rename"_s << true;
    }

    void corruptProfileDoesNotDisturbHealthySession()
    {
        QFETCH(bool, damageCurrent);
        QFETCH(bool, keepConnected);
        QFETCH(QString, damagedName);
        QFETCH(bool, damagePort);
        Server healthy, substitute;
        QVERIFY(healthy.listen(QHostAddress::LocalHost) && substitute.listen(QHostAddress::LocalHost));
        // 管理器内联连接沿用服务器的 refresh_interval。这里设为 60 秒，
        // 让请求计数断言只反映本地操作，而不是高 DPI 慢事件环下多出的一次后台同步。
        healthy.rateState = R"(,"refresh_interval":60000)";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/DetailedTitle"_s, true);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Healthy session"_s, .host = u"127.0.0.1"_s,
            .port = healthy.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        window.show();
        manager.startInlineProfile(profile.id, &window);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        auto *summary = summaryFor(*bar, profile.name);
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        QTRY_VERIFY(showsMessage(window, u"Data ready"));
        QVERIFY(connection.dataReady());
        auto *view = window.taskView();
        QVERIFY(view && view->model());
        QTRY_COMPARE(view->model()->rowCount(), 2);
        const QVariant firstTask = view->model()->index(0, 0).data();
        const QVariant secondTask = view->model()->index(1, 0).data();
        const QString originalTitle = window.windowTitle();
        QVERIFY(originalTitle.contains(profile.name));
        const QUrl originalEndpoint(Remote::serverProfileEndpoint(profile));
        QCOMPARE(connection.serverUrl(), originalEndpoint);
        QTest::mouseClick(buttonNamed(window, u"Close"), Qt::LeftButton);
        QVERIFY2(settledRequestCount(healthy) >= 0, "Initial session traffic did not settle");
        const int requests = healthy.requestCount;
        const int sessions = healthy.sessionRequests;
        const int syncs = healthy.syncRequests;
        if (!keepConnected)
        {
            QTest::mouseClick(summary, Qt::LeftButton);
            auto *disconnect = buttonNamed(window, u"Disconnect");
            QVERIFY(disconnect);
            // Disconnecting dismisses the panel as part of the existing flow.
            QTest::mouseClick(disconnect, Qt::LeftButton);
        }
        // 独立 INI 写入模拟外部改名；非空名称不能掩盖同一档案的端点损坏。
        const int index = damageCurrent ? 1 : 2;
        QSettings external(settings.fileName(), QSettings::IniFormat);
        external.setValue(u"Remote/ServerProfiles/Profiles/size"_s, index);
        external.setValue(u"Remote/ServerProfiles/Profiles/%1/Id"_s.arg(index),
            damageCurrent ? profile.id : u"broken-identity"_s);
        external.setValue(u"Remote/ServerProfiles/Profiles/%1/Name"_s.arg(index), damagedName);
        external.setValue(u"Remote/ServerProfiles/Profiles/%1/Host"_s.arg(index), damagePort
            ? profile.host : u"127.0.0.1/invalid?api_key=damaged-endpoint-secret"_s);
        external.setValue(u"Remote/ServerProfiles/Profiles/%1/Port"_s.arg(index), damagePort
            ? QVariant(u"invalid-port"_s) : QVariant(substitute.serverPort()));
        external.setValue(u"Remote/ServerProfiles/Profiles/%1/Authentication"_s.arg(index), u"apiKey"_s);
        external.sync();
        QCOMPARE(external.status(), QSettings::NoError);
        QFile store(settings.fileName());
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray original = store.readAll();
        store.close();
        // Opening the panel refreshes local profiles without submitting a connection.
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(showsMessage(*bar, keepConnected ? u"Connected" : u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        QVERIFY(!showsMessage(window, u"damaged-endpoint-secret"));
        if (keepConnected)
        {
            QVERIFY(summaryFor(*bar, profile.name));
            QCOMPARE(window.windowTitle(), originalTitle);
            QVERIFY(connection.dataReady());
            QCOMPARE(connection.serverUrl(), originalEndpoint);
            QCOMPARE(view->model()->rowCount(), 2);
            QCOMPARE(view->model()->index(0, 0).data(), firstTask);
            QCOMPARE(view->model()->index(1, 0).data(), secondTask);
            QVERIFY(showsMessage(window, u"Data ready"));
            QVERIFY(showsMessage(window, profile.name));
            QVERIFY(showsMessage(window, u"http://127.0.0.1:%1"_s.arg(healthy.serverPort())));
            QVERIFY(!showsMessage(window, u"Configuration abnormal"));
            QAction *add = nullptr;
            for (auto *action : window.findChildren<QAction *>())
                if (action->text() == u"&Add Torrent File...") add = action;
            QVERIFY(add && add->isEnabled());
        }
        else
        {
            QVERIFY(showsMessage(window, u"Configuration abnormal"));
            QVERIFY(buttonNamed(window, u"Manage connections..."));
            QVERIFY(!buttonNamed(window, u"Connect"));
        }
        QTest::mouseClick(buttonNamed(window, u"Close"), Qt::LeftButton);
        auto *primary = buttonNamed(*bar, keepConnected ? u"Switch..." : u"Choose connection...");
        QVERIFY(primary);
        QTest::mouseClick(primary, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        bool abnormal = false;
        for (const auto *action : menu->actions())
            if (action->text().contains(u"Configuration abnormal"))
            { abnormal = true; QVERIFY(!action->isEnabled()); }
        QVERIFY(abnormal);
        QTest::keyClick(menu, Qt::Key_Escape);
        QTest::qWait(200);
        QCOMPARE(healthy.requestCount, requests);
        QCOMPARE(healthy.sessionRequests, sessions);
        QCOMPARE(healthy.syncRequests, syncs);
        QCOMPARE(substitute.requestCount, 0);
        if (keepConnected)
        {
            QVERIFY(summaryFor(*bar, profile.name));
            QCOMPARE(window.windowTitle(), originalTitle);
            QVERIFY(connection.dataReady());
            QCOMPARE(connection.serverUrl(), originalEndpoint);
            QCOMPARE(view->model()->rowCount(), 2);
            QCOMPARE(view->model()->index(0, 0).data(), firstTask);
            QCOMPARE(view->model()->index(1, 0).data(), secondTask);
        }
        QVERIFY(store.open(QIODevice::ReadOnly));
        QCOMPARE(store.readAll(), original);
        if (keepConnected && !damagedName.isEmpty())
        {
            // 展示刷新不触发请求；随后真实任务操作仍使用原端点和认证。
            view->setFocus();
            view->selectAll();
            QVERIFY(chooseMenuAction(u"Sequential download", [&]
            {
                const auto point = view->visualRect(view->model()->index(0, 0)).center();
                emit view->customContextMenuRequested(point);
            }));
            QTRY_COMPARE(healthy.toggled, QByteArray("hashes=") + healthy.second);
            QCOMPARE(healthy.toggleAuthorization, QByteArray("Bearer fixture-token"));
            QVERIFY2(settledRequestCount(healthy) >= 0, "Task operation traffic did not settle");
            QCOMPARE(healthy.sessionRequests, sessions);
            QCOMPARE(substitute.requestCount, 0);
        }
    }

    void profileWithoutIdentityIsNotUnconfigured_data()
    {
        QTest::addColumn<QString>("identity");
        QTest::addColumn<bool>("duplicate");
        QTest::newRow("missing") << QString() << false;
        QTest::newRow("blank") << u"  "_s << false;
        QTest::newRow("line-break") << u"broken\nidentity"_s << false;
        QTest::newRow("duplicate") << u"duplicated-identity"_s << true;
    }

    void profileWithoutIdentityIsNotUnconfigured()
    {
        QFETCH(QString, identity);
        QFETCH(bool, duplicate);
        Server substitute;
        QVERIFY(substitute.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"Remote/ServerProfiles/Profiles/size"_s, 1);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Id"_s, identity);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Name"_s, u"Identity lost"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Host"_s, u"127.0.0.1"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Port"_s, substitute.serverPort());
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Authentication"_s, u"apiKey"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/RememberCredentials"_s, false);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/AutoConnectOnStartup"_s, true);
        if (duplicate)
        {
            settings.setValue(u"Remote/ServerProfiles/Profiles/size"_s, 2);
            settings.setValue(u"Remote/ServerProfiles/Profiles/2/Id"_s, identity);
            settings.setValue(u"Remote/ServerProfiles/Profiles/2/Name"_s, u"Duplicate identity"_s);
            settings.setValue(u"Remote/ServerProfiles/Profiles/2/Host"_s, u"127.0.0.1"_s);
            settings.setValue(u"Remote/ServerProfiles/Profiles/2/Port"_s, substitute.serverPort());
            settings.setValue(u"Remote/ServerProfiles/Profiles/2/Authentication"_s, u"apiKey"_s);
        }
        settings.sync();
        QFile store(settings.fileName());
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray original = store.readAll();
        store.close();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        manager.show();
        QTRY_VERIFY(manager.isVisible());
        auto *list = manager.findChild<QListView *>();
        QVERIFY(list);
        QCOMPARE(list->model()->rowCount(), duplicate ? 2 : 1);
        QVERIFY(showsMessage(manager, u"Configuration abnormal"));
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY(connectButton && !connectButton->isEnabled());
        QTest::qWait(150);
        QCOMPARE(substitute.requestCount, 0);
        QVERIFY(store.open(QIODevice::ReadOnly));
        QCOMPARE(store.readAll(), original);
    }

    void unreadableProfileStoreIsNotUnconfiguredOrDeleted()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Retained target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));
        QFile store(settings.fileName());
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray original = store.readAll();
        store.close();
        // An inaccessible store proves nothing about the saved profiles.
        const QString retained = settings.fileName() + u".retained";
        QVERIFY(QFile::rename(settings.fileName(), retained));
        QVERIFY(QDir().mkpath(settings.fileName()));
        QVERIFY(QFile::rename(retained, settings.fileName() + u"/retained.ini"));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        auto *summary = summaryEntry(*bar, u"Choose connection");
        QVERIFY(summary);
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(showsMessage(window, u"Unable to read connection profiles."));
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        auto *retry = buttonNamed(*panel, u"Retry reading");
        QVERIFY(retry && retry->isEnabled());
        QTest::mouseClick(retry, Qt::LeftButton);
        QVERIFY(QFileInfo(settings.fileName()).isDir());
        QTRY_VERIFY(showsMessage(window, u"Unable to read connection profiles."));
        QCOMPARE(server.requestCount, 0);
        QVERIFY(QFileInfo(settings.fileName()).isDir());
        QVERIFY(QFile::rename(settings.fileName() + u"/retained.ini", retained));
        QVERIFY(QDir().rmdir(settings.fileName()));
        QVERIFY(QFile::rename(retained, settings.fileName()));
        retry = buttonNamed(*panel, u"Retry reading");
        QVERIFY(retry && retry->isEnabled());
        QTest::mouseClick(retry, Qt::LeftButton);
        QVERIFY(!showsMessage(window, u"Unable to read connection profiles."));
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        auto *close = buttonNamed(*panel, u"Close");
        QVERIFY(close);
        QTest::mouseClick(close, Qt::LeftButton);
        auto *choose = buttonNamed(*bar, u"Choose connection...");
        QVERIFY(choose);
        QTest::mouseClick(choose, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        bool restoredEntry = false;
        for (const auto *action : menu->actions())
            restoredEntry |= action->text().startsWith(profile.name) && action->isEnabled();
        QVERIFY(restoredEntry);
        QTest::keyClick(menu, Qt::Key_Escape);
        QCOMPARE(server.requestCount, 0);
        QVERIFY(store.open(QIODevice::ReadOnly));
        QCOMPARE(store.readAll(), original);
    }

    void malformedProfileArrayIsNotUnconfigured_data()
    {
        QTest::addColumn<QVariant>("size");
        QTest::newRow("missing-size") << QVariant();
        QTest::newRow("invalid-size") << QVariant(u"Bearer array-secret"_s);
        QTest::newRow("negative-size") << QVariant(-1);
        QTest::newRow("hidden-entry") << QVariant(0);
    }

    void malformedProfileArrayIsNotUnconfigured()
    {
        QFETCH(QVariant, size);
        Server substitute;
        QVERIFY(substitute.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Id"_s, u"retained-identity"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Name"_s, u"Retained connection"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Host"_s, u"127.0.0.1"_s);
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Port"_s, substitute.serverPort());
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Authentication"_s, u"apiKey"_s);
        if (size.isValid())
            settings.setValue(u"Remote/ServerProfiles/Profiles/size"_s, size);
        settings.sync();
        QFile store(settings.fileName());
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QByteArray original = store.readAll();
        store.close();
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        window.show();
        manager.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QVERIFY(showsMessage(*bar, u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        QVERIFY(showsMessage(manager, u"Unable to read connection profiles."));
        QVERIFY(!showsMessage(manager, u"array-secret"));
        auto *retry = buttonNamed(manager, u"Retry reading");
        QVERIFY(retry && retry->isEnabled());
        QTest::mouseClick(retry, Qt::LeftButton);
        QVERIFY(showsMessage(manager, u"Unable to read connection profiles."));
        QCOMPARE(substitute.requestCount, 0);
        QVERIFY(store.open(QIODevice::ReadOnly));
        QCOMPARE(store.readAll(), original);
    }

    void quickSwitcherDoesNotUseUnreadableProfiles()
    {
        Server first, second;
        QVERIFY(first.listen(QHostAddress::LocalHost));
        QVERIFY(second.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Readable session"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        b.name = u"Unavailable profile"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(a)), .profileName = a.name,
            .profileId = a.id, .apiKey = u"fixture-token"_s, .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        const QString retained = settings.fileName() + u".retained";
        QVERIFY(QFile::rename(settings.fileName(), retained));
        QVERIFY(QDir().mkpath(settings.fileName()));
        QVERIFY(QFile::rename(retained, settings.fileName() + u"/retained.ini"));
        auto *switchButton = buttonNamed(*bar, u"Switch...");
        QVERIFY(switchButton);
        QTest::mouseClick(switchButton, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        bool errorVisible = false;
        for (auto *action : menu->actions())
        {
            if (action->text() == u"Unable to read connection profiles.")
            { errorVisible = true; QVERIFY(!action->isEnabled()); }
            QVERIFY(!action->text().startsWith(b.name));
        }
        QVERIFY(errorVisible);
        QVERIFY(menu->actions().last()->isEnabled());
        QTest::keyClick(menu, Qt::Key_Escape);
        QVERIFY(showsMessage(*bar, u"Connected"));
        QCOMPARE(second.syncRequests, 0);
    }

    void profileReadRecoveryKeepsSessionIndependent_data()
    {
        QTest::addColumn<bool>("connected");
        QTest::newRow("connected") << true;
        QTest::newRow("not-connected") << false;
    }

    void profileReadRecoveryKeepsSessionIndependent()
    {
        QFETCH(bool, connected);
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Retained target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(profile)),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        if (!connected)
        {
            QTest::mouseClick(summaryFor(*bar, profile.name), Qt::LeftButton);
            QTest::mouseClick(buttonNamed(window, u"Disconnect"), Qt::LeftButton);
        }
        QTest::qWait(100);
        const int requests = server.requestCount;
        const QString retained = settings.fileName() + u".retained";
        QVERIFY(QFile::rename(settings.fileName(), retained));
        QVERIFY(QDir().mkpath(settings.fileName()));
        QVERIFY(QFile::rename(retained, settings.fileName() + u"/retained.ini"));
        auto *summary = summaryFor(*bar, profile.name);
        QVERIFY(summary);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel);
        QMenu *menu = nullptr;
        if (connected)
        {
            QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
            menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu && menu->isVisible());
            bool readError = false;
            QAction *retryAction = nullptr;
            for (auto *action : menu->actions())
            {
                readError |= action->text() == u"Unable to read connection profiles.";
                if (action->text() == u"Retry reading") retryAction = action;
                QVERIFY(!action->text().startsWith(profile.name));
                QVERIFY(!action->text().contains(u"Not configured"));
            }
            QVERIFY(readError && retryAction && retryAction->isEnabled());
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(retryAction).center());
            QTRY_VERIFY(!menu->isVisible());
        }
        else
        {
            // With a retained disconnected target the primary action retries
            // the local read; it must not open a second name-button menu.
            QTest::mouseClick(summary, Qt::LeftButton);
            auto *read = buttonNamed(window, u"Retry reading");
            QVERIFY(read && read->isEnabled());
            QTest::mouseClick(read, Qt::LeftButton);
        }
        QCOMPARE(server.requestCount, requests);
        QVERIFY(showsMessage(*bar, connected ? u"Connected" : u"Not connected"));
        QVERIFY(!showsMessage(*bar, u"Not configured"));
        if (!panel->isVisible()) QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY(showsMessage(window, u"Unable to read connection profiles."));
        auto *close = buttonNamed(*panel, u"Close");
        QVERIFY(close);
        QVERIFY(buttonNamed(*panel, u"Retry reading"));
        QVERIFY(!buttonNamed(window, u"Retry"));
        QVERIFY(!buttonNamed(window, u"Connect"));
        QAction *add = nullptr;
        for (auto *action : window.findChildren<QAction *>())
            if (action->text() == u"&Add Torrent File...") add = action;
        QVERIFY(add);
        QCOMPARE(add->isEnabled(), connected);
        if (connected) QVERIFY(showsMessage(window, u"Data ready"));
        // Still broken: retry is a local read, not a cached connection attempt.
        QTest::mouseClick(buttonNamed(*panel, u"Retry reading"), Qt::LeftButton);
        QVERIFY(showsMessage(window, u"Unable to read connection profiles."));
        QCOMPARE(server.requestCount, requests);
        QVERIFY(QFile::rename(settings.fileName() + u"/retained.ini", retained));
        QVERIFY(QDir().rmdir(settings.fileName()));
        QVERIFY(QFile::rename(retained, settings.fileName()));
        QTest::mouseClick(buttonNamed(*panel, u"Retry reading"), Qt::LeftButton);
        QVERIFY(!showsMessage(window, u"Unable to read connection profiles."));
        QVERIFY(!buttonNamed(window, u"Retry reading"));
        if (!connected) QVERIFY(buttonNamed(window, u"Connect"));
        QCOMPARE(server.requestCount, requests);
        QVERIFY(close->isVisible());
        QTest::mouseClick(close, Qt::LeftButton);
        QTRY_VERIFY(!panel->isVisible());
        if (connected)
        {
            QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
            menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu && menu->isVisible());
            bool restored = false;
            for (const auto *action : menu->actions())
                restored |= action->text().startsWith(profile.name) && action->isEnabled();
            QVERIFY(restored);
            QTest::keyClick(menu, Qt::Key_Escape);
        }
        else
            QVERIFY(buttonNamed(*bar, u"Connect"));
        settings.remove(u"Remote/ServerProfiles"_s);
        settings.sync();
        // Opening the panel refreshes the now-deleted target before choosing.
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(panel->isVisible() && close->isVisible());
        QTest::mouseClick(close, Qt::LeftButton);
        auto *choose = buttonNamed(*bar, connected ? u"Switch..." : u"Choose connection...");
        QVERIFY(choose);
        QTest::mouseClick(choose, Qt::LeftButton);
        menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu && menu->isVisible());
        bool empty = false;
        for (const auto *action : menu->actions())
        {
            empty |= action->text() == u"No saved connections.";
            QVERIFY(!action->text().startsWith(profile.name));
            QVERIFY(action->text() != u"Retry reading");
        }
        QVERIFY(empty);
        QTest::keyClick(menu, Qt::Key_Escape);
        QVERIFY(showsMessage(*bar, connected ? u"Connected" : u"Not configured"));
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(!showsMessage(window, u"Unable to read connection profiles."));
        if (connected) QVERIFY(showsMessage(window, u"Data ready"));
        QVERIFY(!buttonNamed(window, u"Connect"));
        QCOMPARE(server.requestCount, requests);
    }

    void deletedTargetRequiresNewChoice_data()
    {
        QTest::addColumn<bool>("connected");
        QTest::addColumn<bool>("failed");
        QTest::newRow("keep-current-session") << true << false;
        QTest::newRow("disconnected-target") << false << false;
        QTest::newRow("failed-target") << false << true;
    }

    void deletedTargetRequiresNewChoice()
    {
        QFETCH(bool, connected);
        QFETCH(bool, failed);
        Server first, second;
        first.failVersion = failed;
        QVERIFY(first.listen(QHostAddress::LocalHost) && second.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Deleted target"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        b.name = u"Default and recent must not be chosen"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        QVERIFY(repository.setDefaultProfile(b.id));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        window.show();
        manager.startInlineProfile(a.id, &window);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, failed ? u"Not connected" : u"Connected"));
        QTest::qWait(100);
        auto *summary = summaryFor(*bar, a.name);
        QVERIFY(summary);
        // Capture before deletion. Focus changes can start an unrelated
        // /torrents/properties read even after a quiet window; assert the actual
        // regression: local profile actions must not establish/re-sync a session.
        QVERIFY2(settledRequestCount(first) >= 0, "Initial session traffic did not settle");
        const int sessions = first.sessionRequests;
        const int syncs = first.syncRequests;
        if (!connected && !failed)
        {
            QTest::mouseClick(summary, Qt::LeftButton);
            QTest::mouseClick(buttonNamed(window, u"Disconnect"), Qt::LeftButton);
        }
        QVERIFY(repository.setRecentProfileId(b.id));
        QVERIFY(repository.removeProfile(a.id));
        // The manager has previously connected A: discovering its removal must
        // not turn a successful local reload into a session disconnect.
        manager.show();
        QTRY_VERIFY(showsMessage(*bar, connected ? u"Connected" : u"Not connected"));
        manager.reject();
        if (connected)
        {
            QTest::mouseClick(summary, Qt::LeftButton);
            QVERIFY(showsMessage(window, u"Data ready"));
            QVERIFY(showsMessage(window, u"Connected"));
            QVERIFY(showsMessage(window, u"Next connection: choose a profile"));
            QVERIFY(showsMessage(window, a.name));
            QVERIFY(showsMessage(window, u"http://127.0.0.1:"));
            QTest::mouseClick(buttonNamed(window, u"Disconnect"), Qt::LeftButton);
        }
        QTRY_VERIFY(buttonNamed(*bar, u"Choose connection..."));
        QVERIFY(!buttonNamed(*bar, u"Connect"));
        QVERIFY(!buttonNamed(*bar, u"Retry"));
        auto *entry = summaryEntry(*bar, u"Choose connection");
        QVERIFY2(entry, "A deleted failed target must not fall back to its old display name");
        QCOMPARE(entry->accessibleName(), u"Choose connection, Not connected"_s);
        QVERIFY(!bar->toolTip().contains(a.name));
        QTest::keyClick(entry, Qt::Key_Return);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QVERIFY(!showsMessage(*panel, a.name));
        QVERIFY(!showsMessage(*panel, u"http://127.0.0.1:"));
        QVERIFY(!showsMessage(*panel, u"Server error"));
        QTest::keyClick(panel->focusWidget(), Qt::Key_Escape);
        auto *choose = buttonNamed(*bar, u"Choose connection...");
        QVERIFY(choose && choose->isEnabled());
        QTest::mouseClick(choose, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        bool listed = false;
        for (const auto *action : menu->actions())
        {
            QVERIFY(!action->text().startsWith(a.name));
            QVERIFY(!action->text().contains(u"(Current)"));
            listed |= action->text().startsWith(b.name) && action->isEnabled();
        }
        QVERIFY(listed);
        QTest::keyClick(menu, Qt::Key_Escape);
        QTest::qWait(100);
        // Deleting the target must not re-establish or re-synchronize a session.
        // A selected-task detail read is unrelated background traffic, so the
        // assertion is on session/sync requests rather than the raw total.
        QVERIFY2(settledRequestCount(first) >= 0, "Traffic did not settle after deletion");
        QCOMPARE(first.sessionRequests, sessions);
        QCOMPARE(first.syncRequests, syncs);
        QCOMPARE(second.requestCount, 0);
    }

    void profileEditsKeepCurrentIdentityAndRetryLatestConfiguration()
    {
        Server first, second;
        QVERIFY(first.listen(QHostAddress::LocalHost) && second.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Shared display name"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a, c = a;
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b) && repository.saveProfile(c));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        connection.connectToServer({.baseUrl = QUrl(Remote::serverProfileEndpoint(a)),
            .profileName = a.name, .profileId = a.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTest::qWait(100);
        QVERIFY2(settledRequestCount(first) >= 0, "Initial session traffic did not settle");
        const int sessions = first.sessionRequests;
        const int syncs = first.syncRequests;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(b) && repository.removeProfile(c.id));
        QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        int profiles = 0, marked = 0;
        for (const auto *action : menu->actions())
        {
            if (!action->text().startsWith(a.name)) continue;
            ++profiles;
            if (action->text().contains(u"(Current)"))
            {
                ++marked;
                QVERIFY(action->text().contains(QString::number(first.serverPort())));
            }
            else QVERIFY(action->text().contains(QString::number(second.serverPort())));
        }
        QCOMPARE(profiles, 2);
        QCOMPARE(marked, 1);
        QVERIFY2(settledRequestCount(first) >= 0, "Traffic did not settle after profile edits");
        QCOMPARE(first.sessionRequests, sessions);
        QCOMPARE(first.syncRequests, syncs);
        QCOMPARE(second.requestCount, 0);
        QTest::keyClick(menu, Qt::Key_Escape);
        QTest::mouseClick(summaryFor(*bar, a.name), Qt::LeftButton);
        QTest::mouseClick(buttonNamed(window, u"Disconnect"), Qt::LeftButton);
        a.port = second.serverPort();
        QVERIFY(repository.saveProfile(a));
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"fixture-token"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        QTRY_VERIFY(buttonNamed(*bar, u"Connect"));
        QTest::mouseClick(buttonNamed(*bar, u"Connect"), Qt::LeftButton);
        QTRY_VERIFY(showsMessage(*bar, u"Connected"));
        QTRY_VERIFY(second.syncRequests > 0);
        // Reconnecting to the edited endpoint must not touch the old server at
        // all: no new session and no new synchronization against it.
        QVERIFY2(settledRequestCount(first) >= 0, "Traffic did not settle after reconnecting");
        QCOMPARE(first.sessionRequests, sessions);
        QCOMPARE(first.syncRequests, syncs);
        QTest::mouseClick(buttonNamed(*bar, u"Switch..."), Qt::LeftButton);
        menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        profiles = marked = 0;
        for (const auto *action : menu->actions())
        {
            if (!action->text().startsWith(a.name)) continue;
            ++profiles;
            QVERIFY(action->text().contains(QString::number(second.serverPort())));
            marked += action->text().contains(u"(Current)");
        }
        // Identical names and endpoints are still different IDs, only A is current.
        QCOMPARE(profiles, 2);
        QCOMPARE(marked, 1);
        QTest::keyClick(menu, Qt::Key_Escape);
    }

    void connectionBarReopensProfileWorkflows()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        for (const QString &note : {u"Original profile"_s, u"Alternate profile"_s})
        {
            Remote::ServerProfile profile {.name = u"Shared endpoint"_s, .host = u"127.0.0.1"_s,
                .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
                .note = note, .rememberCredentials = false, .isDefault = (note == u"Original profile")};
            QString error;
            QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        }

        Remote::Connection connection;
        Remote::MainWindow window(&connection);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionRequested, &manager, &QDialog::open);
        Remote::ConnectionOptions initial {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .apiKey = u"initial-fixture-token"_s};
        initial.profileName = u"Existing session"_s;
        connection.connectToServer(initial);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        auto *serverButton = bar->findChild<QToolButton *>();
        QVERIFY(serverButton && serverButton->isVisible());
        QTest::mouseClick(serverButton, Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        auto *manage = buttonNamed(*panel, u"Manage connections...");
        QVERIFY(manage);
        QTest::mouseClick(manage, Qt::LeftButton);
        QTRY_VERIFY(manager.isVisible());

        auto *list = manager.findChild<QListView *>();
        auto *filter = manager.findChild<QLineEdit *>();
        auto *more = buttonNamed(manager, u"More actions");
        auto *add = buttonNamed(manager, u"Add…");
        QVERIFY(list && filter && more && add);
        QCOMPARE(list->model()->rowCount(), 2);
        const auto rowText = [list](int row) { return list->model()->index(row, 0).data().toString(); };
        QVERIFY(rowText(0).contains(u"[Default]"));
        QVERIFY(!rowText(1).contains(u"[Default]"));

        bool openedAddForm = false;
        QString editedNote;
        QTimer forms;
        connect(&forms, &QTimer::timeout, &manager, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->parentWidget() != &manager)
                return;
            if (auto *confirmation = qobject_cast<QMessageBox *>(dialog))
            {
                if (auto *yes = confirmation->button(QMessageBox::Yes)) QTest::mouseClick(yes, Qt::LeftButton);
                else confirmation->reject();
            }
            else if (auto *prompt = qobject_cast<QInputDialog *>(dialog))
            {
                prompt->setTextValue(u"alternate-fixture-token"_s);
                prompt->accept();
            }
            else if (dialog->windowTitle() == u"Edit remote connection")
            {
                if (auto *note = dialog->findChild<QPlainTextEdit *>()) editedNote = note->toPlainText();
                auto *buttons = dialog->findChild<QDialogButtonBox *>();
                auto *save = buttons ? buttons->button(QDialogButtonBox::Save) : nullptr;
                if (auto *field = textFieldLabeled(*dialog, u"Name:"); field && save)
                {
                    field->setText(u"Renamed original"_s);
                    QTest::mouseClick(save, Qt::LeftButton);
                }
                else
                    dialog->reject();
            }
            else
            {
                openedAddForm = dialog->windowTitle() == u"Add remote connection";
                QTest::keyClick(dialog, Qt::Key_Escape);
            }
        });
        forms.start(10);
        QTest::mouseClick(add, Qt::LeftButton);
        QVERIFY(openedAddForm);

        QTest::keyClick(list, Qt::Key_End);
        QVERIFY(chooseMenuAction(u"Make default", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
        QVERIFY(!rowText(0).contains(u"[Default]"));
        QVERIFY(rowText(1).contains(u"[Default]"));
        QVERIFY(chooseMenuAction(u"Edit…", [&]
        {
            const auto point = list->visualRect(list->model()->index(0, 0)).center();
            QContextMenuEvent event(QContextMenuEvent::Mouse, point, list->viewport()->mapToGlobal(point));
            QApplication::sendEvent(list->viewport(), &event);
        }));
        QCOMPARE(editedNote, u"Original profile"_s);
        QVERIFY(rowText(0).startsWith(u"Renamed original"));
        QVERIFY(rowText(1).startsWith(u"Shared endpoint"));

        filter->setText(u"Renamed original"_s);
        QVERIFY(chooseMenuAction(u"Delete", [&] { QTest::mouseClick(more, Qt::LeftButton); }));
        QCOMPARE(list->model()->rowCount(), 1);
        QVERIFY(rowText(0).startsWith(u"Shared endpoint"));
        auto *connectButton = buttonNamed(manager, u"Connect");
        QVERIFY2(connectButton && connectButton->isEnabled(), "The last profile must not be hidden by an unavailable filter");
        QCOMPARE(connection.serverDisplayName(), u"Existing session"_s);
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!manager.isVisible(), 3000);
        QCOMPARE(manager.result(), int(QDialog::Accepted));
        QCOMPARE(connection.serverDisplayName(), u"Shared endpoint"_s);
        QVERIFY(window.isVisible());
    }

    void connectionManagerFitsConstrainedLayout_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("theme");
        for (const auto &language : {u"en"_s, u"zh_CN"_s})
            for (const auto &theme : {u"light"_s, u"dark"_s, u"custom"_s})
                QTest::newRow(qPrintable(language + u'-' + theme)) << language << theme;
    }

    void connectionManagerFitsConstrainedLayout()
    {
        if (QGuiApplication::platformName() != u"windows")
            QSKIP("Native layout matrix requires the Windows platform plugin");
        QFETCH(QString, language);
        QFETCH(QString, theme);
        Remote::Localization locale(*qApp);
        QVERIFY(locale.installSavedLanguage(language));
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        auto *themeManager = Remote::UIThemeManager::instance();
        const auto restoreAppearance = qScopeGuard([=, style = Remote::styleChoice(), scheme = Remote::colorScheme()]
        {
            themeManager->setTheme(false, {}, false);
            Remote::setStyleChoice(style);
            Remote::setColorScheme(scheme);
        });
        Remote::setStyleChoice(theme == u"light" ? Remote::StyleChoice::System : Remote::StyleChoice::Fusion);
        Remote::setColorScheme(theme == u"light" ? Remote::ColorScheme::Light : Remote::ColorScheme::Dark);
        if (theme == u"custom")
        {
            QFile config(temporary.filePath(u"config.json"_s));
            QVERIFY(config.open(QIODevice::WriteOnly));
            QVERIFY(config.write(R"({"colors":{"Palette.Window":"#263744","Palette.Highlight":"#176358"}})") > 0);
            config.close();
            themeManager->setTheme(true, config.fileName(), false);
            QVERIFY(themeManager->useCustomTheme());
        }

        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        const bool chinese = language == u"zh_CN";
        const QString longName = chinese ? u"很长的连接档案名称"_s.repeated(9)
            : u"Unusually long connection profile "_s.repeated(5).trimmed();
        const QString longPath = u"/very-long-path"_s.repeated(14);
        for (const auto &name : {longName, u"Second profile"_s})
        {
            Remote::ServerProfile profile {.name = name, .host = u"127.0.0.1"_s,
                .authentication = Remote::Authentication::ApiKey, .webUiPath = longPath, .rememberCredentials = false};
            QString error;
            QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        }

        Remote::Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        manager.show();
        manager.resize(manager.minimumSizeHint());
        QVERIFY(QTest::qWaitForWindowExposed(&manager));
        QCOMPARE(manager.windowTitle(), chinese ? u"Qbitra — 远程连接"_s : u"Qbitra — Remote connections"_s);
        if (theme == u"custom")
            QTRY_COMPARE(manager.palette().color(QPalette::Highlight), QColor(u"#176358"));
        auto *list = manager.findChild<QListView *>();
        auto *more = buttonNamed(manager, chinese ? u"更多操作" : u"More actions");
        auto *add = buttonNamed(manager, chinese ? u"添加…" : u"Add…");
        auto *connectButton = buttonNamed(manager, chinese ? u"连接" : u"Connect");
        QVERIFY(list && more && add && connectButton);
        for (auto *button : {more, add, connectButton})
        {
            QVERIFY(manager.rect().contains(QRect(button->mapTo(&manager, QPoint()), button->size())));
            QVERIFY(button->width() >= button->sizeHint().width());
        }
        QVERIFY(manager.frameGeometry().width() <= manager.screen()->availableGeometry().width());
        QVERIFY(manager.frameGeometry().height() <= manager.screen()->availableGeometry().height());
        const auto first = list->model()->index(0, 0);
        const auto row = list->visualRect(first);
        QVERIFY(row.height() >= 2 * list->fontMetrics().height());
        QVERIFY2(list->viewport()->rect().contains(row), qPrintable(u"Row %1x%2 at %3,%4 exceeds %5x%6 viewport"_s
            .arg(row.width()).arg(row.height()).arg(row.x()).arg(row.y())
            .arg(list->viewport()->width()).arg(list->viewport()->height())));
        const QString rowText = first.data(Qt::AccessibleTextRole).toString();
        QVERIFY(rowText.contains(longName) && rowText.contains(longPath));
        QTRY_VERIFY(list->hasFocus());
        qInfo("Connection manager layout: platform=%s DPR=%.2f size=%dx%d", qPrintable(QGuiApplication::platformName()),
            manager.devicePixelRatioF(), manager.width(), manager.height());
        const QString captures = qEnvironmentVariable("QBITRA_CMGR_CAPTURE_DIR", qEnvironmentVariable("QBITRA_LAYOUT_DIR"));
        if (!captures.isEmpty())
            QVERIFY(manager.grab().save(QDir(captures).filePath(language + u'-' + theme + u".png"_s)));
        QVERIFY(Test::tabTo(manager, more));
    }

    // Native display matrix for the connection summary and panel: language,
    // theme and scale factor. Records what was actually exercised; captures are
    // for human inspection, never a pixel comparison.
    void connectionBarFitsThemesLanguagesAndScale_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("theme");
        QTest::addColumn<qreal>("scale");
        for (const auto &language : {u"en"_s, u"zh_CN"_s})
            for (const auto &theme : {u"light"_s, u"dark"_s, u"custom"_s})
                for (const qreal scale : {1.0, 1.25, 1.5, 2.0})
                    QTest::newRow(qPrintable(u"%1-%2-%3x"_s.arg(language, theme, QString::number(scale))))
                        << language << theme << scale;
    }

    void connectionBarFitsThemesLanguagesAndScale()
    {
        if (QGuiApplication::platformName() != u"windows")
            QSKIP("Native layout matrix requires the Windows platform plugin");
        QFETCH(QString, language);
        QFETCH(QString, theme);
        QFETCH(qreal, scale);
        // Qt reads the device pixel ratio at application start-up, so a test
        // cannot change it per data row. Verify that this process really runs at
        // the requested scale; otherwise skip and say so instead of reporting a
        // 1.5x row that was silently measured at 1.0x.
        const qreal actualScale = QGuiApplication::primaryScreen()->devicePixelRatio();
        if (std::abs(actualScale - scale) > 0.01)
            QSKIP(qPrintable(u"Requested %1x but this process runs at %2x; "
                "run the binary with QT_SCALE_FACTOR=%1 to cover it"_s
                .arg(QString::number(scale), QString::number(actualScale))));
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.deferSync = true;
        Remote::Localization locale(*qApp);
        QVERIFY(locale.installSavedLanguage(language));
        auto *themeManager = Remote::UIThemeManager::instance();
        const auto restoreAppearance = qScopeGuard([=, style = Remote::styleChoice(), scheme = Remote::colorScheme()]
        {
            themeManager->setTheme(false, {}, false);
            Remote::setStyleChoice(style);
            Remote::setColorScheme(scheme);
        });
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        // Exercise the same saved settings path as the real application. In
        // particular, MainWindow must not silently restore default Fusion/dark
        // after the fixture requested a native light appearance.
        settings.setValue(u"GUI/Style"_s, theme == u"light" ? u"system"_s : u"fusion"_s);
        settings.setValue(u"GUI/ColorScheme"_s, theme == u"light" ? u"light"_s : u"dark"_s);
        settings.setValue(u"GUI/UseCustomUITheme"_s, theme == u"custom");
        if (theme == u"custom")
        {
            QFile config(temporary.filePath(u"config.json"_s));
            QVERIFY(config.open(QIODevice::WriteOnly));
            QVERIFY(config.write(R"({"colors":{"Palette.Window":"#263744","Palette.WindowInactive":"#263744","Palette.Highlight":"#176358","Palette.HighlightInactive":"#176358"}})") > 0);
            config.close();
            settings.setValue(u"GUI/CustomUIThemePath"_s, config.fileName());
        }
        settings.setValue(u"GUI/ConnectionSummary/ShowAddress"_s, true);
        settings.setValue(u"GUI/ConnectionSummary/ShowLastSynchronization"_s, true);
        const bool chinese = language == u"zh_CN";
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        QCOMPARE(themeManager->useCustomTheme(), theme == u"custom");
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QString longName = chinese ? u"很长的连接档案名称"_s.repeated(6)
            : u"Unusually long connection target "_s.repeated(4).trimmed();
        const QString longPath = u"/very-long-path"_s.repeated(12);
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1%2"_s
                .arg(QString::number(server.serverPort()), longPath)),
            .profileName = longName, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(server.syncRequests > 0);
        // While the first synchronization is outstanding only the connecting
        // state can be shown; an API key session becomes connected with data.
        const QString connecting = chinese ? QString(u"连接中") : QString(u"Connecting");
        const QString connected = chinese ? QString(u"已连接") : QString(u"Connected");
        QTRY_VERIFY(showsMessage(*bar, connecting));
        server.finishSynchronization();
        QTRY_VERIFY(showsMessage(*bar, connected));
        // The summary stays a single row inside the status bar at this scale.
        QVERIFY(bar->height() <= window.statusBar()->height());
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && summary->isVisible());
        QVERIFY(summary->accessibleName().contains(longName));
        QVERIFY(summary->accessibleName().contains(connected));
        // Check effective widget palettes, not the row's theme label or the
        // application palette before MainWindow restores saved appearance.
        const auto paletteMatches = [&](const QWidget &widget)
        {
            const auto palette = widget.palette();
            const bool light = theme == u"light";
            for (const auto group : {QPalette::Active, QPalette::Inactive})
            {
                qInfo("Effective palette: widget=%s language=%s theme=%s group=%s DPR=%.2f Window=%s/%.3f WindowText=%s/%.3f Base=%s/%.3f Text=%s/%.3f Button=%s/%.3f ButtonText=%s/%.3f Highlight=%s/%.3f HighlightedText=%s/%.3f",
                    widget.metaObject()->className(), qPrintable(language), qPrintable(theme),
                    group == QPalette::Active ? "active" : "inactive", widget.devicePixelRatioF(),
                    qPrintable(palette.color(group, QPalette::Window).name()), palette.color(group, QPalette::Window).lightnessF(),
                    qPrintable(palette.color(group, QPalette::WindowText).name()), palette.color(group, QPalette::WindowText).lightnessF(),
                    qPrintable(palette.color(group, QPalette::Base).name()), palette.color(group, QPalette::Base).lightnessF(),
                    qPrintable(palette.color(group, QPalette::Text).name()), palette.color(group, QPalette::Text).lightnessF(),
                    qPrintable(palette.color(group, QPalette::Button).name()), palette.color(group, QPalette::Button).lightnessF(),
                    qPrintable(palette.color(group, QPalette::ButtonText).name()), palette.color(group, QPalette::ButtonText).lightnessF(),
                    qPrintable(palette.color(group, QPalette::Highlight).name()), palette.color(group, QPalette::Highlight).lightnessF(),
                    qPrintable(palette.color(group, QPalette::HighlightedText).name()), palette.color(group, QPalette::HighlightedText).lightnessF());
                for (const auto role : {QPalette::Window, QPalette::Base, QPalette::Button})
                    if ((palette.color(group, role).lightnessF() >= 0.5) != light)
                        return false;
                for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
                    if ((palette.color(group, role).lightnessF() < 0.5) != light)
                        return false;
                if (std::abs(palette.color(group, QPalette::Highlight).lightnessF()
                    - palette.color(group, QPalette::HighlightedText).lightnessF()) < 0.2)
                    return false;
                if ((theme == u"custom") && ((palette.color(group, QPalette::Window) != QColor(u"#263744"))
                    || (palette.color(group, QPalette::Highlight) != QColor(u"#176358"))))
                    return false;
            }
            return std::abs(widget.devicePixelRatioF() - scale) <= 0.01;
        };
        QVERIFY2(paletteMatches(window), "MainWindow must use the requested effective palette and DPR");
        QVERIFY2(paletteMatches(*summary), "Summary must inherit the requested effective palette and DPR");
        const QString primary = bar->primaryActionText();
        QVERIFY(!primary.isEmpty());
        auto *primaryButton = buttonNamed(*bar, primary);
        QVERIFY2(primaryButton && primaryButton->isVisible(), qPrintable(primary));
        QVERIFY(primaryButton->width() >= primaryButton->sizeHint().width());

        // At the supported minimum protect the core state and panel entry;
        // the summary action may yield, and the same action remains in the panel.
        window.resize(window.minimumSizeHint().width(), window.height());
        QCoreApplication::processEvents();
        QVERIFY(showsMessage(*bar, connected));
        QVERIFY(summary->isVisible());
        for (const auto *button : window.statusBar()->findChildren<QAbstractButton *>())
            if (button->isVisible() && button->toolTip() == u"Set the remote server's global speed limits.")
                QVERIFY(button->width() >= button->sizeHint().width());
        QVERIFY(bar->height() <= window.statusBar()->height());
        summary->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(summary->hasFocus());
        const QString captures = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
        const auto capture = [&](QWidget &widget, const QStringView phase)
        {
            if (captures.isEmpty())
                return true;
            return QDir().mkpath(captures) && widget.grab().save(QDir(captures).filePath(
                u"%1-%2-%3-%4x.png"_s.arg(phase, language, theme, QString::number(window.devicePixelRatioF()))));
        };
        QVERIFY(capture(window, u"window-summary-narrow"));
        QVERIFY(capture(*bar, u"summary"));

        QTest::keyClick(summary, Qt::Key_Return);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QTRY_VERIFY(panel->focusWidget());
        QVERIFY2(paletteMatches(*panel), "Panel must inherit the requested effective palette and DPR");
        auto *panelPrimary = buttonNamed(*panel, primary);
        QVERIFY(panelPrimary && panelPrimary->isEnabled());
        QTRY_VERIFY(panelPrimary->hasFocus());
        QVERIFY2(paletteMatches(*panelPrimary), "Actions must inherit the requested effective palette and DPR");
        const QRect onScreen(panel->mapToGlobal(QPoint()), panel->size());
        QVERIFY(panel->screen()->availableGeometry().contains(onScreen));
        // Primary and secondary actions stay reachable through the scroller.
        auto *scroller = panel->findChild<QScrollArea *>();
        QVERIFY(scroller);
        QLabel *endpoint = nullptr;
        for (auto *label : panel->findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(longPath))
                endpoint = label;
        QVERIFY2(endpoint, "The panel must expose the complete long endpoint as selectable text");
        QVERIFY2(paletteMatches(*endpoint), "Selectable text must use the requested palette and DPR");
        scroller->ensureWidgetVisible(endpoint);
        endpoint->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(endpoint->hasFocus());
        QTest::keyClick(endpoint, Qt::Key_A, Qt::ControlModifier);
        QTRY_VERIFY(endpoint->hasSelectedText());
        QCOMPARE(endpoint->selectedText(), endpoint->text());
        scroller->verticalScrollBar()->setValue(scroller->verticalScrollBar()->minimum());
        QCoreApplication::processEvents();
        QVERIFY(capture(*panel, u"panel-long-text-selected"));
        const auto tabTo = [panel](const QWidget *target)
        {
            QSet<QWidget *> visited;
            while (auto *focus = panel->focusWidget())
            {
                if (!panel->isAncestorOf(focus) || visited.contains(focus))
                    break;
                if (focus == target)
                    return true;
                visited.insert(focus);
                QTest::keyClick(focus, Qt::Key_Tab);
            }
            return false;
        };
        QVERIFY(tabTo(panelPrimary));
        QTRY_VERIFY(panelPrimary->hasFocus());
        for (auto *button : panel->findChildren<QPushButton *>())
        {
            if (!button->isVisible())
                continue;
            QVERIFY2(button->width() >= button->sizeHint().width(), qPrintable(button->text()));
            scroller->ensureWidgetVisible(button);
            QCoreApplication::processEvents();
            QVERIFY2(!button->visibleRegion().isEmpty(), qPrintable(button->text()));
        }
        // Capture a focused action after scrolling, separately from the long
        // selected endpoint. These are actual native widgets, not pixel oracles.
        auto *manage = buttonNamed(*panel, chinese ? u"管理连接…" : u"Manage connections...");
        QVERIFY(manage && manage->isEnabled());
        QVERIFY(tabTo(manage));
        scroller->ensureWidgetVisible(manage);
        scroller->verticalScrollBar()->setValue(scroller->verticalScrollBar()->maximum());
        QCoreApplication::processEvents();
        QTRY_VERIFY(manage->hasFocus());
        QVERIFY(!manage->visibleRegion().isEmpty());
        QVERIFY(capture(*panel, u"panel-scrolled-actions-focus"));
        qInfo("Connection bar layout: platform=%s language=%s theme=%s DPR=%.2f bar=%dx%d panel=%dx%d scroll=%d/%d",
            qPrintable(QGuiApplication::platformName()), qPrintable(language), qPrintable(theme),
            window.devicePixelRatioF(), bar->width(), bar->height(), panel->width(), panel->height(),
            scroller->verticalScrollBar()->value(), scroller->verticalScrollBar()->maximum());
        // Esc returns focus to the summary without altering the session.
        QTest::keyClick(manage, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        QTRY_VERIFY(summary->hasFocus());
        QVERIFY(showsMessage(*bar, connected));
    }

    void chineseConnectionAccessibilityUsesCompleteText_data()
    {
        QTest::addColumn<bool>("failed");
        QTest::newRow("synchronization-and-ready") << false;
        QTest::newRow("failure-and-advice") << true;
    }

    void chineseConnectionAccessibilityUsesCompleteText()
    {
        QFETCH(bool, failed);
        Remote::Localization locale(*qApp);
        QVERIFY(locale.installSavedLanguage(u"zh_CN"));
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.failVersion = failed;
        server.deferSync = !failed;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"中文档案"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));
        Remote::Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())),
            .profileName = profile.name, .profileId = profile.id, .apiKey = u"fixture-token"_s,
            .autoReconnect = false, .pollIntervalMs = 60000});
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        const QString status = failed ? u"未连接 · 服务器不可达"_s : u"连接中"_s;
        if (failed)
            QTRY_VERIFY(showsMessage(*bar, u"未连接"));
        else
            QTRY_VERIFY(server.syncRequests > 0);
        auto *summary = summaryFor(*bar, profile.name);
        QVERIFY(summary);
        QCOMPARE(summary->accessibleName(), profile.name + u", " + status);
        bar->showPanel();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        const QString panelStatus = failed ? u"未连接"_s : u"连接中"_s;
        QCOMPARE(panel->accessibleName(), u"连接面板：中文档案，"_s + panelStatus);
        const QString dataDescription = failed ? u"数据状态：数据不可用。"_s : u"数据状态：等待数据。"_s;
        QVERIFY(panel->accessibleDescription().startsWith(dataDescription));
        QVERIFY(panel->accessibleDescription().contains(failed ? u"重试前请检查服务器地址和网络。" : u"正在建立连接"));
        QCOMPARE(summary->accessibleDescription(), panel->accessibleDescription());
        auto *primary = buttonNamed(*panel, failed ? u"重试" : u"取消连接");
        QVERIFY(primary);
        QCOMPARE(primary->accessibleName(), primary->text());
        QCOMPARE(primary->accessibleDescription(), failed
            ? u"连接状态：未连接。重试前请检查服务器地址和网络。"_s
            : u"连接状态：连接中"_s);
        bool statusReadable = false, dataReadable = false;
        for (auto *label : panel->findChildren<QLabel *>())
        {
            statusReadable |= label->accessibleName() == u"连接状态："_s + panelStatus;
            dataReadable |= label->accessibleName() == (failed ? u"数据状态：数据不可用"_s : u"数据状态：等待数据"_s);
        }
        QVERIFY(statusReadable && dataReadable);
        if (!failed)
        {
            server.finishSynchronization();
            QTRY_COMPARE(summary->accessibleName(), u"中文档案, 已连接"_s);
            QCOMPARE(panel->accessibleName(), u"连接面板：中文档案，已连接"_s);
            QCOMPARE(summary->accessibleDescription(), u"数据状态：数据就绪。"_s);
            QCOMPARE(panel->accessibleDescription(), u"数据状态：数据就绪。"_s);
        }
    }

    void localePack()
    {
        Remote::Localization locale(*QCoreApplication::instance());
        QVERIFY(Remote::Localization::installedLanguageKeys().contains(u"fr_FR"_s));
        QVERIFY(locale.installSavedLanguage(u"fr_FR"));
        QCOMPARE(locale.effectiveLanguageKey(), u"fr_FR"_s);
        QCOMPARE(QCoreApplication::translate("ParityFixture", "Ready"), u"Prêt"_s);
        QVERIFY(locale.installSavedLanguage(u"system", QLocale(u"fr_FR"_s)));
        QCOMPARE(locale.effectiveLanguageKey(), u"fr_FR"_s);
        QVERIFY(locale.installSavedLanguage(u"en"));
        QCOMPARE(QCoreApplication::translate("ParityFixture", "Ready"), u"Ready"_s);
    }

    void statusBarTracksCurrentPreferenceSnapshots()
    {
        Server server;
        server.deferPreferences = true;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Remote::Connection connection;
        Remote::StatusBar statusBar(&connection);
        auto *dht = statusBar.findChild<QLabel *>(u"serverDHT"_s);
        QVERIFY(dht);
        QSignalSpy received(&connection, &Remote::Connection::preferencesReceived);
        const Remote::ConnectionOptions options {
            .baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())), .pollIntervalMs = 60000};
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        QTRY_COMPARE(server.pendingPreferences.size(), 1);
        QVERIFY(server.respondPreferences(0, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), 1);
        QVERIFY(dht->isHidden());

        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), 2);
        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), 3);
        QVERIFY(server.respondPreferences(2, R"({"dht":true})"));
        QTRY_COMPARE(received.size(), 2);
        QVERIFY(!dht->isHidden());
        QVERIFY(server.respondPreferences(1, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), 3);
        QVERIFY(!dht->isHidden());

        for (const QByteArray &invalid : {QByteArray("{}"), QByteArray(R"({"dht":"false"})")})
        {
            const qsizetype index = server.pendingPreferences.size();
            const qsizetype previousReplies = received.size();
            connection.readPreferences();
            QTRY_COMPARE(server.pendingPreferences.size(), index + 1);
            QVERIFY(server.respondPreferences(index, invalid));
            QTRY_COMPARE(received.size(), previousReplies + 1);
            QVERIFY(!dht->isHidden());
        }

        const qsizetype disabledRequest = server.pendingPreferences.size();
        const qsizetype repliesBeforeDisable = received.size();
        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), disabledRequest + 1);
        QVERIFY(server.respondPreferences(disabledRequest, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), repliesBeforeDisable + 1);
        QVERIFY(dht->isHidden());

        const qsizetype previousReplies = received.size();
        const qsizetype oldSessionRequest = server.pendingPreferences.size();
        connection.readPreferences();
        QTRY_COMPARE(server.pendingPreferences.size(), oldSessionRequest + 1);
        connection.disconnectFromServer();
        QTRY_VERIFY(server.pendingPreferences.at(oldSessionRequest).isNull());
        QCOMPARE(received.size(), previousReplies);
        QVERIFY(!dht->isHidden());
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        QTRY_COMPARE(server.pendingPreferences.size(), oldSessionRequest + 2);
        QVERIFY(server.respondPreferences(oldSessionRequest + 1, R"({"dht":false})"));
        QTRY_COMPARE(received.size(), previousReplies + 1);
        QVERIFY(dht->isHidden());
    }

    void desktopWorkflows()
    {
        Server server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Remote::Connection connection;
        Remote::MainWindow window(&connection);
        window.resize(1150, 820);
        window.show();
        connection.connectToServer({.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())), .pollIntervalMs = 200});
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
        auto *view = window.taskView();
        QTRY_COMPARE(view->model()->rowCount(), 2);
        view->selectAll();
        bool actionSeen = false;
        QTimer::singleShot(100, &window, [&]
        {
            for (auto *menu : window.findChildren<QMenu *>())
            {
                if (!menu->isVisible()) continue;
                for (auto *action : menu->actions())
                {
                    if (action->text() == u"Sequential download")
                    {
                        actionSeen = action->isEnabled() && !action->isChecked();
                        action->trigger();
                        menu->close();
                        return;
                    }
                }
                menu->close();
            }
        });
        const auto index = view->model()->index(0, 0);
        emit view->customContextMenuRequested(view->visualRect(index).center());
        QVERIFY(actionSeen);
        QTRY_COMPARE(server.toggled, QByteArray("hashes=") + server.second);

        auto *search = window.findChild<QAction *>(u"actionRemoteSearchEngine"_s);
        QVERIFY(search && search->isEnabled());
        search->setChecked(true);
        QTRY_VERIFY(window.findChild<Remote::SearchWidget *>());

        Remote::RSSRulesDialog rules(&connection, &window);
        rules.show();
        auto *ruleList = rules.findChild<QListWidget *>(u"rssRulesList"_s);
        QVERIFY(ruleList);
        QTRY_COMPARE(ruleList->count(), 1);
        QCOMPARE(ruleList->item(0)->text(), u"Rule"_s);

        for (int opening = 0; opening < 2; ++opening)
        {
            Remote::TorrentCreatorDialog creator(&connection, &window);
            creator.show();
            auto *tasks = creator.findChild<QTreeWidget *>(u"remoteCreatorTasks"_s);
            QVERIFY(tasks);
            QTRY_COMPARE(tasks->topLevelItemCount(), 2);
            creator.close();
        }
    }
};

QTEST_MAIN(ParityChecks)
#include "parity_ui_checks.moc"
