// SPDX-License-Identifier: GPL-3.0-or-later

#include <functional>
#include <utility>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QNetworkProxy>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QProgressBar>
#include <QMessageBox>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QStatusBar>
#include <QSignalSpy>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTranslator>
#include <QUuid>

#include "dialogtestnavigation.h"
#include "remote/appearance.h"
#include "remote/connection.h"
#include "remote/connectionbar.h"
#include "remote/connectionpanel.h"
#include "remote/connectionmanagerdialog.h"
#include "remote/mainwindow.h"
#include "remote/optionsdialog.h"
#include "remote/uitememanager.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;

class FakeServer : public QTcpServer
{
public:
    bool failVersion = false;
    bool failSync = false;
    bool rejectAuthentication = false;
    bool requireLogin = false;
    bool rejectCredentials = false;
    bool expireSession = false;
    bool timeoutVersion = false;
    bool versionForbiddenUntilLogin = false;
    bool legacyApi = false;
    bool loggedIn = false;
    bool emptyLoginReply = false;
    QByteArray versionReply = "v5.3.0";
    QByteArray apiVersionReply = "2.16.2";
    QByteArray requiredLoginSecret;
    QByteArray requiredApiKey;
    int requestCount = 0;
    int syncRequestCount = 0;
    int taskPosts = 0;
    QByteArray syncBody = R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})";
    int versionRequests = 0;
    int syncDelayMs = 0;
    bool holdSync = false;
    bool holdTaskPosts = false;
    bool dropTaskPosts = false;
    FakeServer()
    {
        if (!listen(QHostAddress::LocalHost)) qFatal("Cannot listen on loopback");
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (hasPendingConnections())
            {
                auto *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]
                {
                    const auto input = socket->property("input").toByteArray() + socket->readAll();
                    socket->setProperty("input", input);
                    const auto headerEnd = input.indexOf("\r\n\r\n");
                    if ((headerEnd < 0) || socket->property("handled").toBool()) return;
                    int length = 0;
                    for (const auto &header : input.first(headerEnd).split('\n'))
                        if (header.toLower().startsWith("content-length:")) length = header.sliced(15).trimmed().toInt();
                    if (input.size() < headerEnd + 4 + length) return;
                    socket->setProperty("handled", true);
                    const auto path = input.split(' ').value(1).split('?').first();
                    ++requestCount;
                    // The legacy WebUI family exposes its own version, login
                    // and synchronization routes; only the v2 family uses the
                    // /api/v2 prefix. A legacy server answers the v2 version
                    // probe with 404 so the client falls back, exactly as a
                    // real pre-4.1 server does.
                    const bool v2Family = !legacyApi;
                    const bool version = v2Family ? path == "/api/v2/app/version" : path == "/version/qbittorrent";
                    if (version) ++versionRequests;
                    const bool sync = v2Family ? path == "/api/v2/sync/maindata" : path == "/sync/maindata";
                    if (sync)
                        ++syncRequestCount;
                    const bool login = v2Family ? path == "/api/v2/auth/login" : path == "/login";
                    if (input.startsWith("POST ") && !login) ++taskPosts;
                    if ((version && failVersion) || (sync && failSync))
                    {
                        socket->abort();
                        return;
                    }
                    if (version && timeoutVersion)
                        return;
                    // A write the server may have executed without replying.
                    if (input.startsWith("POST ") && !login && (dropTaskPosts || holdTaskPosts))
                    {
                        if (dropTaskPosts)
                            socket->abort();
                        else
                            m_heldTaskPosts.append(QPointer(socket));
                        return;
                    }
                    const bool rejectedLogin = login && (rejectCredentials || (!requiredLoginSecret.isEmpty()
                        && !input.sliced(headerEnd + 4, length).split('&').contains("password=" + requiredLoginSecret)));
                    if (login && versionForbiddenUntilLogin && !rejectedLogin)
                        loggedIn = true;
                    QByteArray body;
                    QByteArray status = "200 OK";
                    if (rejectedLogin)
                        body = "Fails.";
                    else if (legacyApi && path == "/api/v2/app/version")
                    {
                        status = "404 Not Found";
                        body = "Not Found";
                    }
                    else if (sync && expireSession)
                    {
                        status = "401 Unauthorized";
                        body = "Unauthorized";
                    }
                    else if (versionForbiddenUntilLogin && version && !loggedIn)
                    {
                        status = "403 Forbidden";
                        body = "Forbidden";
                    }
                    else if ((requireLogin && (version || sync) && !input.contains("Authorization: Bearer"))
                        || (version && !requiredApiKey.isEmpty() && !input.contains("Authorization: Bearer " + requiredApiKey + "\r\n")))
                    {
                        status = "401 Unauthorized";
                        body = "Unauthorized";
                    }
                    else if (login && emptyLoginReply) status = "204 No Content";
                    else if (version) body = legacyApi ? "v3.3.12" : "v5.3.0";
                    else if (v2Family && path == "/api/v2/app/webapiVersion") body = "2.16.2";
                    else if (!v2Family && path == "/version/api") body = "15";
                    else if (sync) body = syncBody;
                    else body = "Ok.";
                    if (rejectAuthentication)
                        status = "403 Forbidden";
                    const auto respond = [socket, status, body]
                    {
                        socket->write("HTTP/1.1 " + status + "\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                        socket->disconnectFromHost();
                    };
                    if (sync && holdSync)
                        m_pendingSyncResponse = [guard = QPointer(socket), respond]
                        {
                            if (guard && (guard->state() == QAbstractSocket::ConnectedState))
                                respond();
                        };
                    else if (sync && syncDelayMs > 0)
                        QTimer::singleShot(syncDelayMs, socket, respond);
                    else
                        respond();
                });
            }
        });
    }
    bool releaseSync()
    {
        holdSync = false;
        auto response = std::exchange(m_pendingSyncResponse, {});
        if (!response)
            return false;
        response();
        return true;
    }

    Remote::ConnectionOptions options() const
    {
        return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())),
            .apiKey = u"test-key"_s, .requestTimeoutMs = 300,
            .retryDelayMs = 5, .pollIntervalMs = 60000};
    }

private:
    std::function<void()> m_pendingSyncResponse;
    QList<QPointer<QTcpSocket>> m_heldTaskPosts;
};

// Public test fixture only: self-signed for qbitra-test.invalid, never installed as a trust anchor.
static constexpr auto TEST_CERTIFICATE = R"(-----BEGIN CERTIFICATE-----
MIICuTCCAaGgAwIBAgIBATANBgkqhkiG9w0BAQsFADAeMRwwGgYDVQQDDBNxYml0
cmEtdGVzdC5pbnZhbGlkMCIYDzIwMjAwNDAxMDAwMDAwWhgPMjA0NTEyMzEwMDAw
MDBaMB4xHDAaBgNVBAMME3FiaXRyYS10ZXN0LmludmFsaWQwggEiMA0GCSqGSIb3
DQEBAQUAA4IBDwAwggEKAoIBAQDqZKaZzQ8fjd5J7RzFrmxIhvObcbMku/bBIOJh
+v2EM7hLO/1x/tVUUPM0CXgke9ksSTvfJAMm3l64wb5OtP3UZq3iKs7zB6pAWWdE
dnMbq8KcXJa6dTjPvViUDSTuXVFUrU8zvQUP2RnRbFbSvVTZ5qd1liahTGkBXZIs
9z/c4KzJsrLYpCUxu8WsXMG0XDuf0Y7OU5ep+q4tVAGvk33C21xD1Y3N4i/KHbQ9
6pQWGSA1q1raXiXK70mEwpIIgQO8U0J4t2cbu7wMg5MiqlJ9A0YMVu+pYHXlLe20
/eEoOGfLzxzBCwUJjkiVv0xFu7+jpzn8dl6TcnuEslV5W2tLAgMBAAEwDQYJKoZI
hvcNAQELBQADggEBAAdaZsT5QLhjG7l9TaOocWun/rW8eMx2pNLU1kWOqMFm0d6m
knBw2JApHHlK9IeSV/fa/UKsUo0rVs9cNnnHg4JKuhnIE7uZpTY0wSdv6GGOhT8S
Dc+RCJW3vPZWf+9UyPhcGhcOiir56Ta6fOgTMZBxQBD4xe4rEdPu08iwUITku6ag
VTiDurokvyQakO2JYUYj5fHSQKn74C8KL23EKByBdmGVsZgianukI8qY8DcoZtv3
uiecrc/uGXua631/yF7rNGNMsDLiI1LstL9WLXn1x5MAiN7r/mKfSfMaS1lFPaV2
4gPNiM/TfREtK17iVjWtMVAQvwEuoQ0kIrsHeUk=
-----END CERTIFICATE-----
)";
static constexpr auto TEST_CERTIFICATE_KEY = R"(-----BEGIN RSA PRIVATE KEY-----
MIIEpAIBAAKCAQEA6mSmmc0PH43eSe0cxa5sSIbzm3GzJLv2wSDiYfr9hDO4Szv9
cf7VVFDzNAl4JHvZLEk73yQDJt5euMG+TrT91Gat4irO8weqQFlnRHZzG6vCnFyW
unU4z71YlA0k7l1RVK1PM70FD9kZ0WxW0r1U2eandZYmoUxpAV2SLPc/3OCsybKy
2KQlMbvFrFzBtFw7n9GOzlOXqfquLVQBr5N9wttcQ9WNzeIvyh20PeqUFhkgNata
2l4lyu9JhMKSCIEDvFNCeLdnG7u8DIOTIqpSfQNGDFbvqWB15S3ttP3hKDhny88c
wQsFCY5Ilb9MRbu/o6c5/HZek3J7hLJVeVtrSwIDAQABAoIBABKQfjwtkvEQ2iDz
eBVAHLDHNNbZnogI9cuTazAPd7Is1n/pnx0+7cPhKsyy+KJgchxL1e4f0BAYCgXg
HSPmuePvbf49Hb7/RcDAU/7cKCnHj4EK5Eqdq4OTSkdk8x6IounDVZk8yKsvVW18
2IjrGKQEMhHiHpUlPtEuNBGo/j85dXwpIHkVTIVmT+nyRaqTnwB+86rGnlGoCdJD
0ZHH3qbxFEnR4oqXhCnlxzpJKWkqB9YkC1IVn5wl0Ymg5GiSQyrjWeBNsPTBeAdL
O8kIcFuH62xquld5abKiRouc6LCyXOVdvIdAobC5Rb0VKM7SFkngMNLWJrpWQSG8
/ZjtSmECgYEA+WIgpZDAv4jyhqTNfDegg0Y0zCe6hfpeDvhSgK0G+MblK5xlEh+o
fvYoiFRcg+tfst8cki24Qa/E81G6Lnm3WkI7+rvL6h5CTqYlJ30+OvkNDzMX0d0/
6dKc9XLSb7DhYcs3GnRP0ERrHGuI6fnqANqYWuXlV8T7uaQhMw4FcZ0CgYEA8Jy0
33giP9imhsKJTnRRgdR8RHCQEmVRv4M+eIOQHWgVM1a2K38sAir+IAG8LNrJ8vO6
T2AfqLQ/bZIyoyPt16YXTuw40xRe0m8V3i9wfrFjOoO4LJ22ngW+nTh22pn51H/G
AzzCp/qVvCB3++kJt56WRIld2sokH9jmZBVxkAcCgYEAzTk/fIB+3iAo1TzSDSMJ
6H3h/Q/Eo3TB6rfXzSSW1Ct5dEYjtqJu2uxftrEV4UnVWzHYJUOSmhu3jDT5bj2j
8ZcIHPJmgKeeEXMQqEqc55MEeDmnpIDak+VKXYK8QkXhc8Tz98U32UA0lRK5fTK4
qzM4pbUC4xOrw72ZxJYJTNECgYEA2gHikCfVQGwYVjmlFwSlZTEVdx1WLJTIwPE1
hRQPW9WWf/GtFTQgt8YkgvOPgESsfgj/YjQB+2V1ot24K8C+G4pNzCCUTAxE7f3g
nnP1RZWMBtSZ5zLu57bkwqcKaX7hsfwjeYNwC6ssSExS6lh3iXuTQ34DH93PZVut
RDl5r7kCgYBzslyOfLcBK7U0jZYlo1DtN1Wjl/uQl9kC6D1nGG6Am68Vs8+1dBr0
hkhKT5t+HGD9/AjFp6MLrZ5Zp/PnNV4f21y7N4vbEXLrkwYM5u98MpXHK8VdGzU9
nY6mQCONi7jLhvnLwfX35S7EaTec2cplKCx7zES2MPFCcVSUvE637w==
-----END RSA PRIVATE KEY-----
)";

class UntrustedTlsServer : public QSslServer
{
public:
    UntrustedTlsServer()
    {
        connect(this, &QSslServer::startedEncryptionHandshake, this, [this](QSslSocket *socket)
        {
            connect(socket, &QSslSocket::readyRead, this, [this] { ++applicationReads; });
        });
    }

    int connections = 0;
    int applicationReads = 0;

protected:
    void incomingConnection(qintptr descriptor) override
    {
        ++connections;
        QSslServer::incomingConnection(descriptor);
    }
};

static const QLabel *visibleLabelContaining(const QWidget &widget, const QStringView text)
{
    for (const auto *label : widget.findChildren<QLabel *>())
        if (label->isVisible() && label->text().contains(text))
            return label;
    return nullptr;
}

static QPushButton *visibleButtonNamed(const QWidget &widget, const QStringView text)
{
    for (auto *button : widget.findChildren<QPushButton *>())
        if (button->isVisible() && (button->text() == text))
            return button;
    return nullptr;
}

static QAction *actionNamed(const QWidget &widget, const QString &text)
{
    for (auto *action : widget.findChildren<QAction *>())
        if (action->text().remove(u'&') == text) return action;
    return nullptr;
}

static void verifyRemoteActionsDisabled(const Remote::MainWindow &window)
{
    for (const QString &text : {u"Add Torrent File..."_s, u"Add Torrent Link..."_s,
        u"Start"_s, u"Stop"_s, u"Remove"_s, u"Force start"_s, u"Pause Session"_s, u"Resume Session"_s,
        u"Top of Queue"_s, u"Bottom of Queue"_s, u"Move Up Queue"_s, u"Move Down Queue"_s,
        u"Alternative Speed Limits"_s, u"Set Global Speed Limits..."_s, u"Torrent Creator"_s,
        u"RSS Reader"_s, u"Manage Cookies..."_s, u"Statistics"_s, u"Shut down remote qBittorrent…"_s})
    {
        const auto *action = actionNamed(window, text);
        QVERIFY2(action, qPrintable(text));
        QVERIFY2(!action->isEnabled(), qPrintable(text));
    }
    QVERIFY(actionNamed(window, u"Options..."_s)->isEnabled());
    QVERIFY(actionNamed(window, u"About"_s)->isEnabled());
}

static int countState(const QSignalSpy &spy, Connection::State state)
{
    int count = 0;
    for (const auto &args : spy)
        if (qvariant_cast<Connection::State>(args.at(0)) == state) ++count;
    return count;
}

