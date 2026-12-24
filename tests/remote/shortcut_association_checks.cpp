// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeView>
#include <windows.h>

#include "gui/properties/proptabbar.h"
#include "remote/appearance.h"
#include "remote/mainwindow.h"
#include "remote/optionsdialog.h"
#include "remote/propertieswidget.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;

class FakeServer : public QTcpServer
{
public:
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
                    if (!input.contains("\r\n\r\n") || socket->property("handled").toBool()) return;
                    socket->setProperty("handled", true);
                    const auto path = input.split(' ').value(1).split('?').first();
                    const bool version = path == "/api/v2/app/version";
                    const bool sync = path == "/api/v2/sync/maindata";
                    QByteArray body;
                    QByteArray status = "200 OK";
                    if (version) body = "v5.3.1";
                    else if (path == "/api/v2/app/webapiVersion") body = "2.16.2";
                    else if (sync) body = R"({"rid":1,"full_update":true,"torrents":{"0123456789012345678901234567890123456789":{"name":"Test torrent","state":"stoppedDL","size":1024}},"server_state":{}})";
                    else body = "Ok.";
                    socket->write("HTTP/1.1 " + status + "\r\nContent-Length: "
                        + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
    }
    Remote::ConnectionOptions options() const
    {
        return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())),
            .apiKey = u"test-key"_s, .requestTimeoutMs = 300,
            .retryDelayMs = 5, .pollIntervalMs = 60000};
    }
};



class Checks : public QObject
{
    Q_OBJECT

public slots:
    void handleSettingsUrl(const QUrl &url) { m_openedUrl = url; }

private slots:
    void shortcuts();
    void associations();

private:
    QUrl m_openedUrl;
};

void Checks::shortcuts()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings settings(dir.filePath(u"ui.ini"_s), QSettings::IniFormat);
    settings.setValue(u"GUI/ConfirmDeletion"_s, false);
    Remote::initializeAppearance(&settings);
    FakeServer server;
    Connection connection;
    Remote::MainWindow window(&connection, nullptr, &settings);
    connection.connectToServer(server.options());
    QTRY_COMPARE(connection.state(), Connection::State::Connected);
    window.resize(1600, 850);
    window.show();
    window.activateWindow();
    QTRY_COMPARE(QApplication::activeWindow(), &window);
    const auto action = [&window](const QString &name) { return window.findChild<QAction *>(name); };
    QCOMPARE(action(u"actionOpen"_s)->shortcut(), QKeySequence(QKeySequence::Open));
    QCOMPARE(action(u"actionCreateTorrent"_s)->shortcut(), QKeySequence(QKeySequence::New));
    QCOMPARE(action(u"actionStatistics"_s)->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_I));
    QCOMPARE(action(u"actionDocumentation"_s)->shortcut(), QKeySequence(QKeySequence::HelpContents));

    QTest::keyClick(&window, Qt::Key_O, Qt::AltModifier);
    auto *options = window.findChild<Remote::OptionsDialog *>();
    QVERIFY(options && options->isVisible());
    options->close();
    window.activateWindow();
    QTRY_COMPARE(QApplication::activeWindow(), &window);

    auto *tabs = window.findChild<QTabWidget *>(u"remoteMainTabs"_s);
    QVERIFY(tabs);
    QTest::keyClick(&window, Qt::Key_3, Qt::AltModifier);
    QCOMPARE(tabs->count(), 2);
    QVERIFY(tabs->currentWidget() != tabs->widget(0));
    QTest::keyClick(&window, Qt::Key_4, Qt::AltModifier);
    QCOMPARE(tabs->count(), 3);
    QVERIFY(tabs->tabText(tabs->currentIndex()).contains(u"Execution Log"));
    QTest::keyClick(&window, Qt::Key_1, Qt::AltModifier);
    QCOMPARE(tabs->currentIndex(), 0);
    QTest::keyClick(&window, Qt::Key_3, Qt::AltModifier);
    QCOMPARE(tabs->count(), 3);
    QVERIFY(tabs->tabText(tabs->currentIndex()).contains(u"RSS"));
    QTest::keyClick(&window, Qt::Key_1, Qt::AltModifier);

    auto *view = window.findChild<QTreeView *>(u"transferList"_s);
    QVERIFY(view);
    QCOMPARE(view->model()->rowCount(), 1);
    const auto torrent = view->model()->index(0, 0);
    view->setCurrentIndex(torrent);
    view->selectionModel()->select(torrent, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    auto *properties = window.findChild<Remote::PropertiesWidget *>();
    properties->setExpanded(true);
    properties->tabBar()->setCurrentIndex(PropTabBar::FilesTab);
    auto *filter = window.findChild<QLineEdit *>(u"torrentFilter"_s);
    auto *filesFilter = properties->findChild<QLineEdit *>(u"remoteContentFilter"_s);
    QVERIFY(filter && filesFilter && filesFilter->isVisible());
    filesFilter->setText(u"sample"_s);
    view->setFocus();
    QVERIFY(filter->isVisible());
    QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier);
    QVERIFY(filter->hasFocus());
    QTest::keyClick(filter, Qt::Key_E, Qt::ControlModifier);
    QVERIFY(filesFilter->hasFocus());
    QCOMPARE(filesFilter->selectedText(), u"sample"_s);
    QTest::keyClick(filesFilter, Qt::Key_E, Qt::ControlModifier);
    QVERIFY(filter->hasFocus());

    view->setFocus();
    QVERIFY(action(u"actionDelete"_s)->isEnabled());
    bool confirmed = false;
    QTimer::singleShot(50, this, [&]
    {
        auto *confirm = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!confirm) return;
        confirmed = confirm->objectName() == u"torrentDeleteConfirmation"
            && confirm->checkBox() && confirm->checkBox()->isChecked()
            && confirm->defaultButton() == confirm->button(QMessageBox::No);
        confirm->done(QMessageBox::No);
    });
    QTest::keyClick(view, Qt::Key_Delete, Qt::ShiftModifier);
    QTest::qWait(80);
    QVERIFY(confirmed);
    QCOMPARE(view->model()->rowCount(), 1);
}

void Checks::associations()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings settings(dir.filePath(u"ui.ini"_s), QSettings::IniFormat);
    Remote::initializeAppearance(&settings);
    Connection connection;
    Remote::OptionsDialog options(&connection, nullptr, &settings);
    options.show();
    const auto button = options.findChild<QPushButton *>(u"buttonOpenDefaultApps"_s);
    const auto legacy = options.findChild<QCheckBox *>(u"checkAssociateMagnetLinks"_s);
    const auto label = options.findChild<QLabel *>(u"labelSetAssoc"_s);
    QVERIFY(button && legacy && label);
    // Associations live on the local Behavior page, which is not the dialog's
    // initial Appearance page; select its navigation row before checking visibility.
    auto *stack = options.findChild<QStackedWidget *>(u"tabOption"_s);
    auto *navigation = options.findChild<QListWidget *>(u"tabSelection"_s);
    QVERIFY(stack && navigation);
    QWidget *page = button;
    while (page && (stack->indexOf(page) < 0))
        page = page->parentWidget();
    QVERIFY(page);
    for (int row = 0; row < navigation->count(); ++row)
    {
        if (navigation->item(row)->data(Qt::UserRole).toInt() == stack->indexOf(page))
        {
            navigation->setCurrentRow(row);
            break;
        }
    }
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    QVERIFY(!legacy->isVisible());
    QVERIFY(label->isVisible() && label->text().contains(u"Qbitra"));

    const auto path = (u"Software\\QbitraAssociationCheck-"_s + QString::number(GetCurrentProcessId())).toStdWString();
    HKEY hive = nullptr;
    HKEY classes = nullptr;
    QCOMPARE(RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &hive, nullptr), ERROR_SUCCESS);
    QCOMPARE(RegCreateKeyExW(hive, L"Software\\Classes", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &classes, nullptr), ERROR_SUCCESS);
    const auto userRedirect = RegOverridePredefKey(HKEY_CURRENT_USER, hive);
    const auto classesRedirect = RegOverridePredefKey(HKEY_CLASSES_ROOT, classes);
    if (userRedirect == ERROR_SUCCESS && classesRedirect == ERROR_SUCCESS)
    {
        QDesktopServices::setUrlHandler(u"ms-settings"_s, this, "handleSettingsUrl");
        button->click();
        QDesktopServices::unsetUrlHandler(u"ms-settings"_s);
    }
    RegOverridePredefKey(HKEY_CLASSES_ROOT, nullptr);
    RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    const auto query = [hive](const wchar_t *key, const wchar_t *name)
    {
        wchar_t buffer[2048] {};
        DWORD size = sizeof(buffer);
        const auto result = RegGetValueW(hive, key, name, RRF_RT_REG_SZ, nullptr, buffer, &size);
        return std::pair {result, QString::fromWCharArray(buffer)};
    };
    const auto torrent = query(L"Software\\Classes\\Qbitra.Torrent\\shell\\open\\command", nullptr);
    const auto magnet = query(L"Software\\Classes\\Qbitra.Magnet\\shell\\open\\command", nullptr);
    const auto marker = query(L"Software\\Classes\\magnet", L"URL Protocol");
    const auto capabilities = query(L"Software\\RegisteredApplications", L"Qbitra");
    const auto fileAssoc = query(L"Software\\Qbitra\\Capabilities\\FileAssociations", L".torrent");
    const auto magnetAssoc = query(L"Software\\Qbitra\\Capabilities\\UrlAssociations", L"magnet");
    const auto extensionDefault = query(L"Software\\Classes\\.torrent", nullptr);
    const auto magnetDefaultCmd = query(L"Software\\Classes\\magnet\\shell\\open\\command", nullptr);
    RegCloseKey(classes);
    RegCloseKey(hive);
    RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());

    QCOMPARE(userRedirect, ERROR_SUCCESS);
    QCOMPARE(classesRedirect, ERROR_SUCCESS);
    QCOMPARE(m_openedUrl, QUrl(u"ms-settings:defaultapps"_s));
    const QString expected = u'"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + uR"(" "%1")"_s;
    QCOMPARE(torrent, std::pair(LONG(ERROR_SUCCESS), expected));
    QCOMPARE(magnet, std::pair(LONG(ERROR_SUCCESS), expected));
    QCOMPARE(marker.first, ERROR_SUCCESS);
    QCOMPARE(capabilities.second, u"Software\\Qbitra\\Capabilities"_s);
    QCOMPARE(fileAssoc.second, u"Qbitra.Torrent"_s);
    QCOMPARE(magnetAssoc.second, u"Qbitra.Magnet"_s);
    QCOMPARE(extensionDefault.first, ERROR_FILE_NOT_FOUND);
    QCOMPARE(magnetDefaultCmd.first, ERROR_FILE_NOT_FOUND);
}

QTEST_MAIN(Checks)
#include "shortcut_association_checks.moc"