class ReconnectChecks : public QObject
{
    Q_OBJECT
private slots:
    void displaySettingsRespectReadinessWithoutNetworkActions_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("always") << 0;
        QTest::newRow("not-ready") << 1;
        QTest::newRow("hidden") << 2;
    }
    void displaySettingsRespectReadinessWithoutNetworkActions()
    {
        QFETCH(int, mode);
        FakeServer server;
        server.versionForbiddenUntilLogin = true;
        server.holdSync = true;
        server.syncBody = R"({"rid":1,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"Cached display fixture","state":"downloading"}},"server_state":{}})";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"client.ini"_s), QSettings::IniFormat);
        // Every legacy preference conflicts with the new default; none may win.
        settings.setValue(u"GUI/ConnectionBar/Visibility"_s, 2);
        settings.setValue(u"GUI/ConnectionBar/AddressFormat"_s, 1);
        settings.setValue(u"GUI/ConnectionBar/DetailedTitle"_s, true);
        settings.setValue(u"GUI/ConnectionBar/Address"_s, true);
        settings.setValue(u"GUI/ConnectionBar/Updated"_s, true);
        settings.setValue(u"GUI/ConnectionBar/Order"_s, QStringList {u"Updated"_s, u"Address"_s});
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(bar->isVisible());
        QVERIFY(visibleLabelContaining(*bar, u"Not configured"));
        auto *optionsAction = actionNamed(window, u"Options..."_s);
        QVERIFY(optionsAction && optionsAction->isEnabled());
        optionsAction->trigger();
        auto *dialog = window.findChild<Remote::OptionsDialog *>();
        QVERIFY(dialog);
        QComboBox *visibility = nullptr;
        QComboBox *format = nullptr;
        for (auto *field : dialog->findChildren<QComboBox *>())
        {
            if (field->findText(u"Always visible"_s) >= 0) visibility = field;
            if (field->findText(u"Host and port"_s) >= 0) format = field;
        }
        QVERIFY(visibility && format);
        QTest::qWait(50); // Let the offline initial settings read finish without requests.
        visibility->setCurrentIndex(mode);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        if (buttons->button(QDialogButtonBox::Apply)->isEnabled())
        buttons->button(QDialogButtonBox::Apply)->click();
        QTRY_COMPARE(bar->isVisible(), mode != 2);
        QCOMPARE(server.requestCount, 0);
        // Keep a pending local draft through the existing session-reset lifecycle.
        format->setCurrentIndex(format->findText(u"Full URL"_s));
        auto options = server.options();
        options.apiKey.clear();
        options.username = u"fixture"_s;
        options.password = u"fixture-secret"_s;
        options.profileName = u"Display fixture"_s;
        options.requestTimeoutMs = 3000;
        options.autoReconnect = false;
        connection.connectToServer(options);
        QTRY_VERIFY(server.syncRequestCount > 0);
        // Explicit login confirms Connected, but the first synchronization is held.
        QVERIFY(!actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        QTRY_COMPARE(bar->isVisible(), mode != 2);
        if (mode != 2) QVERIFY(visibleLabelContaining(*bar, u"Connected · Synchronizing"));
        const int firstSyncRequests = server.requestCount;
        auto *notReadyMode = actionNamed(window, u"Only when connection or data is not ready"_s);
        auto *hiddenMode = actionNamed(window, u"Hidden"_s);
        QVERIFY(notReadyMode && hiddenMode);
        hiddenMode->trigger();
        QTRY_VERIFY(!bar->isVisible());
        notReadyMode->trigger();
        QTRY_VERIFY(bar->isVisible()); // The session is connected, but its first sync is incomplete.
        QVERIFY(visibleLabelContaining(*bar, u"Connected · Synchronizing"));
        const QStringList initialModes {u"Always visible"_s, u"Only when connection or data is not ready"_s, u"Hidden"_s};
        actionNamed(window, initialModes[mode])->trigger();
        QTest::qWait(50);
        QCOMPARE(server.requestCount, firstSyncRequests);
        auto *initialPanel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(initialPanel && !initialPanel->isVisible());
        QVERIFY(server.releaseSync());
        QTRY_VERIFY(actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        QTRY_COMPARE(bar->isVisible(), mode == 0);
        QTest::qWait(50);
        const int readyRequests = server.requestCount;
        if (mode == 0)
        {
            QVERIFY(!visibleLabelContaining(*bar, u"127.0.0.1"));
            QVERIFY(!visibleLabelContaining(*bar, u"Last synchronized"));
        }
        // Apply every display preference, including visibility, while the session is ready.
        visibility->setCurrentIndex((mode + 1) % 3);
        format->setCurrentIndex(format->findText(u"Full URL"_s));
        for (auto *check : dialog->findChildren<QCheckBox *>())
            if (check->text() == u"Show address in the summary"
                || check->text() == u"Show last synchronization in the summary"
                || check->text() == u"Show connection details in the window title")
                check->setChecked(true);
        QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
        buttons->button(QDialogButtonBox::Apply)->click();
        QTest::qWait(50);
        QCOMPARE(server.requestCount, readyRequests);
        QCOMPARE(server.taskPosts, 0);
        QVERIFY(actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        QTRY_COMPARE(bar->isVisible(), (mode + 1) % 3 == 0);
        QVERIFY(window.windowTitle().contains(u"Display fixture"));
        QVERIFY(window.windowTitle().contains(u"Connected"));
        // Menu changes at data-ready time never start another handshake or synchronization.
        const QStringList menuModes {u"Always visible"_s, u"Only when connection or data is not ready"_s, u"Hidden"_s};
        auto *parentBar = actionNamed(window, u"Status Bar"_s);
        QVERIFY(parentBar && parentBar->isChecked());
        for (int menuMode = 0; menuMode < 3; ++menuMode)
        {
            auto *selection = actionNamed(window, menuModes[menuMode]);
            QVERIFY(selection && selection->isEnabled());
            selection->trigger();
            QTRY_COMPARE(bar->isVisible(), menuMode == 0);
            parentBar->trigger();
            QVERIFY(!window.statusBar()->isVisible() && !bar->isVisible());
            selection->trigger();
            QVERIFY(!parentBar->isChecked() && !window.statusBar()->isVisible());
            QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), menuMode);
            parentBar->trigger();
            QTRY_COMPARE(bar->isVisible(), menuMode == 0);
            QTest::qWait(50);
            QCOMPARE(server.requestCount, readyRequests);
            QCOMPARE(server.taskPosts, 0);
            QVERIFY(actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        }
        actionNamed(window, menuModes[(mode + 1) % 3])->trigger();
        // Restore this row's mode; turning the optional sync field off cannot suppress cache notices.
        visibility->setCurrentIndex(mode);
        for (auto *check : dialog->findChildren<QCheckBox *>())
            if (check->text() == u"Show last synchronization in the summary") check->setChecked(false);
        buttons->button(QDialogButtonBox::Apply)->click();
        QTest::qWait(50);
        QCOMPARE(server.requestCount, readyRequests);
        dialog->hide();
        server.failSync = true;
        connection.refresh();
        QTRY_VERIFY(visibleLabelContaining(window, u"Not updated · Last synchronized"));
        QTRY_COMPARE(bar->isVisible(), mode != 2);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && !panel->isVisible()); // No fault forces the panel open.
        auto *entry = actionNamed(window, u"Connection"_s);
        QVERIFY(entry && entry->isEnabled());
        const int failedRequests = server.requestCount;
        entry->trigger();
        QTRY_VERIFY(panel->isVisible());
        QTest::qWait(50);
        QCOMPARE(server.requestCount, failedRequests);
        panel->dismiss();
        const QStringList visibilityModes {u"Always visible"_s, u"Only when connection or data is not ready"_s, u"Hidden"_s};
        auto *selectedMode = actionNamed(window, visibilityModes[mode]);
        const int nextMode = (mode + 1) % 3;
        auto *chooseMode = actionNamed(window, visibilityModes[nextMode]);
        QVERIFY(selectedMode && selectedMode->isEnabled() && selectedMode->isChecked());
        QVERIFY(chooseMode && chooseMode->isEnabled());
        chooseMode->trigger();
        QVERIFY(!selectedMode->isChecked() && chooseMode->isChecked());
        QCOMPARE(settings.value(u"GUI/ConnectionSummary/Visibility"_s).toInt(), nextMode);
        QTRY_COMPARE(bar->isVisible(), nextMode != 2);
        QTest::qWait(50);
        QCOMPARE(server.requestCount, failedRequests);
        dialog->show();
        // Reopening after the menu toggle shows the committed visibility.
        dialog->reject();
        QTest::qWait(20);
        optionsAction->trigger();
        dialog = window.findChild<Remote::OptionsDialog *>();
        QVERIFY(dialog);
        QComboBox *reopened = nullptr;
        for (auto *field : dialog->findChildren<QComboBox *>())
            if (field->findText(u"Always visible"_s) >= 0) reopened = field;
        QVERIFY(reopened);
        QCOMPARE(reopened->currentText(), visibilityModes[nextMode]);
        dialog->reject();
        connection.disconnectFromServer();
        QTRY_COMPARE(bar->isVisible(), nextMode != 2);
    }

    void authenticatedSessionWaitsForData_data()
    {
        QTest::addColumn<bool>("explicitAcknowledgement");
        QTest::addColumn<bool>("legacyApi");
        // v2 /api/v2/auth/login with an explicit "Ok." reply.
        QTest::newRow("explicit-login") << true << false;
        // v2 login answering 204 without a body is not session evidence.
        QTest::newRow("ambiguous-204") << false << false;
        // A legacy server (pre-4.1 WebUI) exposes /login and /sync/maindata;
        // its explicit "Ok." reply is the same reliable session evidence.
        QTest::newRow("legacy-login") << true << true;
    }
    void authenticatedSessionWaitsForData()
    {
        QFETCH(bool, explicitAcknowledgement);
        QFETCH(bool, legacyApi);
        FakeServer server;
        server.legacyApi = legacyApi;
        server.versionForbiddenUntilLogin = true;
        server.emptyLoginReply = !explicitAcknowledgement;
        if (legacyApi)
            // The legacy pause route addresses one hash per request, so the
            // fixture needs a synchronized task to address after recovery.
            server.syncBody = R"({"rid":1,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"Legacy task","state":"downloading"}},"server_state":{}})";
        server.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto options = server.options();
        options.apiKey.clear();
        options.username = u"test-user"_s;
        options.password = u"test-secret"_s;
        options.requestTimeoutMs = 10000;
        connection.connectToServer(options);
        QTRY_VERIFY(server.syncRequestCount > 0);
        QTRY_VERIFY(visibleLabelContaining(window, u"Synchronizing data"));
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QVERIFY(visibleLabelContaining(*bar, explicitAcknowledgement ? u"Connected" : u"Connecting"));
        QVERIFY(visibleLabelContaining(window, u"Synchronizing data"));
        bar->showPanel();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        const auto *panelStatus = visibleLabelContaining(*panel, explicitAcknowledgement ? u"Connected" : u"Connecting");
        QVERIFY(panelStatus);
        QCOMPARE(panelStatus->text(), explicitAcknowledgement ? u"Connected"_s : u"Connecting"_s);
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && summary->accessibleName().contains(explicitAcknowledgement ? u"Connected · Synchronizing" : u"Connecting"));
        QVERIFY(panel->accessibleDescription().contains(explicitAcknowledgement ? u"Synchronizing data" : u"Waiting for data"));
        QVERIFY(visibleButtonNamed(*panel, explicitAcknowledgement ? u"Disconnect" : u"Cancel connection"));
        QVERIFY(!visibleButtonNamed(*panel, explicitAcknowledgement ? u"Cancel connection" : u"Disconnect"));
        // The legacy family is entered through its own version routes; its
        // explicit login reply confirms the session while the first
        // synchronization is still outstanding.
        if (legacyApi) QVERIFY(visibleLabelContaining(*panel, u"Synchronizing data"));
        // Every direct transport route must reject work, including extension writes.
        const int handshakeRequests = server.requestCount;
        connection.submit(Remote::Operation::Stop, {{u"hashes"_s, u"all"_s}});
        connection.submit(Remote::Operation::Delete, {{u"hashes"_s, u"all"_s}});
        connection.addTorrents({u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789"_s}, {});
        connection.createCategory(u"new-category"_s);
        connection.createTags({u"new-tag"_s});
        const QString torrentID = u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s;
        connection.addPeers(torrentID, {u"127.0.0.1:6881"_s});
        connection.banPeers({u"127.0.0.1:6881"_s});
        connection.setTorrentCategory({torrentID}, {});
        connection.changeTorrentTags({torrentID}, {u"new-tag"_s}, true);
        connection.editCategory(u"new-category"_s, u"/srv"_s);
        connection.removeCategories({u"new-category"_s});
        connection.deleteTags({u"new-tag"_s});
        connection.readPreferences();
        connection.readTorrentDetails(Remote::Operation::TorrentProperties, torrentID);
        connection.readResource(Remote::Operation::ServerCookies);
        connection.readBinaryResource(Remote::Operation::ExportTorrent, {{u"hash"_s, torrentID}});
        connection.importRSSRules("{}");
        connection.downloadTorrentFile(torrentID, 0, temporary.filePath(u"remote-file"_s));
        connection.fetchTorrentMetadata(u"magnet:?xt=urn:btih:"_s + torrentID);
        connection.parseTorrentMetadata(temporary.filePath(u"absent.torrent"_s));
        connection.postResource(Remote::Operation::ShutdownServer);
        window.runOperation(Remote::Operation::PauseSession);
        verifyRemoteActionsDisabled(window);
        QTest::qWait(50);
        QCOMPARE(server.taskPosts, 0);
        QCOMPARE(server.requestCount, handshakeRequests);
        QVERIFY(server.releaseSync());
        QTRY_VERIFY(!visibleLabelContaining(window, u"Synchronizing data"));
        QCOMPARE(server.taskPosts, 0); // No rejected operation was queued or replayed.
        QVERIFY(actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        // A legacy server has no session-wide pause command; its per-torrent
        // pause route is the equivalent write once data is ready.
        if (legacyApi)
            connection.submit(Remote::Operation::Stop, {{u"hashes"_s, u"all"_s}});
        else
            connection.submit(Remote::Operation::PauseSession, {});
        QTRY_COMPARE(server.taskPosts, 1);
    }

    void cacheSurvivesRetryButNotIdentityChange_data()
    {
        QTest::addColumn<QString>("outage");
        QTest::newRow("transport") << u"transport"_s;
        QTest::newRow("invalid-sync") << u"invalid-sync"_s;
        QTest::newRow("expired-session") << u"expired-session"_s;
    }
    void cacheSurvivesRetryButNotIdentityChange()
    {
        QFETCH(QString, outage);
        FakeServer server;
        server.syncBody = R"({"rid":1,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"Cached A","state":"downloading","progress":0.2}},"server_state":{"queueing":true}})";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        settings.setValue(u"GUI/ConnectionSummary/Visibility"_s, 2);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Cache owner"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        QString secret = u"first-key"_s;
        QTimer credentials;
        connect(&credentials, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            { prompt->setTextValue(secret); prompt->accept(); }
        });
        credentials.start(10);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        manager.startInlineProfile(profile.id, &window);
        auto *add = actionNamed(window, u"Add Torrent File..."_s);
        QTRY_VERIFY(add && add->isEnabled());
        auto *view = window.taskView();
        QCOMPARE(view->model()->rowCount(), 1);
        QVERIFY(view->isVisible());
        view->selectionModel()->select(view->model()->index(0, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QVERIFY(actionNamed(window, u"Stop"_s)->isEnabled());
        const QByteArray validSync = server.syncBody;
        server.failSync = outage == u"transport";
        server.expireSession = outage == u"expired-session";
        if (outage == u"invalid-sync") server.syncBody = "{invalid";
        connection.refresh();
        QTRY_VERIFY(visibleLabelContaining(window, u"Not updated · Last synchronized"));
        const QString staleText = visibleLabelContaining(window, u"Not updated · Last synchronized")->text();
        QVERIFY(!staleText.endsWith(u"synchronized"));
        QVERIFY(view->isVisible());
        QCOMPARE(view->model()->rowCount(), 1);
        verifyRemoteActionsDisabled(window);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar && !bar->isVisible());
        auto *retry = visibleButtonNamed(window, u"Retry connection");
        auto *reason = visibleButtonNamed(window, u"View reason");
        QVERIFY(retry && retry->isEnabled() && reason && reason->isEnabled());
        QTest::mouseClick(reason, Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        panel->dismiss();
        server.failSync = false;
        server.expireSession = false;
        server.syncBody = validSync;
        server.holdSync = true;
        const int previousSyncs = server.syncRequestCount;
        QTest::mouseClick(retry, Qt::LeftButton);
        QTRY_VERIFY(server.syncRequestCount > previousSyncs);
        QVERIFY(visibleLabelContaining(window, u"Restoring data"));
        QVERIFY(visibleLabelContaining(window, staleText));
        QCOMPARE(view->model()->rowCount(), 1);
        verifyRemoteActionsDisabled(window);
        QCOMPARE(server.taskPosts, 0);
        QVERIFY(server.releaseSync());
        QTRY_VERIFY(add->isEnabled());
        QVERIFY(!visibleLabelContaining(window, u"Not updated"));
        QCOMPARE(server.taskPosts, 0);
        // Editing the identity on the same endpoint creates a new session.
        profile.authentication = Remote::Authentication::UsernamePassword;
        profile.username = u"different-user"_s;
        QVERIFY(repository.reload());
        QVERIFY(repository.saveProfile(profile));
        secret = u"second-secret"_s;
        server.holdSync = true;
        const int identitySyncs = server.syncRequestCount;
        manager.startInlineProfile(profile.id, &window);
        QTRY_VERIFY(server.syncRequestCount > identitySyncs);
        QCOMPARE(view->model()->rowCount(), 0);
        QVERIFY(visibleLabelContaining(window, u"Synchronizing data"));
        QVERIFY(!visibleLabelContaining(window, u"Last synchronized"));
        verifyRemoteActionsDisabled(window);
        connection.disconnectFromServer();
        QCOMPARE(view->model()->rowCount(), 0);
        QCOMPARE(server.taskPosts, 0);
        QVERIFY(!visibleLabelContaining(window, u"Not updated"));
        verifyRemoteActionsDisabled(window);
    }

    void cachedTasksDuringAutomaticRecovery_data()
    {
        QTest::addColumn<bool>("stopRecovery");
        QTest::newRow("exhaust-and-retry") << false;
        QTest::newRow("stop-recovery") << true;
    }
    void cachedTasksDuringAutomaticRecovery()
    {
        QFETCH(bool, stopRecovery);
        FakeServer server;
        server.syncBody = R"({"rid":1,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"Cached A","state":"downloading"}},"server_state":{}})";
        Connection connection;
        Remote::MainWindow window(&connection);
        window.show();
        auto options = server.options();
        options.retryDelayMs = stopRecovery ? 1000 : 5;
        connection.connectToServer(options);
        auto *add = actionNamed(window, u"Add Torrent File..."_s);
        QTRY_VERIFY(add && add->isEnabled());
        QCOMPARE(window.taskView()->model()->rowCount(), 1);
        server.failVersion = true;
        server.failSync = true;
        connection.refresh();
        QTRY_VERIFY(visibleLabelContaining(window, u"Not updated · Last synchronized"));
        verifyRemoteActionsDisabled(window);
        QCOMPARE(window.taskView()->model()->rowCount(), 1);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        if (stopRecovery)
        {
            auto *stop = visibleButtonNamed(*bar, u"Stop reconnecting");
            QVERIFY(stop && stop->isEnabled());
            QTest::mouseClick(stop, Qt::LeftButton);
            QCOMPARE(window.taskView()->model()->rowCount(), 0);
            QVERIFY(!visibleLabelContaining(window, u"Not updated"));
        }
        else
        {
            bar->showPanel();
            auto *recoveryPanel = window.findChild<Remote::ConnectionPanel *>();
            QVERIFY(recoveryPanel && recoveryPanel->isVisible());
            QTRY_VERIFY_WITH_TIMEOUT(visibleLabelContaining(*recoveryPanel, u"Reconnection stopped"), 5000);
            QCOMPARE(window.taskView()->model()->rowCount(), 1);
            QVERIFY(window.taskView()->isVisible());
            server.failVersion = false;
            server.failSync = false;
            server.holdSync = true;
            const int syncs = server.syncRequestCount;
            connection.connectToServer(options, Connection::AttemptKind::Retry);
            QTRY_VERIFY(server.syncRequestCount > syncs);
            QCOMPARE(window.taskView()->model()->rowCount(), 1);
            QVERIFY(visibleLabelContaining(window, u"Restoring data"));
            verifyRemoteActionsDisabled(window);
            QVERIFY(server.releaseSync());
            QTRY_VERIFY(add->isEnabled());
            QVERIFY(!visibleLabelContaining(window, u"Not updated"));
            auto *panel = window.findChild<Remote::ConnectionPanel *>();
            if (!panel->isVisible()) bar->showPanel();
            auto *disconnect = visibleButtonNamed(*panel, u"Disconnect");
            QVERIFY(disconnect);
            QTest::mouseClick(disconnect, Qt::LeftButton);
            QCOMPARE(window.taskView()->model()->rowCount(), 0);
        }
        QCOMPARE(server.taskPosts, 0);
        verifyRemoteActionsDisabled(window);
    }

    void managerWaitsForReadyAndObserverKeepsSessionFacts()
    {
        FakeServer server;
        server.versionForbiddenUntilLogin = true;
        server.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Synchronizing A"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .username = u"user"_s,
            .authentication = Remote::Authentication::UsernamePassword, .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        b.name = u"Browsing B"_s;
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        QVERIFY(repository.setRecentProfileId(b.id));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog owner(&connection, &settings);
        QTimer credentials;
        connect(&credentials, &QTimer::timeout, &owner, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            { prompt->setTextValue(u"secret"_s); prompt->accept(); }
        });
        credentials.start(10);
        window.show();
        owner.selectProfile(a.id);
        owner.show();
        QTRY_VERIFY(server.syncRequestCount > 0);
        QVERIFY(owner.isVisible());
        QVERIFY(visibleLabelContaining(owner, u"Synchronizing"));
        QVERIFY(visibleButtonNamed(owner, u"Disconnect"));
        QVERIFY(!visibleButtonNamed(owner, u"Use connection"));
        verifyRemoteActionsDisabled(window);
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), b.id);
        Remote::ConnectionManagerDialog observer(&connection, &settings);
        observer.show(); // Recent B remains the browsing selection, but A is the session.
        QVERIFY(visibleLabelContaining(observer, u"Connected · Synchronizing"));
        QVERIFY(visibleButtonNamed(observer, u"Disconnect"));
        QVERIFY(server.releaseSync());
        QTRY_VERIFY(!owner.isVisible());
        QVERIFY(observer.isVisible());
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), a.id);
        QVERIFY(visibleLabelContaining(observer, u"Connected and synchronized"));
        QCOMPARE(server.taskPosts, 0);
        observer.close();
    }

    void newSessionDoesNotBorrowTasks_data()
    {
        QTest::addColumn<bool>("changeEndpoint");
        QTest::newRow("new-profile-same-endpoint") << false;
        QTest::newRow("same-profile-new-endpoint") << true;
    }
    void newSessionDoesNotBorrowTasks()
    {
        QFETCH(bool, changeEndpoint);
        FakeServer first, second;
        first.syncBody = R"({"rid":1,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"A task","state":"downloading"}},"server_state":{}})";
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"A"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(a));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        QTimer credentials;
        connect(&credentials, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            { prompt->setTextValue(u"same-key"_s); prompt->accept(); }
        });
        credentials.start(10);
        window.show();
        manager.startInlineProfile(a.id, &window);
        auto *add = actionNamed(window, u"Add Torrent File..."_s);
        QTRY_VERIFY(add && add->isEnabled());
        QCOMPARE(window.taskView()->model()->rowCount(), 1);
        auto b = a;
        b.name = u"B"_s;
        if (changeEndpoint) b.port = second.serverPort();
        else { b.id.clear(); b.repositoryBaseline.reset(); }
        QVERIFY(repository.reload());
        QVERIFY(repository.saveProfile(b));
        auto &target = changeEndpoint ? second : first;
        target.holdSync = true;
        target.syncBody = R"({"rid":1,"full_update":true,"torrents":{"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb":{"name":"B task","state":"downloading"}},"server_state":{}})";
        const int syncs = target.syncRequestCount;
        manager.startInlineProfile(b.id, &window);
        QTRY_VERIFY(target.syncRequestCount > syncs);
        QCOMPARE(window.taskView()->model()->rowCount(), 0);
        QVERIFY(visibleLabelContaining(window, u"Synchronizing data"));
        QVERIFY(!visibleLabelContaining(window, u"Last synchronized"));
        verifyRemoteActionsDisabled(window);
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), a.id);
        QVERIFY(target.releaseSync());
        QTRY_VERIFY(add->isEnabled());
        QCOMPARE(window.taskView()->model()->rowCount(), 1);
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), b.id);
        QCOMPARE(first.taskPosts + second.taskPosts, 0);
    }

    void defaultLimitAndManualRetry()
    {
        FakeServer server;
        server.failVersion = true;
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        const auto options = server.options();
        QCOMPARE(options.maxReconnectAttempts, 3);
        for (int attempt = 0; attempt != 2; ++attempt)
        {
            states.clear();
            errors.clear();
            connection.connectToServer(options);
            QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 5000);
            QCOMPARE(countState(states, Connection::State::Connecting), 4);
            QCOMPARE(countState(states, Connection::State::Reconnecting), 3);
            QCOMPARE(errors.size(), 4);
            QVERIFY(errors.last().at(1).toString().contains(u"retry limit: 3"));
            QTest::qWait(150);
            QCOMPARE(errors.size(), 4);
        }
    }
    void synchronizationFailureKeepsBudget()
    {
        FakeServer server;
        server.failSync = true;
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        connection.connectToServer(server.options());
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 5000);
        QCOMPARE(countState(states, Connection::State::Reconnecting), 3);
        QCOMPARE(errors.size(), 4);
        QVERIFY(errors.last().at(1).toString().contains(u"server closed the connection unexpectedly"));
    }
    void successfulSynchronizationRestoresBudget()
    {
        FakeServer server;
        server.failVersion = true;
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        connect(&connection, &Connection::stateChanged, &server, [&server](Connection::State state)
        {
            if (state == Connection::State::Reconnecting) server.failVersion = false;
        });
        connection.connectToServer(server.options());
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Connected, 5000);
        QCOMPARE(countState(states, Connection::State::Reconnecting), 1);
        states.clear();
        server.failSync = true;
        connection.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 5000);
        QCOMPARE(countState(states, Connection::State::Reconnecting), 3);
    }
    void disabledRetries_data()
    {
        QTest::addColumn<int>("limit");
        QTest::addColumn<bool>("enabled");
        QTest::newRow("disabled flag") << 3 << false;
        QTest::newRow("zero limit") << 0 << true;
        QTest::newRow("negative limit") << -1 << true;
    }
    void disabledRetries()
    {
        QFETCH(int, limit);
        QFETCH(bool, enabled);
        FakeServer server;
        server.failVersion = true;
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        auto options = server.options();
        options.maxReconnectAttempts = limit;
        options.autoReconnect = enabled;
        connection.connectToServer(options);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 5000);
        QCOMPARE(countState(states, Connection::State::Reconnecting), 0);
        QCOMPARE(countState(states, Connection::State::Connecting), 1);
    }
    void accessDeniedDoesNotRetry()
    {
        FakeServer server;
        server.rejectAuthentication = true;
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        connection.connectToServer(server.options());
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 5000);
        QCOMPARE(countState(states, Connection::State::Reconnecting), 0);
        QCOMPARE(qvariant_cast<Connection::Failure>(errors.last().at(0)), Connection::Failure::AccessDenied);
        QVERIFY(errors.last().at(1).toString().contains(u"HTTP 403"));
    }
    void forbiddenVersionEndpointFallsBackToLogin()
    {
        FakeServer server;
        server.versionForbiddenUntilLogin = true;
        auto options = server.options();
        options.apiKey.clear();
        options.username = u"test-user"_s;
        options.password = u"test-password"_s;
        Connection connection;
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        connection.connectToServer(options);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Connected, 5000);
        QCOMPARE(errors.size(), 0);
        QVERIFY(server.loggedIn);
    }
    void rejectedLoginIsClassifiedAsInvalidCredentials()
    {
        FakeServer server;
        server.requireLogin = true;
        server.rejectCredentials = true;
        auto options = server.options();
        options.username = u"test-user"_s;
        options.password = u"wrong-password"_s;
        options.apiKey.clear();
        Connection connection;
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        connection.connectToServer(options);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::AuthenticationRequired, 5000);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(qvariant_cast<Connection::Failure>(errors.last().at(0)), Connection::Failure::InvalidCredentials);
        QVERIFY(errors.last().at(1).toString().contains(u"rejected the credentials"));
    }
    void expiredSessionIsClassifiedSeparately()
    {
        FakeServer server;
        Connection connection;
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        connection.connectToServer(server.options());
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Connected, 5000);
        server.expireSession = true;
        connection.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::AuthenticationRequired, 5000);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(qvariant_cast<Connection::Failure>(errors.last().at(0)), Connection::Failure::SessionExpired);
        QVERIFY(errors.last().at(1).toString().contains(u"session has expired"));
    }
    void requestTimeoutIsExplicit()
    {
        FakeServer server;
        server.timeoutVersion = true;
        auto options = server.options();
        options.maxReconnectAttempts = 0;
        Connection connection;
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        connection.connectToServer(options);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 3000);
        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.last().at(1).toString().contains(u"request timed out"));
    }
    void storedProfilePort_data()
    {
        QTest::addColumn<QString>("storedPort");
        QTest::addColumn<bool>("valid");
        QTest::newRow("above-maximum") << u"70000"_s << false;
        QTest::newRow("zero") << u"0"_s << false;
        QTest::newRow("negative") << u"-1"_s << false;
        QTest::newRow("not-a-number") << u"not-a-port"_s << false;
        QTest::newRow("minimum") << u"1"_s << true;
        QTest::newRow("maximum") << u"65535"_s << true;
    }
    void storedProfilePort()
    {
        QFETCH(QString, storedPort);
        QFETCH(bool, valid);
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Stored port"_s, .host = u"127.0.0.1"_s,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false,
            .autoConnectOnStartup = true, .isDefault = true};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        settings.setValue(u"Remote/ServerProfiles/Profiles/1/Port"_s, storedPort);
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
        QFile file(settings.fileName());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray original = file.readAll();
        file.close();

        // A damaged port is isolated to its own profile: the store still reads
        // successfully and the entry stays visible as a configuration error.
        QVERIFY(repository.reload(&error));
        QVERIFY(error.isEmpty());
        QVERIFY(repository.loadError().isEmpty());
        const auto loaded = repository.profile(profile.id);
        QVERIFY(loaded);
        if (valid)
        {
            QVERIFY(loaded->configurationError.isEmpty());
            QCOMPARE(loaded->port, storedPort.toUShort());
        }
        else
        {
            QVERIFY(!loaded->configurationError.isEmpty());
            QVERIFY(!repository.configurationError().isEmpty());
            QCOMPARE(loaded->port, 0);
            Connection connection;
            QSignalSpy states(&connection, &Connection::stateChanged);
            QTimer closeErrors;
            connect(&closeErrors, &QTimer::timeout, &connection, []
            {
                if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    message->accept();
            });
            closeErrors.start(10);
            Remote::ConnectionManagerDialog manager(&connection, &settings);
            manager.show();
            QTest::qWait(30);
            auto *servers = manager.findChild<QListView *>(u"serverProfilesList"_s);
            QVERIFY(servers);
            QCOMPARE(servers->model()->rowCount(), 1);
            auto *connect = manager.findChild<QPushButton *>(u"connectServerProfileButton"_s);
            QVERIFY(connect);
            QVERIFY(!connect->isEnabled());
            QCOMPARE(connection.state(), Connection::State::Disconnected);
            QVERIFY(states.isEmpty());
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), original);
    }
    void startupSelectionUsesRecentUnlessDefaultAutoConnects()
    {
        FakeServer defaultServer;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile defaultProfile {.name = u"Default"_s, .host = u"127.0.0.1"_s,
            .port = defaultServer.serverPort(),
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false,
            .autoConnectOnStartup = true};
        Remote::ServerProfile recentProfile {.name = u"Recent"_s, .host = u"127.0.0.2"_s,
            .port = 1,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        QString error;
        QVERIFY2(repository.saveProfile(defaultProfile, {}, &error), qPrintable(error));
        QVERIFY2(repository.saveProfile(recentProfile, {}, &error), qPrintable(error));
        QVERIFY2(repository.setDefaultProfile(defaultProfile.id, &error), qPrintable(error));
        QVERIFY2(repository.setRecentProfileId(recentProfile.id, &error), qPrintable(error));
        Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        auto *servers = manager.findChild<QListView *>(u"serverProfilesList"_s);
        QVERIFY(servers);
        QCOMPARE(servers->currentIndex().data(Remote::ServerProfileModel::IdRole).toString(), defaultProfile.id);
        QTimer promptAnswer;
        connect(&promptAnswer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        promptAnswer.start(10);
        manager.show();
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Connected, 5000);
        QVERIFY(defaultServer.requestCount > 0);
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QCOMPARE(repository.recentProfileId(), defaultProfile.id);
    }
    void startupWithoutDefaultOptIn_data()
    {
        QTest::addColumn<int>("profileCount");
        QTest::newRow("empty") << 0;
        QTest::newRow("default-without-opt-in") << 1;
        QTest::newRow("recent-non-default-opted-in") << 2;
    }
    void startupWithoutDefaultOptIn()
    {
        QFETCH(int, profileCount);
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile defaultProfile {.name = u"Default"_s, .host = u"127.0.0.1"_s,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        Remote::ServerProfile recentProfile {.name = u"Recent"_s, .host = u"127.0.0.2"_s,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false, .autoConnectOnStartup = true};
        QString error;
        if (profileCount > 0)
        {
            QVERIFY2(repository.saveProfile(defaultProfile, {}, &error), qPrintable(error));
            QVERIFY2(repository.setDefaultProfile(defaultProfile.id, &error), qPrintable(error));
        }
        if (profileCount > 1)
        {
            QVERIFY2(repository.saveProfile(recentProfile, {}, &error), qPrintable(error));
            QVERIFY2(repository.setRecentProfileId(recentProfile.id, &error), qPrintable(error));
        }
        Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        bool credentialPrompted = false;
        QTimer promptGuard;
        connect(&promptGuard, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                credentialPrompted = true;
                prompt->reject();
            }
        });
        promptGuard.start(10);
        manager.show();
        QTest::qWait(40);
        QVERIFY(manager.isVisible());
        QVERIFY(!credentialPrompted);
        QCOMPARE(connection.state(), Connection::State::Disconnected);
        if (profileCount == 0)
            QVERIFY(visibleLabelContaining(manager, u"No saved connections yet."));
        else
        {
            auto *servers = manager.findChild<QListView *>();
            QVERIFY(servers && servers->isVisible());
            QCOMPARE(servers->model()->rowCount(), profileCount);
            QVERIFY(servers->currentIndex().data().toString().startsWith(profileCount == 1 ? defaultProfile.name : recentProfile.name));
        }
        QSignalSpy closed(&manager, &QDialog::rejected);
        QTest::keyClick(&manager, Qt::Key_Escape);
        QCOMPARE(closed.size(), 1);
        QVERIFY(!manager.isVisible());
    }
    void disconnectCancelsPendingRetry()
    {
        FakeServer server;
        server.failVersion = true;
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        auto options = server.options();
        options.retryDelayMs = 200;
        connection.connectToServer(options);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Reconnecting, 5000);
        connection.disconnectFromServer();
        QTest::qWait(300);
        QCOMPARE(connection.state(), Connection::State::Disconnected);
        QCOMPARE(countState(states, Connection::State::Connecting), 1);
    }
    void managerRestoresControls_data()
    {
        QTest::addColumn<bool>("selectedAutomatically");
        QTest::newRow("click connect") << false;
        QTest::newRow("select default profile and connect") << true;
    }
    void managerRestoresControls()
    {
        QFETCH(bool, selectedAutomatically);
        QTranslator translator;
        QVERIFY(translator.load(u":/qbitra/translations/qbitra_zh_CN.qm"_s));
        qApp->installTranslator(&translator);
        FakeServer server;
        server.failVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Test default"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .isDefault = true};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        auto *button = manager.findChild<QPushButton *>(u"connectServerProfileButton"_s);
        auto *status = manager.findChild<QLabel *>(u"connectionManagerStatus"_s);
        auto *bar = manager.findChild<QProgressBar *>(u"connectionManagerProgress"_s);
        QVERIFY(bar);
        QVERIFY(bar->isHidden());
        QVERIFY(button);
        QVERIFY(status);
        QStringList observedRetryCounts;
        connect(&connection, &Connection::stateChanged, &manager, [&]
        {
            if (connection.state() == Connection::State::Reconnecting) QVERIFY(bar->isVisible());
            const QString text = status->text();
            for (const QString &count : {u"重试(1/3)…"_s, u"重试(2/3)…"_s, u"重试(3/3)…"_s})
                if (text.contains(count) && !observedRetryCounts.contains(count)) observedRetryCounts.append(count);
        });
        QTimer promptAnswer;
        connect(&promptAnswer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        promptAnswer.start(10);
        manager.show();
        if (selectedAutomatically) manager.selectProfile(repository.defaultProfileId());
        else button->click();
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 15000);
        QVERIFY(bar->isHidden());
        QVERIFY(button->isEnabled());
        QVERIFY(manager.findChild<QPushButton *>(u"addServerProfileButton"_s)->isEnabled());
        QVERIFY(status->text().contains(u"重试上限：3 次"));
        QVERIFY(status->text().contains(u"请再次连接以重试"));
        QVERIFY(observedRetryCounts.contains(u"重试(1/3)…"_s));
        QVERIFY(observedRetryCounts.contains(u"重试(2/3)…"_s));
        QVERIFY(observedRetryCounts.contains(u"重试(3/3)…"_s));
        qApp->removeTranslator(&translator);
    }
    void managerCanRetryAfterRequestTimeout()
    {
        FakeServer server;
        server.timeoutVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Slow server profile"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        QFile settingsFile(settings.fileName());
        QVERIFY(settingsFile.open(QIODevice::ReadOnly));
        const auto savedProfiles = settingsFile.readAll();
        settingsFile.close();

        Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        QSignalSpy accepted(&manager, &QDialog::accepted);
        bool sawErrorDialog = false;
        QTimer promptAnswer;
        connect(&promptAnswer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
            else if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            {
                sawErrorDialog = true;
                message->reject(); // Record a regression without blocking the test.
            }
        });
        promptAnswer.start(10);
        manager.show();
        auto *connectButton = visibleButtonNamed(manager, u"Connect");
        auto *more = visibleButtonNamed(manager, u"More actions");
        auto *list = manager.findChild<QListView *>();
        QVERIFY(connectButton && more && list);
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(visibleLabelContaining(manager, u"request timed out"), 15000);
        QVERIFY(!sawErrorDialog);
        const auto *status = visibleLabelContaining(manager, u"request timed out");
        QVERIFY2(status->text().contains(profile.name), "The timeout message must identify the failed profile");
        QVERIFY(manager.isVisible() && list->isVisible() && list->isEnabled());
        QVERIFY(connectButton->isEnabled() && more->isEnabled());
        QCOMPARE(connectButton->text(), u"Connect"_s);
        const auto selected = list->selectionModel()->selectedRows();
        QCOMPARE(selected.size(), 1);
        QVERIFY(selected.first().data().toString().startsWith(profile.name));
        QVERIFY(accepted.isEmpty());
        QVERIFY(settingsFile.open(QIODevice::ReadOnly));
        QCOMPARE(settingsFile.readAll(), savedProfiles);
        settingsFile.close();

        server.timeoutVersion = false;
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(accepted.size(), 1, 3000);
        QVERIFY(!manager.isVisible());
        QVERIFY(server.syncRequestCount > 0);
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QCOMPARE(repository.recentProfileId(), profile.id);
    }
    void fullManagerShowsProgress_data()
    {
        QTest::addColumn<bool>("password");
        QTest::addColumn<bool>("startup");
        QTest::newRow("manual-api-key") << false << false;
        QTest::newRow("manual-password") << true << false;
        QTest::newRow("startup-auto-connect") << false << true;
    }
    void fullManagerShowsProgress()
    {
        QFETCH(bool, password);
        QFETCH(bool, startup);
        QTranslator translator;
        QVERIFY(translator.load(u":/qbitra/translations/qbitra_zh_CN.qm"_s));
        qApp->installTranslator(&translator);
        FakeServer server;
        server.holdSync = true;
        server.versionForbiddenUntilLogin = password;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const bool native = QGuiApplication::platformName() == u"windows";
        const auto restoreAppearance = qScopeGuard([native, style = Remote::styleChoice(), scheme = Remote::colorScheme()]
        {
            if (!native)
                return;
            Remote::UIThemeManager::instance()->setTheme(false, {}, false);
            Remote::setStyleChoice(style);
            Remote::setColorScheme(scheme);
        });
        if (native)
        {
            const bool dark = password || startup;
            Remote::setStyleChoice(dark ? Remote::StyleChoice::Fusion : Remote::StyleChoice::System);
            Remote::setColorScheme(dark ? Remote::ColorScheme::Dark : Remote::ColorScheme::Light);
            if (startup)
            {
                QFile theme(temporary.filePath(u"config.json"_s));
                QVERIFY(theme.open(QIODevice::WriteOnly));
                QVERIFY(theme.write(R"({"colors":{"Palette.Window":"#263744","Palette.Highlight":"#176358"}})") > 0);
                theme.close();
                Remote::UIThemeManager::instance()->setTheme(true, theme.fileName(), false);
                QVERIFY(Remote::UIThemeManager::instance()->useCustomTheme());
            }
        }
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = native ? u"很长的连接档案名称"_s.repeated(4) : u"Test server"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = password ? Remote::Authentication::UsernamePassword : Remote::Authentication::ApiKey,
            .rememberCredentials = false,
            .autoConnectOnStartup = startup, .isDefault = true};
        profile.username = password ? u"test-user"_s : QString();
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Connection connection;
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        auto *bar = manager.findChild<QProgressBar *>(u"connectionManagerProgress"_s);
        QVERIFY(bar);
        QVERIFY(bar->isHidden());
        QSignalSpy accepted(&manager, &QDialog::accepted);
        bool connectingShowsTarget = false;
        bool authenticatingShowsTarget = false;
        connect(&connection, &Connection::stateChanged, &manager, [&](Connection::State state)
        {
            if (state == Connection::State::Connecting)
            {
                const auto *label = visibleLabelContaining(manager, u"正在连接");
                connectingShowsTarget = bar->isVisible() && label && label->text().contains(profile.name);
            }
            if (state == Connection::State::Authenticating)
            {
                const auto *label = visibleLabelContaining(manager, u"正在验证身份");
                authenticatingShowsTarget = bar->isVisible() && label && label->text().contains(profile.name);
            }
        });
        QTimer promptAnswer;
        connect(&promptAnswer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-secret"_s);
                prompt->accept();
            }
        });
        promptAnswer.start(10);
        manager.show();
        if (native)
        {
            const auto metrics = manager.fontMetrics();
            manager.resize(manager.minimumSizeHint() + QSize(8 * metrics.averageCharWidth(), 5 * metrics.lineSpacing()));
            QVERIFY(QTest::qWaitForWindowExposed(&manager));
        }
        if (!startup)
        {
            auto *button = visibleButtonNamed(manager, u"连接");
            QVERIFY(button);
            QTest::mouseClick(button, Qt::LeftButton);
        }
        QTRY_VERIFY_WITH_TIMEOUT(server.syncRequestCount > 0, 3000);
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->minimum(), 0);
        QCOMPARE(bar->maximum(), 0);
        QVERIFY(!bar->isTextVisible());
        QVERIFY(manager.isVisible());
        const auto *syncStatus = visibleLabelContaining(manager, u"正在同步");
        QVERIFY2(syncStatus && syncStatus->text().contains(profile.name),
            "The pending first sync must be visible and attributed to the attempted profile");
        QVERIFY(connectingShowsTarget);
        if (password) QVERIFY(authenticatingShowsTarget);
        QVERIFY(accepted.isEmpty());
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QVERIFY(repository.recentProfileId().isEmpty());
        auto *cancel = visibleButtonNamed(manager, password ? u"断开连接" : u"取消连接");
        QVERIFY(cancel && cancel->isEnabled());
        if (native)
        {
            const auto fits = [&manager](const QWidget *widget)
            {
                return manager.rect().contains(QRect(widget->mapTo(&manager, QPoint()), widget->size()))
                    && !widget->visibleRegion().isEmpty();
            };
            QVERIFY(fits(syncStatus) && fits(bar) && fits(cancel));
            QVERIFY(syncStatus->height() >= syncStatus->heightForWidth(syncStatus->width()));
            QCOMPARE(manager.focusWidget(), cancel);
            if (startup)
                QCOMPARE(syncStatus->palette().color(QPalette::Window), QColor(u"#263744"));
            const double scale = qEnvironmentVariable("QT_SCALE_FACTOR").toDouble();
            QVERIFY(manager.devicePixelRatioF() >= scale);
        }
        if (!qEnvironmentVariableIsEmpty("QBITRA_FULL_CONNECTOR_CAPTURE"))
            manager.grab().save(qEnvironmentVariable("QBITRA_FULL_CONNECTOR_CAPTURE"));
        QVERIFY(server.releaseSync());
        QTRY_COMPARE_WITH_TIMEOUT(accepted.size(), 1, 3000);
        QCOMPARE(connection.state(), Connection::State::Connected);
        QVERIFY(bar->isHidden());
        QVERIFY(!manager.isVisible());
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QCOMPARE(repository.recentProfileId(), profile.id);
        qApp->removeTranslator(&translator);
    }
    void inlineCancelAndReplaceDuringStart()
    {
        FakeServer first, second;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Old"_s, .host = u"127.0.0.1"_s, .port = first.serverPort(),
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        auto b = a;
        b.name = u"New"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        bool switched = false;
        connect(&connection, &Connection::stateChanged, &window, [&](Connection::State state)
        {
            if (switched || state != Connection::State::Connecting) return;
            switched = true;
            auto *cancel = visibleButtonNamed(*bar, u"Cancel connection");
            QVERIFY(cancel);
            cancel->click();
            manager.startInlineProfile(b.id, &window);
        });
        manager.startInlineProfile(a.id, &window);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Connected, 1500);
        QCOMPARE(first.requestCount, 0);
        QCOMPARE(second.versionRequests, 1);
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), b.id);
    }
    void oldResultCannotCompleteNextProfile_data()
    {
        QTest::addColumn<bool>("fail");
        QTest::newRow("synchronized") << false;
        QTest::newRow("error") << true;
    }
    void oldResultCannotCompleteNextProfile()
    {
        QFETCH(bool, fail);
        FakeServer first, second;
        first.expireSession = fail;
        second.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Old"_s, .host = u"127.0.0.1"_s, .port = first.serverPort(),
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        auto b = a;
        b.name = u"Next"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        bool switched = false;
        // A listener earlier than the manager can end A and start B while
        // Qt is still dispatching A's result to the remaining listeners.
        const auto replace = [&]
        {
            if (switched) return;
            switched = true;
            connection.disconnectFromServer();
            emit window.connectionProfileRequested(b.id);
        };
        connect(&connection, &Connection::synchronized, &window, replace);
        connect(&connection, &Connection::errorOccurred, &window, replace);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        manager.startInlineProfile(a.id, &window);
        QTRY_COMPARE(second.syncRequestCount, 1);
        QVERIFY(visibleButtonNamed(*bar, u"Cancel connection"));
        QVERIFY(repository.reload());
        QVERIFY(repository.recentProfileId() != b.id);
        manager.show();
        QVERIFY(visibleButtonNamed(manager, u"Cancel connection"));
        QVERIFY(second.releaseSync());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QVERIFY(manager.isVisible());
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), b.id);
        manager.reject();
    }
    void externalSourceWaitsForSynchronization()
    {
        FakeServer server;
        server.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        const QString magnet = u"magnet:?xt=urn:btih:"_s + QString(40, u'a');
        QSignalSpy sync(&connection, &Connection::synchronized);
        bool retained = false;
        connect(&connection, &Connection::stateChanged, &window, [&](Connection::State state)
        {
            if (state != Connection::State::Connected) return;
            window.openExternalTorrent(magnet);
            QCoreApplication::processEvents();
            retained = sync.isEmpty() && window.pendingTorrentSources().contains(magnet);
        });
        connection.connectToServer(server.options());
        QTRY_COMPARE(server.syncRequestCount, 1);
        QVERIFY(server.releaseSync());
        QTRY_COMPARE(sync.size(), 1);
        QVERIFY(retained);
        QTRY_VERIFY(window.pendingTorrentSources().isEmpty());
    }
    void credentialsReserveAttemptAcrossEntries()
    {
        FakeServer first, second;
        first.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"First"_s, .host = u"127.0.0.1"_s, .port = first.serverPort(),
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        auto b = a;
        b.name = u"Second"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        Remote::ConnectionManagerDialog observer(&connection, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        int prompts = 0;
        bool observerBlocked = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!prompt) return;
            ++prompts;
            prompt->setTextValue(u"test-key"_s);
            prompt->accept();
            if (prompts == 1)
            {
                observer.show();
                auto *button = visibleButtonNamed(observer, u"Connect");
                observerBlocked = button && !button->isEnabled();
                observer.reject();
                QTimer::singleShot(0, &answer, [&]
                {
                    if (auto *extra = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
                    {
                        ++prompts;
                        extra->reject();
                    }
                });
                manager.startInlineProfile(b.id, &window);
            }
        });
        answer.start(10);
        manager.startInlineProfile(a.id, &window);
        QCOMPARE(prompts, 1);
        QVERIFY(observerBlocked);
        QTRY_COMPARE(first.syncRequestCount, 1);
        QCOMPARE(second.requestCount, 0);
        observer.show();
        auto *cancel = visibleButtonNamed(observer, u"Cancel connection");
        QVERIFY(cancel && cancel->isEnabled());
        cancel->click();
        QCOMPARE(connection.state(), Connection::State::Disconnected);
        QVERIFY(visibleButtonNamed(*bar, u"Connect"));
        observer.reject();
        QVERIFY(first.releaseSync());
        manager.startInlineProfile(b.id, &window);
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QCOMPARE(connection.serverDisplayName(), b.name);
        QCOMPARE(prompts, 2);
    }
    void managerStopsItsOwnAutomaticRecovery()
    {
        FakeServer server;
        server.failVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile target {.name = u"Recovery target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false};
        QVERIFY(repository.saveProfile(target));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        window.show();
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        manager.show();
        auto *connectButton = visibleButtonNamed(manager, u"Connect");
        QVERIFY(connectButton);
        connectButton->click();
        QTRY_VERIFY(visibleLabelContaining(manager, u"Retrying (1/3)"));
        const auto *status = visibleLabelContaining(manager, u"closed the connection");
        QVERIFY(status && status->text().contains(target.name));
        auto *stop = visibleButtonNamed(manager, u"Stop reconnecting");
        QVERIFY(stop && stop->isEnabled());
        QVERIFY(!visibleButtonNamed(manager, u"Cancel connection"));
        const int requests = server.requestCount;
        stop->click();
        QVERIFY(manager.isVisible() && visibleButtonNamed(manager, u"Connect"));
        manager.reject();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && visibleLabelContaining(*panel, target.name));
        QVERIFY(visibleLabelContaining(*panel, u"Not connected"));
        QVERIFY(visibleButtonNamed(*panel, u"Connect"));
        QTest::qWait(1200);
        QCOMPARE(server.requestCount, requests);
    }
    void managerObservesAttemptWithoutChangingSelection()
    {
        FakeServer first, second;
        second.holdSync = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Default profile"_s, .host = u"127.0.0.1"_s, .port = first.serverPort(),
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false, .isDefault = true};
        auto b = a;
        b.name = u"Destination profile"_s;
        b.port = second.serverPort();
        b.isDefault = false;
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog owner(&connection, &settings);
        window.show();
        QTimer answer;
        connect(&answer, &QTimer::timeout, &owner, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        owner.startInlineProfile(b.id, &window);
        QTRY_COMPARE(second.syncRequestCount, 1);
        Remote::ConnectionManagerDialog observer(&connection, &settings);
        observer.show();
        auto *list = observer.findChild<QListView *>();
        QVERIFY(list && list->currentIndex().data().toString().startsWith(a.name));
        const auto *status = visibleLabelContaining(observer, u"Connection profile: Destination profile");
        QVERIFY(status && status->text().contains(u"Connecting"));
        auto *cancel = visibleButtonNamed(observer, u"Cancel connection");
        QVERIFY(cancel && cancel->isEnabled() && !list->isEnabled());
        QTest::keyClick(list, Qt::Key_Return);
        QCOMPARE(first.requestCount, 0);
        QCOMPARE(second.syncRequestCount, 1);
        observer.reject();
        QTRY_VERIFY(visibleButtonNamed(window, u"Cancel connection"));
        QVERIFY(second.releaseSync());
        QTRY_VERIFY(visibleLabelContaining(window, u"Connected"));
        QCOMPARE(first.requestCount, 0);
    }
    void inlineSwitchAndRetry()
    {
        FakeServer first, second, edited;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Original"_s, .host = u"127.0.0.1"_s, .port = first.serverPort(),
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false,
            .autoReconnect = false, .isDefault = true};
        auto b = a;
        b.name = u"Destination"_s;
        b.port = second.serverPort();
        b.isDefault = false;
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        connect(&window, &Remote::MainWindow::connectionRequested, &manager, &QDialog::open);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && !summary->menu());
        bool rejectSwitch = false;
        int prompts = 0;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!prompt) return;
            ++prompts;
            if (rejectSwitch) prompt->reject();
            else { prompt->setTextValue(u"test-key"_s); prompt->accept(); }
        });
        answer.start(10);
        manager.startInlineProfile(a.id, &window);
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        rejectSwitch = true;
        manager.startInlineProfile(b.id, &window);
        QCOMPARE(connection.state(), Connection::State::Connected);
        QCOMPARE(connection.serverDisplayName(), a.name);
        QCOMPARE(second.requestCount, 0);
        rejectSwitch = false;
        second.holdSync = true;
        second.expireSession = true;
        manager.startInlineProfile(b.id, &window);
        QTRY_COMPARE(second.syncRequestCount, 1);
        const int originalRequests = first.requestCount;
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(visibleLabelContaining(*panel, u"Switching"));
        QAction *connectionMenu = nullptr;
        bool localEnabled = false, remoteDisabled = false;
        for (auto *action : window.findChildren<QAction *>())
        {
            if (action->text() == u"Connection") connectionMenu = action;
            if (action->shortcut() == QKeySequence::Open) remoteDisabled = !action->isEnabled();
            if (action->shortcut() == QKeySequence(Qt::ALT | Qt::Key_O)) localEnabled = action->isEnabled();
        }
        QVERIFY(localEnabled && remoteDisabled && connectionMenu);
        connectionMenu->trigger();
        QVERIFY(visibleButtonNamed(*panel, u"Cancel connection"));
        QVERIFY(!visibleButtonNamed(*bar, u"Switch..."));
        QVERIFY(!visibleButtonNamed(*panel, u"Switch..."));
        visibleButtonNamed(*panel, u"Manage connections...")->click();
        QTRY_VERIFY(manager.isVisible());
        QVERIFY(visibleButtonNamed(manager, u"Cancel connection"));
        manager.selectProfile(a.id);
        QTest::keyClick(manager.findChild<QListView *>(), Qt::Key_Return);
        manager.reject();
        QCOMPARE(second.syncRequestCount, 1);
        QVERIFY(second.releaseSync());
        QTRY_COMPARE(connection.state(), Connection::State::AuthenticationRequired);
        QCOMPARE(first.requestCount, originalRequests);
        QVERIFY(repository.reload());
        QCOMPARE(repository.recentProfileId(), a.id);
        b.port = edited.serverPort();
        b.name = u"Edited destination"_s;
        QVERIFY(repository.saveProfile(b));
        edited.holdSync = true;
        auto *retry = visibleButtonNamed(*bar, u"Re-authenticate…");
        QVERIFY(retry);
        retry->click();
        QTRY_COMPARE(edited.syncRequestCount, 1);
        connectionMenu->trigger();
        QVERIFY(visibleLabelContaining(*panel, u"Retrying"));
        QVERIFY(visibleLabelContaining(*panel, b.name));
        QVERIFY(visibleButtonNamed(*bar, u"Cancel connection"));
        visibleButtonNamed(*bar, u"Cancel connection")->click();
        QCOMPARE(connection.state(), Connection::State::Disconnected);
        QVERIFY(visibleLabelContaining(*panel, b.name));
        QVERIFY(visibleLabelContaining(*panel, QString::number(edited.serverPort())));
        QVERIFY(visibleButtonNamed(*panel, u"Connect"));
        first.holdSync = true;
        manager.startInlineProfile(a.id, &window);
        QTRY_COMPARE(first.syncRequestCount, 2);
        manager.show();
        QVERIFY(edited.releaseSync());
        QTest::qWait(100);
        QVERIFY(manager.isVisible() && visibleButtonNamed(manager, u"Cancel connection"));
        QVERIFY(first.releaseSync());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QVERIFY(manager.isVisible());
        manager.reject();
        QCOMPARE(connection.serverDisplayName(), a.name);
        QCOMPARE(second.syncRequestCount, 1);
        QCOMPARE(prompts, 4);
    }
    void cancelDuringNotification_data()
    {
        QTest::addColumn<Connection::State>("phase");
        QTest::newRow("start") << Connection::State::Connecting;
        QTest::newRow("login") << Connection::State::Authenticating;
        QTest::newRow("recover") << Connection::State::Reconnecting;
    }
    void cancelDuringNotification()
    {
        QFETCH(Connection::State, phase);
        FakeServer first, second;
        first.versionForbiddenUntilLogin = phase == Connection::State::Authenticating;
        first.failVersion = phase == Connection::State::Reconnecting;
        second.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        bool canceled = false;
        connect(&connection, &Connection::stateChanged, &window, [&](Connection::State state)
        {
            if (state != phase || canceled) return;
            auto *stop = visibleButtonNamed(*bar, state == Connection::State::Reconnecting
                ? u"Stop reconnecting" : u"Cancel connection");
            QVERIFY(stop);
            canceled = true;
            stop->click();
            QCOMPARE(connection.state(), Connection::State::Disconnected);
            connection.connectToServer(second.options());
        });
        auto options = first.options();
        options.apiKey.clear();
        options.username = u"test"_s;
        options.password = u"test"_s;
        connection.connectToServer(options);
        QTRY_VERIFY(canceled);
        QTRY_VERIFY(second.syncRequestCount > 0);
        QTest::qWait(60);
        QCOMPARE(errors.size(), 0);
        QCOMPARE(second.versionRequests, 1);
        QCOMPARE(second.syncRequestCount, 1);
        QCOMPARE(second.requestCount, 3);
        QVERIFY(second.releaseSync());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QCOMPARE(connection.serverUrl(), second.options().baseUrl);
    }
    void inlineRecovery_data()
    {
        QTest::addColumn<QString>("phase");
        for (const auto *phase : {"backoff", "handshake", "exhausted", "manager"})
            QTest::newRow(phase) << QString::fromLatin1(phase);
    }
    void inlineRecovery()
    {
        QFETCH(QString, phase);
        FakeServer server;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile target {.name = u"Recovery"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey};
        QVERIFY(repository.saveProfile(target));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        auto options = server.options();
        options.profileId = target.id;
        options.retryDelayMs = 250;
        options.maxReconnectAttempts = 1;
        options.requestTimeoutMs = 3000;
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        server.failSync = true;
        server.timeoutVersion = phase == u"handshake";
        connection.refresh();
        QTRY_COMPARE(connection.state(), Connection::State::Reconnecting);
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        if (phase == u"exhausted")
        {
            QTRY_COMPARE(connection.state(), Connection::State::Failed);
            const auto *status = visibleLabelContaining(*panel, u"Not connected");
            QVERIFY(status && status->text() == u"Not connected");
            QVERIFY(visibleLabelContaining(*panel, u"Reconnection stopped"));
            QVERIFY(visibleButtonNamed(*bar, u"Retry"));
            QVERIFY(visibleButtonNamed(*panel, u"Retry"));
            return;
        }
        if (phase == u"handshake")
        {
            QTRY_COMPARE(server.versionRequests, 2);
            QCOMPARE(connection.state(), Connection::State::Connecting);
        }
        QVERIFY(visibleLabelContaining(*panel, u"Reconnecting — attempt 1 of 1"));
        QVERIFY(visibleLabelContaining(*panel, u"closed the connection"));
        QVERIFY(visibleButtonNamed(*panel, u"Stop reconnecting"));
        QVERIFY(visibleButtonNamed(*bar, u"Stop reconnecting"));
        const int requests = server.requestCount;
        if (phase == u"manager")
        {
            manager.show();
            QVERIFY(!visibleButtonNamed(manager, u"Connect"));
            auto *stop = visibleButtonNamed(manager, u"Stop reconnecting");
            QVERIFY(stop && stop->isEnabled());
            stop->click();
            manager.reject();
        }
        else
            visibleButtonNamed(phase == u"backoff" ? static_cast<QWidget &>(*panel) : *bar, u"Stop reconnecting")->click();
        QCOMPARE(connection.state(), Connection::State::Disconnected);
        QVERIFY(visibleLabelContaining(*panel, target.name));
        QVERIFY(visibleButtonNamed(*bar, u"Connect"));
        QTest::qWait(400);
        QCOMPARE(server.requestCount, requests);
    }
    void failureReasonsChoosePrimaryActions_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("reason");
        QTest::newRow("network") << u"network"_s << u"Retry"_s << u"Server unreachable"_s;
        QTest::newRow("credentials") << u"credentials"_s << u"Re-authenticate…"_s << u"Credentials rejected"_s;
        QTest::newRow("expired") << u"expired"_s << u"Re-authenticate…"_s << u"Session expired"_s;
        QTest::newRow("certificate") << u"certificate"_s << u"View certificate problem"_s << u"Certificate problem"_s;
        QTest::newRow("invalid-response") << u"invalid-response"_s << u"View details"_s << u"Unexpected server response"_s;
        QTest::newRow("access-denied") << u"access-denied"_s << u"View details"_s << u"Access denied"_s;
    }
    void failureReasonsChoosePrimaryActions()
    {
        QFETCH(QString, scenario);
        QFETCH(QString, action);
        QFETCH(QString, reason);
        const bool certificate = scenario == u"certificate"_s;
        FakeServer server;
        if (scenario == u"network") server.failVersion = true;
        if (scenario == u"credentials") server.requiredApiKey = "correct-key";
        if (scenario == u"invalid-response") server.syncBody = "{invalid";
        if (scenario == u"access-denied") server.rejectAuthentication = true;

        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        UntrustedTlsServer tlsServer;
        if (certificate)
        {
            QVERIFY(QSslSocket::supportsSsl());
            configuration.setLocalCertificate(QSslCertificate(TEST_CERTIFICATE));
            configuration.setPrivateKey(QSslKey(TEST_CERTIFICATE_KEY, QSsl::Rsa));
            QVERIFY(!configuration.localCertificate().isNull() && !configuration.privateKey().isNull());
            tlsServer.setSslConfiguration(configuration);
            QVERIFY(tlsServer.listen(QHostAddress::LocalHost));
        }

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Reason target"_s, .host = u"127.0.0.1"_s,
            .port = certificate ? tlsServer.serverPort() : server.serverPort(), .https = certificate,
            .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false,
            .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));
        const auto savedSettings = [&settings]
        {
            QFile file(settings.fileName());
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto profileBytesBefore = savedSettings();

        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();

        QString secret = scenario == u"credentials" ? u"wrong-key"_s : u"test-key"_s;
        int prompts = 0;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!prompt) return;
            ++prompts;
            prompt->setTextValue(secret);
            prompt->accept();
        });
        answer.start(10);

        manager.startInlineProfile(profile.id, &window);
        auto *add = actionNamed(window, u"Add Torrent File..."_s);
        QVERIFY(add);
        const auto expectedState = (scenario == u"credentials" || scenario == u"expired")
            ? Connection::State::AuthenticationRequired : Connection::State::Failed;
        if (scenario == u"expired")
        {
            QTRY_VERIFY(add->isEnabled());
            server.expireSession = true;
            connection.refresh();
        }
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        QTRY_VERIFY(visibleButtonNamed(*bar, action));
        QVERIFY2(!panel->isVisible(), "A failure must not expand the panel by itself.");
        QVERIFY(bar->statusText().startsWith(u"Not connected"));
        QVERIFY2(bar->statusText().contains(reason), qPrintable(bar->statusText()));
        auto *summaryAction = visibleButtonNamed(*bar, action);
        QVERIFY2(summaryAction, qPrintable(bar->statusText()));

        // The initial credential prompt is the only one: a rejection must not
        // open another credential window on its own.
        QTest::qWait(120);
        QVERIFY(!QApplication::activeModalWidget());
        const int promptsAfterFailure = prompts;

        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY2(visibleButtonNamed(*panel, action), qPrintable(action));

        const auto requestCount = [&]
        {
            return certificate ? tlsServer.connections : server.requestCount;
        };
        if (scenario == u"credentials" || scenario == u"expired")
        {
            server.expireSession = false;
            secret = u"correct-key"_s;
            auto *reauth = visibleButtonNamed(*panel, action);
            QVERIFY(reauth && reauth->isEnabled());
            QTest::mouseClick(reauth, Qt::LeftButton);
            QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Connected, 5000);
            QVERIFY2(prompts > promptsAfterFailure, "The user-initiated re-authentication must ask for new credentials.");
        }
        else if (scenario == u"network")
        {
            QVERIFY(summaryAction->isEnabled());
        }
        else
        {
            const int before = requestCount();
            QTest::mouseClick(visibleButtonNamed(*panel, action), Qt::LeftButton);
            QVERIFY(panel->detailsExpanded());
            QVERIFY(!connection.dataReady());
            const QString advice = certificate ? u"certificate trust settings"_s : u"Check the connection settings"_s;
            QVERIFY2(visibleLabelContaining(*panel, advice), qPrintable(advice));
            QTest::qWait(120);
            QCOMPARE(requestCount(), before);
            QCOMPARE(connection.state(), expectedState);
            for (auto *button : panel->findChildren<QPushButton *>())
            {
                const QString text = button->text().toLower();
                QVERIFY2(!text.contains(u"ignore") && !text.contains(u"bypass") && !text.contains(u"downgrade"),
                    qPrintable(button->text()));
            }
        }
        // Neither re-authenticating nor inspecting a problem may rewrite the
        // saved profile.
        QVERIFY(repository.reload());
        const auto saved = repository.profile(profile.id);
        QVERIFY(saved);
        QCOMPARE(saved->name, profile.name);
        QCOMPARE(saved->host, profile.host);
        QCOMPARE(saved->port, profile.port);
        QVERIFY(!savedSettings().isEmpty());
        QVERIFY(!profileBytesBefore.isEmpty());
    }
    void unconfirmedWritesSurviveRecoveryWithoutReplay_data()
    {
        QTest::addColumn<QString>("loss");
        QTest::newRow("active-end") << u"hold"_s;
        QTest::newRow("network-loss") << u"drop"_s;
    }
    void unconfirmedWritesSurviveRecoveryWithoutReplay()
    {
        QFETCH(QString, loss);
        FakeServer server;
        server.syncBody = R"({"rid":1,"full_update":true,"torrents":{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"name":"Existing task","state":"downloading"}},"server_state":{"queueing":true}})";
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Write target"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QVERIFY(repository.saveProfile(profile));

        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        answer.start(10);
        manager.startInlineProfile(profile.id, &window);
        auto *add = actionNamed(window, u"Add Torrent File..."_s);
        QVERIFY(add);
        QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled(), 5000);
        auto *view = window.taskView();
        QTRY_COMPARE(view->model()->rowCount(), 1);
        view->selectionModel()->select(view->model()->index(0, 0),
            QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        QVERIFY(actionNamed(window, u"Stop"_s)->isEnabled());

        server.holdTaskPosts = loss == u"hold"_s;
        server.dropTaskPosts = loss == u"drop"_s;
        const int writesBefore = server.taskPosts;
        window.runOperation(Remote::Operation::Stop);
        QTRY_COMPARE_WITH_TIMEOUT(server.taskPosts, writesBefore + 1, 3000);
        if (loss == u"drop"_s)
        {
            // The POST was accepted but the connection closed before any reply.
            QTRY_VERIFY_WITH_TIMEOUT(visibleLabelContaining(window, u"Operation result unconfirmed"), 3000);
        }
        connection.disconnectFromServer();
        QCOMPARE(connection.state(), Connection::State::Disconnected);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        QVERIFY(visibleLabelContaining(window, u"Operation result unconfirmed"));
        QVERIFY(visibleButtonNamed(*bar, u"Connect"));
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY(visibleLabelContaining(*panel, u"Operation result unconfirmed"));

        server.holdTaskPosts = false;
        server.dropTaskPosts = false;
        const int postsAtRecovery = server.taskPosts;
        QTest::mouseClick(visibleButtonNamed(*panel, u"Connect"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled(), 5000);
        QCOMPARE(connection.state(), Connection::State::Connected);
        // The server state is shown again, but it never proves the old write
        // succeeded and the write is never replayed.
        QCOMPARE(view->model()->rowCount(), 1);
        QCOMPARE(server.taskPosts, postsAtRecovery);
        QVERIFY(visibleLabelContaining(window, u"Operation result unconfirmed"));
        QVERIFY(visibleLabelContaining(*panel, u"Operation result unconfirmed"));
        auto *dismiss = visibleButtonNamed(*panel, u"Dismiss");
        QVERIFY(dismiss && dismiss->isEnabled());
        QTest::mouseClick(dismiss, Qt::LeftButton);
        QTRY_VERIFY(!visibleLabelContaining(window, u"Operation result unconfirmed"));
    }
    void quickListDisablesEntriesWhenRecoveryStartsWhileOpen()
    {
        FakeServer first, second;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Original session"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        auto b = a;
        b.name = u"Alternate session"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto options = first.options();
        options.profileId = a.id;
        options.profileName = a.name;
        options.retryDelayMs = 1000;
        connection.connectToServer(options);
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        QTRY_VERIFY(visibleLabelContaining(*bar, u"Connected"));
        auto *switchButton = visibleButtonNamed(*bar, u"Switch...");
        QVERIFY(switchButton);
        QTest::mouseClick(switchButton, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QVERIFY(menu->actions().first()->isEnabled() && menu->actions().at(1)->isEnabled());
        first.failSync = true;
        connection.refresh();
        QTRY_VERIFY(visibleButtonNamed(*bar, u"Stop reconnecting"));
        QTRY_VERIFY2(!menu->actions().first()->isEnabled() && !menu->actions().at(1)->isEnabled(),
            "An already open quick list must reflect the shared attempt interlock");
        for (auto *action : menu->actions())
            QVERIFY(!action->text().contains(u"(Current)"));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTest::mouseClick(visibleButtonNamed(*bar, u"Stop reconnecting"), Qt::LeftButton);
        QCOMPARE(second.requestCount, 0);
    }

    void quickListPreservesSingleSession_data()
    {
        QTest::addColumn<QString>("outcome");
        QTest::newRow("credentials-cancelled-before-switch") << u"credentials"_s;
        QTest::newRow("switch-fails-no-fallback") << u"failure"_s;
        QTest::newRow("switch-cancelled-no-fallback") << u"cancel"_s;
    }
    void quickListPreservesSingleSession()
    {
        QFETCH(QString, outcome);
        FakeServer first, second;
        second.timeoutVersion = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Original session"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        b.name = u"Destination session"_s;
        b.port = second.serverPort();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        int prompts = 0, unexpectedDialogs = 0;
        bool cancelCredentials = false, oldSessionVisibleDuringCredentials = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                ++prompts;
                if (prompts == 2)
                    oldSessionVisibleDuringCredentials = visibleLabelContaining(*bar, u"Connected")
                        && second.requestCount == 0;
                if (cancelCredentials) prompt->reject();
                else { prompt->setTextValue(u"test-key"_s); prompt->accept(); }
            }
            else if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            { ++unexpectedDialogs; dialog->reject(); }
        });
        answer.start(10);
        manager.startInlineProfile(a.id, &window);
        QTRY_VERIFY(visibleLabelContaining(*bar, u"Connected"));
        QCOMPARE(prompts, 1);
        auto *switchButton = visibleButtonNamed(*bar, u"Switch...");
        QVERIFY(switchButton && switchButton->isEnabled());
        QVERIFY(!visibleButtonNamed(*bar, u"Disconnect"));
        cancelCredentials = outcome == u"credentials";
        QTest::mouseClick(switchButton, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QAction *destination = nullptr;
        for (auto *action : menu->actions())
            if (action->text().startsWith(b.name)) destination = action;
        QVERIFY(destination && destination->isEnabled());
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(destination).center());
        QTRY_VERIFY(!menu->isVisible());
        QCOMPARE(prompts, 2);
        QVERIFY(oldSessionVisibleDuringCredentials);
        QCOMPARE(unexpectedDialogs, 0);
        QVERIFY(window.isEnabled() && !manager.isVisible());
        if (cancelCredentials)
        {
            QVERIFY(visibleLabelContaining(*bar, u"Connected"));
            QCOMPARE(second.requestCount, 0);
            QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
            QVERIFY(panel->isVisible());
            QVERIFY(visibleLabelContaining(*panel, a.name));
            QVERIFY(visibleButtonNamed(*panel, u"Disconnect"));
            return;
        }
        QTRY_COMPARE(second.versionRequests, 1);
        const int oldRequests = first.requestCount;
        auto *cancel = visibleButtonNamed(*bar, u"Cancel connection");
        QVERIFY(cancel && cancel->isEnabled());
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY(visibleLabelContaining(*panel, u"Switching"));
        QVERIFY(visibleLabelContaining(*panel, b.name));
        QVERIFY(!visibleButtonNamed(*panel, u"Disconnect"));
        QTest::keyClick(panel, Qt::Key_Escape);
        QVERIFY(!panel->isVisible());
        // Pending attempts offer cancellation, not a second profile-list entry.
        // Already-open lists becoming disabled are covered by
        // quickListDisablesEntriesWhenRecoveryStartsWhileOpen.
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && !summary->menu());
        QVERIFY(!visibleButtonNamed(*bar, u"Switch..."));
        QTest::keyClick(summary, Qt::Key_Return);
        QVERIFY(panel->isVisible());
        QVERIFY(visibleButtonNamed(*panel, u"Cancel connection"));
        QTest::keyClick(panel, Qt::Key_Escape);
        QCOMPARE(second.versionRequests, 1);
        QCOMPARE(first.requestCount, oldRequests);
        if (outcome == u"failure")
        {
            second.timeoutVersion = false;
            second.failVersion = true;
            // End the pending request with a real transport failure.
            for (auto *socket : second.findChildren<QTcpSocket *>())
                socket->abort();
            QTRY_VERIFY(visibleLabelContaining(*bar, u"Not connected"));
            QVERIFY(visibleButtonNamed(*bar, u"Retry"));
        }
        else
        {
            QTest::mouseClick(cancel, Qt::LeftButton);
            QTRY_VERIFY(visibleLabelContaining(*bar, u"Not connected"));
            QVERIFY(visibleButtonNamed(*bar, u"Connect"));
        }
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY(visibleLabelContaining(*panel, b.name));
        QVERIFY(visibleLabelContaining(*panel, QString::number(second.serverPort())));
        QVERIFY(!visibleButtonNamed(*panel, u"Disconnect"));
        QVERIFY(!summary->accessibleName().contains(u"Connected"));
        QVERIFY(visibleButtonNamed(*panel, outcome == u"failure" ? u"Retry" : u"Connect"));
        QTest::qWait(150);
        QCOMPARE(first.requestCount, oldRequests);
        QCOMPARE(prompts, 2);
        QCOMPARE(unexpectedDialogs, 0);
    }

    void quickSwitchWhileFirstSyncPending()
    {
        FakeServer first, second;
        first.versionForbiddenUntilLogin = true;
        first.holdSync = true;
        second.holdSync = true;
        QTemporaryDir temporary;
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile a {.name = u"Synchronizing A"_s, .host = u"127.0.0.1"_s,
            .port = first.serverPort(), .username = u"user"_s,
            .authentication = Remote::Authentication::UsernamePassword,
            .rememberCredentials = false, .autoReconnect = false};
        auto b = a;
        b.name = u"Destination B"_s;
        b.port = second.serverPort();
        b.authentication = Remote::Authentication::ApiKey;
        b.username.clear();
        QVERIFY(repository.saveProfile(a) && repository.saveProfile(b));
        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        int prompts = 0;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            { ++prompts; prompt->setTextValue(u"secret"_s); prompt->accept(); }
        });
        answer.start(10);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        manager.startInlineProfile(a.id, &window);
        QTRY_VERIFY(first.syncRequestCount > 0);
        // Explicit login acknowledgement ends the attempt even though data is
        // not ready yet, so the summary already offers switching.
        QTRY_VERIFY(visibleLabelContaining(*bar, u"Connected · Synchronizing"));
        QCOMPARE(prompts, 1);
        auto *add = actionNamed(window, u"Add Torrent File..."_s);
        QVERIFY(add && !add->isEnabled());
        auto *switchButton = visibleButtonNamed(*bar, u"Switch...");
        QVERIFY2(switchButton, "A confirmed session offers switching before its first sync completes");
        QTest::mouseClick(bar->findChild<QToolButton *>(), Qt::LeftButton);
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(panel && panel->isVisible());
        QVERIFY(visibleButtonNamed(*panel, u"Disconnect"));
        QVERIFY(!visibleButtonNamed(*panel, u"Cancel connection"));
        QTest::keyClick(panel, Qt::Key_Escape);
        QVERIFY(!panel->isVisible());

        QTest::mouseClick(switchButton, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QAction *current = nullptr;
        QAction *destination = nullptr;
        for (auto *action : menu->actions())
        {
            if (action->text().startsWith(a.name)) current = action;
            if (action->text().startsWith(b.name)) destination = action;
        }
        QVERIFY(current && current->text().contains(u"(Current)"));
        QVERIFY2(destination && destination->isEnabled(),
            "Switching must stay available while the first sync of the confirmed session is pending");
        const int firstRequests = first.requestCount;
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(destination).center());
        QTRY_COMPARE_WITH_TIMEOUT(second.versionRequests, 1, 3000);
        QCOMPARE(prompts, 2);
        QCOMPARE(first.requestCount, firstRequests);
        QTRY_VERIFY(second.syncRequestCount > 0);
        // The data-ready gate stays closed until the new session's first sync.
        QVERIFY(!actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        QVERIFY(second.releaseSync());
        QTRY_VERIFY(visibleLabelContaining(*bar, u"Connected"));
        QTRY_VERIFY(!visibleLabelContaining(*bar, u"Synchronizing"));
        QVERIFY(actionNamed(window, u"Add Torrent File..."_s)->isEnabled());
        QVERIFY(visibleButtonNamed(*bar, u"Switch..."));
        QVERIFY(second.syncRequestCount > 0);
        QCOMPARE(first.requestCount, firstRequests);
    }

    void compactSwitch_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *scenario : {"success", "cancel", "escape", "close", "failure", "credential-cancel"})
            QTest::newRow(scenario) << QString::fromLatin1(scenario);
    }
    void compactSwitch()
    {
        QFETCH(QString, scenario);
        QTranslator translator;
        QVERIFY(translator.load(u":/qbitra/translations/qbitra_zh_CN.qm"_s));
        qApp->installTranslator(&translator);
        FakeServer server;
        server.syncDelayMs = 350;
        server.holdSync = scenario == u"cancel" || scenario == u"escape" || scenario == u"close";
        server.failVersion = scenario == u"failure";
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"<Home> 测试服务端"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Connection connection;
        QSignalSpy synchronized(&connection, &Connection::synchronized);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        Remote::MainWindow window(&connection, nullptr, &settings);
        window.show();
        auto *bar = window.findChild<Remote::ConnectionBar *>();
        auto *panel = window.findChild<Remote::ConnectionPanel *>();
        QVERIFY(bar && panel);
        connect(&window, &Remote::MainWindow::connectionProfileRequested, &manager,
            [&](const QString &id) { manager.startInlineProfile(id, &window); });
        bool unexpectedDialog = false;
        int prompts = 0;
        QTimer poll;
        connect(&poll, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                ++prompts;
                if (scenario == u"credential-cancel") prompt->reject();
                else { prompt->setTextValue(u"test-key"_s); prompt->accept(); }
            }
            else if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            {
                unexpectedDialog = true;
                dialog->reject();
            }
        });
        poll.start(10);
        auto *summary = bar->findChild<QToolButton *>();
        QVERIFY(summary && !summary->menu());
        auto *primary = visibleButtonNamed(*bar, u"选择连接…");
        QVERIFY(primary);
        QTest::mouseClick(primary, Qt::LeftButton);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        auto *choose = menu->actions().first();
        QVERIFY(choose->text().startsWith(profile.name));
        QVERIFY(choose->text().contains(Remote::serverProfileEndpoint(profile)));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(choose).center());
        QVERIFY(!unexpectedDialog);
        QCOMPARE(prompts, 1);
        QVERIFY(!manager.isVisible() && !QApplication::activeModalWidget());
        QVERIFY(window.isVisible() && window.isEnabled());
        if (scenario == u"credential-cancel")
        {
            QCOMPARE(connection.state(), Connection::State::Disconnected);
            QCOMPARE(server.requestCount, 0);
            return;
        }
        QTest::mouseClick(summary, Qt::LeftButton);
        QVERIFY(panel->isVisible());
        QVERIFY(visibleLabelContaining(*panel, profile.name));
        if (scenario == u"failure")
        {
            QTRY_COMPARE(connection.state(), Connection::State::Failed);
            QVERIFY(visibleButtonNamed(*bar, u"重试"));
            QVERIFY(visibleButtonNamed(*panel, u"重试"));
            QVERIFY(visibleLabelContaining(*panel, u"服务器意外关闭了连接。"));
        }
        else
        {
            QTRY_COMPARE(server.syncRequestCount, 1);
            QVERIFY(synchronized.isEmpty());
            QVERIFY(repository.reload() && repository.recentProfileId().isEmpty());
            QVERIFY(visibleLabelContaining(*panel, u"连接中"));
            QVERIFY(visibleButtonNamed(*bar, u"取消连接"));
            QVERIFY(visibleButtonNamed(*panel, u"取消连接"));
            if (scenario == u"cancel")
            {
                visibleButtonNamed(*panel, u"取消连接")->click();
                QCOMPARE(connection.state(), Connection::State::Disconnected);
                QVERIFY(visibleButtonNamed(*bar, u"连接"));
                QVERIFY(visibleButtonNamed(*panel, u"连接"));
                QVERIFY(visibleLabelContaining(*panel, profile.name));
                const int requests = server.requestCount;
                QVERIFY(server.releaseSync());
                QTest::qWait(200);
                QCOMPARE(server.requestCount, requests);
                QVERIFY(synchronized.isEmpty());
            }
            else
            {
                if (server.holdSync)
                {
                    if (scenario == u"escape") QTest::keyClick(panel, Qt::Key_Escape);
                    else panel->close();
                    QVERIFY(!panel->isVisible());
                    QTest::mouseClick(summary, Qt::LeftButton);
                    QVERIFY(visibleButtonNamed(*panel, u"取消连接"));
                    QVERIFY(server.releaseSync());
                }
                QTRY_COMPARE(synchronized.size(), 1);
                QCOMPARE(connection.state(), Connection::State::Connected);
                QVERIFY(repository.reload());
                QCOMPARE(repository.recentProfileId(), profile.id);
                manager.startInlineProfile(profile.id, &window);
                QCOMPARE(synchronized.size(), 1);
                manager.show();
                QVERIFY(manager.findChild<QListView *>()->isVisible());
                manager.reject();
                QCOMPARE(connection.state(), Connection::State::Connected);
            }
        }
        QVERIFY(!unexpectedDialog);
        QCOMPARE(prompts, 1);
        qApp->removeTranslator(&translator);
    }
    void reopenedManagerSwitchesOneSessionAtATime_data()
    {
        QTest::addColumn<bool>("failSwitch");
        QTest::addColumn<bool>("networkFailure");
        QTest::newRow("cancel-and-choose-again") << false << false;
        QTest::newRow("failure-and-close") << true << false;
        QTest::newRow("network-failure-and-choose-again") << false << true;
    }
    void reopenedManagerSwitchesOneSessionAtATime()
    {
        QFETCH(bool, failSwitch);
        QFETCH(bool, networkFailure);
        FakeServer firstServer;
        FakeServer secondServer;
        QTcpSocket unreachable;
        secondServer.holdSync = true;
        secondServer.expireSession = failSwitch;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile first {.name = u"First profile"_s, .host = u"127.0.0.1"_s,
            .port = firstServer.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoReconnect = false, .isDefault = true};
        auto second = first;
        second.name = u"Second profile"_s;
        second.port = secondServer.serverPort();
        second.isDefault = false;
        if (networkFailure)
        {
            // Reserve a loopback port without listening on it.
            QVERIFY(unreachable.bind(QHostAddress::LocalHost, 0, QAbstractSocket::DontShareAddress));
            second.port = unreachable.localPort();
            second.autoReconnect = true;
        }
        QString error;
        QVERIFY2(repository.saveProfile(first, {}, &error), qPrintable(error));
        QVERIFY2(repository.saveProfile(second, {}, &error), qPrintable(error));

        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&manager, &QDialog::accepted, &window, &QWidget::show);
        connect(&window, &Remote::MainWindow::connectionRequested, &manager, &QDialog::open);
        QSignalSpy accepted(&manager, &QDialog::accepted);
        bool provideCredential = true;
        bool sawErrorDialog = false;
        int rejectedPrompts = 0;
        QTimer promptAnswer;
        connect(&promptAnswer, &QTimer::timeout, &manager, [&]
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                if (provideCredential)
                {
                    prompt->setTextValue(u"test-key"_s);
                    prompt->accept();
                }
                else
                {
                    ++rejectedPrompts;
                    prompt->reject();
                }
            }
            else if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()); networkFailure && message)
            {
                sawErrorDialog = true;
                message->reject();
            }
        });
        promptAnswer.start(10);
        manager.show();
        auto *connectButton = visibleButtonNamed(manager, u"Connect");
        QVERIFY(connectButton);
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(accepted.size(), 1, 3000);
        QVERIFY(window.isVisible());
        QCOMPARE(connection.serverDisplayName(), first.name);

        auto *bar = window.findChild<Remote::ConnectionBar *>();
        QVERIFY(bar);
        auto *serverButton = bar->findChild<QToolButton *>();
        QVERIFY(serverButton && serverButton->isVisible());
        QTest::mouseClick(serverButton, Qt::LeftButton);
        auto *panel = window.findChild<QWidget *>(u"connectionPanel"_s);
        QVERIFY(panel && panel->isVisible());
        auto *manage = visibleButtonNamed(*panel, u"Manage connections...");
        QVERIFY(manage);
        QTest::mouseClick(manage, Qt::LeftButton);
        QTRY_VERIFY(manager.isVisible());
        auto *list = manager.findChild<QListView *>();
        auto *filter = manager.findChild<QLineEdit *>();
        auto *sort = manager.findChild<QComboBox *>();
        QVERIFY(list && filter && sort && filter->isVisible() && sort->isVisible());
        QTest::keyClick(list, Qt::Key_End);
        QVERIFY(list->currentIndex().data().toString().startsWith(second.name));
        QCOMPARE(connection.state(), Connection::State::Connected);
        QCOMPARE(connection.serverDisplayName(), first.name);
        QCOMPARE(secondServer.requestCount, 0);

        provideCredential = false;
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QCOMPARE(rejectedPrompts, 1);
        QCOMPARE(connection.state(), Connection::State::Connected);
        QCOMPARE(connection.serverDisplayName(), first.name);
        QCOMPARE(secondServer.requestCount, 0);

        provideCredential = true;
        QTest::mouseClick(connectButton, Qt::LeftButton);
        if (networkFailure)
        {
            QTRY_VERIFY_WITH_TIMEOUT(visibleLabelContaining(manager, u"Retrying"), 20000);
            const auto *stop = visibleButtonNamed(manager, u"Stop reconnecting");
            QVERIFY(stop && stop->isEnabled());
        }
        else
            QTRY_COMPARE_WITH_TIMEOUT(secondServer.syncRequestCount, 1, 3000);
        const auto *switchStatus = visibleLabelContaining(manager, u"Switching to");
        QVERIFY2(switchStatus && switchStatus->text().contains(second.name), "The pending switch must identify its target");
        QVERIFY(!list->isEnabled() && !filter->isEnabled() && !sort->isEnabled());
        QCOMPARE(connection.serverDisplayName(), second.name);
        QVERIFY(connection.state() != Connection::State::Connected);
        QCOMPARE(accepted.size(), 1);
        const int firstRequests = firstServer.requestCount;
        const auto firstIndex = list->model()->index(0, 0);
        QTest::mouseDClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualRect(firstIndex).center());
        QTest::keyClick(list, Qt::Key_Home);
        QTest::keyClick(list, Qt::Key_Return);
        QVERIFY(list->currentIndex().data().toString().startsWith(second.name));
        QCOMPARE(firstServer.requestCount, firstRequests);

        if (networkFailure)
        {
            QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Failed, 100000);
            const auto *status = visibleLabelContaining(manager, u"The connection was refused.");
            QVERIFY2(status && status->text().contains(second.name), "The unavailable server's profile must be identified inline");
            QVERIFY(!sawErrorDialog);
            QVERIFY(connectButton->isEnabled());
            QCOMPARE(connectButton->text(), u"Connect"_s);
            QCOMPARE(accepted.size(), 1);
            QCOMPARE(firstServer.requestCount, firstRequests);
        }
        else if (failSwitch)
        {
            QVERIFY(secondServer.releaseSync());
            QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::AuthenticationRequired, 3000);
            QTRY_VERIFY(visibleButtonNamed(manager, u"Connect"));
        }
        else
        {
            auto *cancel = visibleButtonNamed(manager, u"Cancel connection");
            QVERIFY(cancel && cancel->isEnabled());
            QTest::mouseClick(cancel, Qt::LeftButton);
            QCOMPARE(connection.state(), Connection::State::Disconnected);
            QVERIFY(visibleLabelContaining(manager, u"Connection canceled."));
        }
        QVERIFY(manager.isVisible() && list->isEnabled() && filter->isEnabled() && sort->isEnabled());
        QVERIFY(list->currentIndex().data().toString().startsWith(second.name));
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QCOMPARE(repository.recentProfileId(), first.id);

        if (failSwitch)
        {
            QTest::keyClick(&manager, Qt::Key_Escape);
            QTest::qWait(100);
            QCOMPARE(manager.result(), int(QDialog::Rejected));
            QVERIFY(!manager.isVisible() && window.isVisible());
            QCOMPARE(firstServer.requestCount, firstRequests);
            QCOMPARE(connection.state(), Connection::State::AuthenticationRequired);
            return;
        }

        if (networkFailure)
        {
            QTest::mouseClick(connectButton, Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(visibleLabelContaining(manager, u"Retrying"), 20000);
            auto *stop = visibleButtonNamed(manager, u"Stop reconnecting");
            QVERIFY(stop && stop->isEnabled());
            QTest::mouseClick(stop, Qt::LeftButton);
            QVERIFY(visibleLabelContaining(manager, u"Connection canceled."));
            QCOMPARE(connection.state(), Connection::State::Disconnected);
            QCOMPARE(firstServer.requestCount, firstRequests);
        }

        firstServer.holdSync = true;
        const int previousSyncs = firstServer.syncRequestCount;
        QTest::keyClick(list, Qt::Key_Home);
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(firstServer.syncRequestCount, previousSyncs + 1, 3000);
        if (!networkFailure)
        {
            QVERIFY(secondServer.releaseSync());
            QTest::qWait(100);
        }
        QVERIFY(manager.isVisible());
        QCOMPARE(accepted.size(), 1);
        const auto *syncStatus = visibleLabelContaining(manager, u"Synchronizing");
        QVERIFY(syncStatus && syncStatus->text().contains(first.name));
        QVERIFY(firstServer.releaseSync());
        QTRY_COMPARE_WITH_TIMEOUT(accepted.size(), 2, 3000);
        QVERIFY(!manager.isVisible() && window.isVisible());
        QCOMPARE(connection.serverDisplayName(), first.name);
    }
    void managerShowsCertificateDetailsOnlyOnDemand()
    {
        QVERIFY(QSslSocket::supportsSsl());
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.setLocalCertificate(QSslCertificate(TEST_CERTIFICATE));
        configuration.setPrivateKey(QSslKey(TEST_CERTIFICATE_KEY, QSsl::Rsa));
        QVERIFY(!configuration.localCertificate().isNull() && !configuration.privateKey().isNull());
        UntrustedTlsServer server;
        server.setSslConfiguration(configuration);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        FakeServer otherServer;

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Untrusted HTTPS"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .https = true, .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .isDefault = true};
        Remote::ServerProfile other {.name = u"Other connection"_s, .host = u"127.0.0.1"_s,
            .port = otherServer.serverPort(), .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        QVERIFY(repository.saveProfile(profile));
        QVERIFY(repository.saveProfile(other));
        const auto readSettings = [&settings]
        {
            QFile file(settings.fileName());
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto originalSettings = readSettings();
        QVERIFY(!originalSettings.isEmpty());

        Connection connection;
        QSignalSpy errors(&connection, &Connection::errorOccurred);
        QSignalSpy synchronized(&connection, &Connection::synchronized);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        const auto testKey = u"fixture-key-only"_s;
        QTimer modalGuard;
        bool suppliedCredential = false;
        bool editedEndpoint = false;
        bool unexpectedModal = false;
        connect(&modalGuard, &QTimer::timeout, &manager, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || (dialog == &manager))
                return;
            if (auto *prompt = qobject_cast<QInputDialog *>(dialog); prompt && !suppliedCredential)
            {
                suppliedCredential = true;
                prompt->setTextValue(testKey);
                prompt->accept();
            }
            else if (dialog->windowTitle() == u"Edit remote connection")
            {
                auto *buttons = dialog->findChild<QDialogButtonBox *>();
                for (auto *edit : dialog->findChildren<QLineEdit *>())
                {
                    if (buttons && edit->placeholderText() == u"/qbittorrent")
                    {
                        edit->setText(u"/updated"_s);
                        editedEndpoint = true;
                        buttons->button(QDialogButtonBox::Save)->click();
                        return;
                    }
                }
                dialog->reject();
            }
            else
            {
                unexpectedModal = true;
                dialog->reject();
            }
        });
        modalGuard.start(10);
        manager.show();
        const bool native = QGuiApplication::platformName() == u"windows";
        if (native)
        {
            const auto metrics = manager.fontMetrics();
            manager.resize(manager.minimumSizeHint() + QSize(8 * metrics.averageCharWidth(), 5 * metrics.lineSpacing()));
            QVERIFY(QTest::qWaitForWindowExposed(&manager));
        }
        auto *list = manager.findChild<QListView *>();
        QVERIFY(list && list->isVisible());
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 5000);
        QCOMPARE(connection.state(), Connection::State::Failed);
        QCOMPARE(qvariant_cast<Connection::Failure>(errors.first().at(0)), Connection::Failure::TLSCertificate);
        const QString reason = errors.first().at(1).toString();
        QVERIFY2(reason.contains(u"TLS certificate verification failed:"), qPrintable(reason));
        QVERIFY(synchronized.isEmpty());
        QCOMPARE(server.connections, 1);
        QCOMPARE(server.applicationReads, 0);
        QVERIFY(suppliedCredential && !unexpectedModal);
        QVERIFY(manager.isVisible() && list->isEnabled());
        QVERIFY(list->currentIndex().data().toString().startsWith(profile.name));
        const auto *summary = visibleLabelContaining(manager, u"TLS certificate verification failed.");
        QVERIFY2(summary && !summary->text().contains(reason), qPrintable(reason));
        auto *detailsButton = visibleButtonNamed(manager, u"Show certificate details");
        QVERIFY(detailsButton && detailsButton->isEnabled());
        auto *details = manager.findChild<QPlainTextEdit *>();
        QVERIFY(details && !details->isVisible());

        QVERIFY(Test::tabTo(manager, detailsButton));
        QTest::keyClick(detailsButton, Qt::Key_Return);
        QVERIFY(details->isVisible() && details->isReadOnly());
        QVERIFY(details->toPlainText().contains(reason));
        QVERIFY(details->toPlainText().contains(u"system's certificate trust settings"));
        QVERIFY(!details->toPlainText().contains(testKey));
        QVERIFY(!summary->text().contains(testKey));
        if (native)
        {
            const auto fits = [&manager](const QWidget *widget)
            {
                return manager.rect().contains(QRect(widget->mapTo(&manager, QPoint()), widget->size()))
                    && !widget->visibleRegion().isEmpty();
            };
            const auto *connectButton = visibleButtonNamed(manager, u"Connect");
            QVERIFY(connectButton);
            QTRY_VERIFY(fits(summary) && fits(detailsButton) && fits(details) && fits(connectButton));
            QVERIFY(summary->height() >= summary->heightForWidth(summary->width()));
            const auto *scrollBar = details->verticalScrollBar();
            QTRY_VERIFY(scrollBar->maximum() > 0);
            QVERIFY(Test::tabTo(manager, details));
            QCOMPARE(scrollBar->value(), 0);
            for (int page = 0; (page < scrollBar->maximum()) && (scrollBar->value() < scrollBar->maximum()); ++page)
                QTest::keyClick(details, Qt::Key_PageDown);
            QCOMPARE(scrollBar->value(), scrollBar->maximum());
        }
        QVERIFY(Test::tabTo(manager, detailsButton));
        QTest::keyClick(detailsButton, Qt::Key_Space);
        QVERIFY(!details->isVisible());
        QTest::keyClick(detailsButton, Qt::Key_Return);
        QVERIFY(details->isVisible());
        QVERIFY(Test::tabTo(manager, list));
        QCOMPARE(readSettings(), originalSettings);
        auto *more = visibleButtonNamed(manager, u"More actions");
        QVERIFY(more && more->menu());
        QAction *editAction = nullptr;
        for (auto *action : more->menu()->actions())
            if (action->text() == u"Edit…") editAction = action;
        QVERIFY(editAction && editAction->isEnabled());
        editAction->trigger();
        QVERIFY(editedEndpoint);
        QVERIFY(list->currentIndex().data().toString().startsWith(profile.name));
        QVERIFY(list->currentIndex().data().toString().contains(u"/updated"));
        QVERIFY(!detailsButton->isVisible() && !details->isVisible());
        QVERIFY(!visibleLabelContaining(manager, u"TLS certificate verification failed."));

        QTest::keyClick(list, Qt::Key_End);
        QVERIFY(list->currentIndex().data().toString().startsWith(other.name));
        QVERIFY(!detailsButton->isVisible() && !details->isVisible());
        QVERIFY(!visibleLabelContaining(manager, u"TLS certificate verification failed."));
        QTest::keyClick(list, Qt::Key_Escape);
        QVERIFY(!manager.isVisible());

        QTest::qWait(50);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(server.connections, 1);
        QCOMPARE(server.applicationReads, 0);
        QCOMPARE(otherServer.requestCount, 0);
        QVERIFY(!unexpectedModal);
    }
    void managerRequiresExplicitReauthenticationAfterSavedCredentialRejection_data()
    {
        QTest::addColumn<bool>("apiKey");
        QTest::addColumn<bool>("editDuringPrompt");
        QTest::newRow("login") << false << false;
        QTest::newRow("api-key-401") << true << false;
        QTest::newRow("external-edit-while-prompting") << true << true;
    }
    void managerRequiresExplicitReauthenticationAfterSavedCredentialRejection()
    {
        QFETCH(bool, apiKey);
        QFETCH(bool, editDuringPrompt);
        if (!Remote::CredentialStore::isAvailable())
            QSKIP("Secure credential storage is unavailable on this platform.");

        FakeServer server;
        server.versionForbiddenUntilLogin = !apiKey;
        server.holdSync = true;
        const auto uniqueValue = [] { return QUuid::createUuid().toString(QUuid::WithoutBraces); };
        const QString rejectedSecret = uniqueValue();
        const QString replacement = uniqueValue();
        if (apiKey)
            server.requiredApiKey = replacement.toLatin1();
        else
            server.requiredLoginSecret = replacement.toLatin1();
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile saved {.name = u"Saved credential fixture"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .username = apiKey ? QString() : u"fixture-account"_s,
            .authentication = apiKey ? Remote::Authentication::ApiKey : Remote::Authentication::UsernamePassword,
            .credentialReference = u"cmgr-05-test/"_s + uniqueValue(),
            .rememberCredentials = true, .autoReconnect = false, .isDefault = true};
        Remote::ServerProfile missing {.name = u"New API key fixture"_s, .host = saved.host,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey, .rememberCredentials = false};
        const auto cleanup = qScopeGuard([reference = saved.credentialReference]
        {
            if (!Remote::CredentialStore::remove(reference))
                qWarning("Could not remove the isolated reauthentication test credential.");
        });
        QString error;
        QVERIFY2(repository.saveProfile(saved, rejectedSecret, &error), qPrintable(error));
        QVERIFY2(repository.saveProfile(missing, {}, &error), qPrintable(error));

        Connection connection;
        Remote::MainWindow window(&connection, nullptr, &settings);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        connect(&manager, &QDialog::accepted, &window, &QWidget::show);
        QSignalSpy accepted(&manager, &QDialog::accepted);
        int promptCount = 0;
        int unexpectedDialogs = 0;
        QString promptLabel;
        bool blankMaskedPrompt = false;
        bool submit = false;
        bool changedExternally = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &manager, [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->parentWidget() != &manager)
                return;
            if (auto *prompt = qobject_cast<QInputDialog *>(dialog))
            {
                ++promptCount;
                promptLabel = prompt->labelText();
                blankMaskedPrompt = prompt->textEchoMode() == QLineEdit::Password && prompt->textValue().isEmpty();
                if (submit)
                {
                    if (editDuringPrompt)
                    {
                        QSettings otherSettings(settings.fileName(), QSettings::IniFormat);
                        Remote::ServerProfileRepository otherRepository(&otherSettings);
                        if (auto updated = otherRepository.profile(saved.id))
                        {
                            updated->webUiPath = u"/updated"_s;
                            changedExternally = otherRepository.saveProfile(*updated);
                        }
                    }
                    prompt->setTextValue(replacement);
                    prompt->accept();
                    return;
                }
            }
            else
                ++unexpectedDialogs;
            dialog->reject();
        });
        answer.start(10);
        manager.show();
        auto *list = manager.findChild<QListView *>();
        auto *connectButton = visibleButtonNamed(manager, u"Connect");
        QVERIFY(list && connectButton && connectButton->isEnabled());
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::AuthenticationRequired, 3000);
        QVERIFY(manager.isVisible() && list->isEnabled());
        QVERIFY(list->currentIndex().data().toString().startsWith(saved.name));
        QCOMPARE(promptCount, 0);
        QCOMPARE(unexpectedDialogs, 0);
        QVERIFY(visibleLabelContaining(manager, u"Authentication failed."));
        QVERIFY(!visibleLabelContaining(manager, rejectedSecret));
        QVERIFY(visibleButtonNamed(manager, u"Re-authenticate"));
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QVERIFY(!repository.hasStoredCredential(saved.id));
        QVERIFY(repository.recentProfileId().isEmpty());
        const int rejectedRequests = server.requestCount;

        QTest::keyClick(list, Qt::Key_End);
        QVERIFY(list->currentIndex().data().toString().startsWith(missing.name));
        QVERIFY(!visibleButtonNamed(manager, u"Re-authenticate"));
        QVERIFY(!visibleLabelContaining(manager, u"Authentication failed."));
        QCOMPARE(promptCount, 0);
        QVERIFY(visibleButtonNamed(manager, u"Connect"));
        QTest::mouseClick(connectButton, Qt::LeftButton);
        QCOMPARE(promptCount, 1);
        QCOMPARE(promptLabel, u"API key for %1:"_s.arg(missing.name));
        QVERIFY(blankMaskedPrompt);
        QCOMPARE(server.requestCount, rejectedRequests);

        QTest::keyClick(list, Qt::Key_Home);
        auto *reauthenticate = visibleButtonNamed(manager, u"Re-authenticate");
        QVERIFY(reauthenticate && reauthenticate->isEnabled());
        QTest::keyClick(list, Qt::Key_Return);
        QTest::mouseDClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualRect(list->currentIndex()).center());
        QCOMPARE(promptCount, 1);
        QTest::mouseClick(reauthenticate, Qt::LeftButton);
        QCOMPARE(promptCount, 2);
        QVERIFY(promptLabel.contains(saved.name));
        QVERIFY(blankMaskedPrompt);
        QVERIFY(manager.isVisible() && reauthenticate->isEnabled());
        QVERIFY(list->currentIndex().data().toString().startsWith(saved.name));
        QVERIFY(visibleLabelContaining(manager, u"Authentication failed."));
        QCOMPARE(server.requestCount, rejectedRequests);

        submit = true;
        QTest::mouseClick(reauthenticate, Qt::LeftButton);
        if (editDuringPrompt)
        {
            QVERIFY(changedExternally);
            QCOMPARE(promptCount, 3);
            QCOMPARE(server.requestCount, rejectedRequests);
            QVERIFY(manager.isVisible());
            QVERIFY(list->currentIndex().data().toString().contains(u"/updated"));
            QVERIFY(!visibleButtonNamed(manager, u"Re-authenticate"));
            QVERIFY(!visibleLabelContaining(manager, u"Authentication failed."));
            QCOMPARE(accepted.size(), 0);
            return;
        }
        QTRY_COMPARE_WITH_TIMEOUT(server.syncRequestCount, 1, 3000);
        QCOMPARE(promptCount, 3);
        QCOMPARE(unexpectedDialogs, 0);
        QCOMPARE(accepted.size(), 0);
        QVERIFY(manager.isVisible() && !window.isVisible());
        QVERIFY(!visibleLabelContaining(manager, replacement));
        QVERIFY(!repository.hasStoredCredential(saved.id));
        QVERIFY(server.releaseSync());
        QTRY_COMPARE_WITH_TIMEOUT(accepted.size(), 1, 3000);
        QVERIFY(!manager.isVisible() && window.isVisible());
        QCOMPARE(connection.serverDisplayName(), saved.name);
        QVERIFY2(repository.reload(&error), qPrintable(error));
        QCOMPARE(repository.recentProfileId(), saved.id);
        const auto stored = Remote::CredentialStore::get(saved.credentialReference, &error);
        QVERIFY(stored && stored->secret == replacement);
        QVERIFY2(Remote::CredentialStore::remove(saved.credentialReference, &error), qPrintable(error));
    }
    void managerCanCancelConnectionAttempt_data()
    {
        QTest::addColumn<bool>("startup");
        QTest::newRow("manual") << false;
        QTest::newRow("startup-auto-connect") << true;
    }
    void managerCanCancelConnectionAttempt()
    {
        QFETCH(bool, startup);
        QTranslator translator;
        QVERIFY(translator.load(u":/qbitra/translations/qbitra_zh_CN.qm"_s));
        qApp->installTranslator(&translator);
        FakeServer server;
        server.timeoutVersion = true;
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QSettings settings(temporary.filePath(u"connections.ini"_s), QSettings::IniFormat);
        Remote::ServerProfileRepository repository(&settings);
        Remote::ServerProfile profile {.name = u"Test connection"_s, .host = u"127.0.0.1"_s,
            .port = server.serverPort(), .authentication = Remote::Authentication::ApiKey,
            .rememberCredentials = false, .autoConnectOnStartup = startup, .isDefault = true};
        QString error;
        QVERIFY2(repository.saveProfile(profile, {}, &error), qPrintable(error));
        Connection connection;
        QSignalSpy states(&connection, &Connection::stateChanged);
        Remote::ConnectionManagerDialog manager(&connection, &settings);
        auto *button = manager.findChild<QPushButton *>(u"connectServerProfileButton"_s);
        auto *status = manager.findChild<QLabel *>(u"connectionManagerStatus"_s);
        auto *bar = manager.findChild<QProgressBar *>(u"connectionManagerProgress"_s);
        QVERIFY(bar);
        QVERIFY(bar->isHidden());
        QVERIFY(button);
        QVERIFY(status);
        QTimer promptAnswer;
        connect(&promptAnswer, &QTimer::timeout, &manager, []
        {
            if (auto *prompt = qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
            {
                prompt->setTextValue(u"test-key"_s);
                prompt->accept();
            }
        });
        promptAnswer.start(10);
        bool cancelled = false;
        connect(&connection, &Connection::stateChanged, &manager, [&]
        {
            if ((connection.state() != Connection::State::Connecting) || cancelled)
                return;
            QVERIFY(button->isEnabled());
            QCOMPARE(button->text(), QString(u"取消连接"));
            cancelled = true;

        });
        manager.show();
        if (!startup)
            button->click();
        QTRY_COMPARE_WITH_TIMEOUT(server.requestCount, 1, 2000);
        QVERIFY(bar->isVisible());
        QCOMPARE(manager.focusWidget(), button);
        QTest::keyClick(button, Qt::Key_Space);
        QTRY_COMPARE_WITH_TIMEOUT(connection.state(), Connection::State::Disconnected, 5000);
        QVERIFY(manager.isVisible());
        QVERIFY(bar->isHidden());
        QVERIFY(cancelled);
        QCOMPARE(button->text(), QString(u"连接"));
        QVERIFY(status->text().contains(u"已取消连接"));
        QTest::qWait(450);
        QCOMPARE(countState(states, Connection::State::Connecting), 1);
        QCOMPARE(server.requestCount, 1);
        qApp->removeTranslator(&translator);
    }
};
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    Q_INIT_RESOURCE(qbitra_translations);
    ReconnectChecks checks;
    return QTest::qExec(&checks, argc, argv);
}
#include "reconnect_checks.moc"
