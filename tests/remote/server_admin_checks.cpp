// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAbstractItemModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>
#include <QUrlQuery>
#include <QVBoxLayout>

#include "remote/connection.h"
#include "remote/remotepathdialog.h"
#include "remote/servercookiesdialog.h"
#include "remote/serverpreferenceseditor.h"

using namespace Qt::Literals::StringLiterals;

class ServerAdminChecks : public QObject
{
    Q_OBJECT

    QTcpServer mock;
    Remote::Connection connection;
    QByteArray cookieBody;
    int mailRequests = 0;
    bool sawEmptyInterface = false;
    QString directoryRoot;
    QString directoryChild;
    QStringList directoryRequests;

    void serve(QTcpSocket *socket, const QByteArray &request, const QByteArray &body)
    {
        const auto target = QUrl::fromEncoded(request.split(' ').value(1));
        const auto path = target.path();
        QByteArray response;
        QByteArray status = "200 OK";
        if (path.endsWith(u"/app/version"))
            response = "v5.3.0";
        else if (path.endsWith(u"/app/webapiVersion"))
            response = "2.16.2";
        else if (path.endsWith(u"/sync/maindata"))
            response = R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})";
        else if (path.endsWith(u"/app/buildInfo"))
            response = R"({"libtorrent":"2.1.0"})";
        else if (path.endsWith(u"/app/networkInterfaceList"))
            response = R"([{"name":"Ethernet","value":"eth0"},{"name":"Wi-Fi","value":"wlan0"}])";
        else if (path.endsWith(u"/app/networkInterfaceAddressList"))
        {
            const auto query = QUrlQuery(target);
            const auto iface = query.queryItemValue(u"iface"_s);
            sawEmptyInterface |= query.hasQueryItem(u"iface"_s) && iface.isEmpty();
            response = (iface == u"eth0") ? R"(["192.0.2.2"])" : R"(["198.51.100.3"])";
        }
        else if (path.endsWith(u"/app/getDirectoryContent"))
        {
            const QString directory = QUrlQuery(target).queryItemValue(u"dirPath"_s, QUrl::FullyDecoded);
            directoryRequests.append(directory);
            if (directory == directoryRoot)
                response = QJsonDocument(QJsonArray {directoryChild}).toJson(QJsonDocument::Compact);
            else if (directory == directoryChild)
                response = "[]";
            else
                status = "404 Not Found";
        }
        else if (path.endsWith(u"/app/cookies"))
            response = R"([{"domain":"example.invalid","path":"/","name":"test1","value":"opaque-mock-value","expirationDate":-1},{"domain":"example.invalid","path":"/","name":"test2","value":"remove-me","expirationDate":1750000000}])";
        else if (path.endsWith(u"/app/setCookies") && request.startsWith("POST "))
            cookieBody = body;
        else if (path.endsWith(u"/app/sendTestEmail") && request.startsWith("POST "))
            ++mailRequests;
        else
            status = "404 Not Found";
        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
            + QByteArray::number(response.size()) + "\r\n\r\n" + response);
        socket->disconnectFromHost();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        connect(&mock, &QTcpServer::newConnection, this, [this]
        {
            auto *socket = mock.nextPendingConnection();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket, request = QByteArray() ]() mutable
            {
                request += socket->readAll();
                const auto headerEnd = request.indexOf("\r\n\r\n");
                if (headerEnd < 0)
                    return;
                const auto headers = request.first(headerEnd).split('\n');
                int size = 0;
                for (const auto &header : headers)
                    if (header.toLower().startsWith("content-length:"))
                        size = header.sliced(15).trimmed().toInt();
                if (request.size() >= headerEnd + 4 + size)
                    serve(socket, headers.first().trimmed(), request.sliced(headerEnd + 4, size));
            });
        });
        Remote::ConnectionOptions options;
        options.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(mock.serverPort()));
        options.pollIntervalMs = 5000;
        connection.connectToServer(options);
        QTRY_COMPARE(connection.state(), Remote::Connection::State::Connected);
    }

    void networkAndPreferences()
    {
        QWidget owner;
        auto *layout = new QVBoxLayout(&owner);
        Remote::ServerPreferencesEditor *editor = nullptr;
        editor = new Remote::ServerPreferencesEditor(&owner, &connection, layout, [&]
        {
            editor->setWritable(true);
        });
        editor->display({{u"current_network_interface"_s, u""_s}, {u"current_interface_address"_s, u"203.0.113.20"_s},
            {u"locale"_s, u"xx_XX"_s}, {u"store_search_jobs"_s, false}, {u"store_search_job_results"_s, true}});
        editor->setWritable(true);
        auto *nic = owner.findChild<QComboBox *>(u"serverPreference_current_network_interface"_s);
        auto *address = owner.findChild<QComboBox *>(u"serverPreference_current_interface_address"_s);
        auto *locale = owner.findChild<QComboBox *>(u"serverPreference_locale"_s);
        auto *saveTabs = owner.findChild<QCheckBox *>(u"serverPreference_store_search_jobs"_s);
        auto *saveResults = owner.findChild<QCheckBox *>(u"serverPreference_store_search_job_results"_s);
        QVERIFY(nic && address && locale && saveTabs && saveResults);
        QTRY_VERIFY(nic->findData(u"eth0"_s) >= 0);
        QTRY_VERIFY(address->findData(u"198.51.100.3"_s) >= 0);
        QVERIFY(sawEmptyInterface);
        QVERIFY(editor->changedFields().isEmpty());
        QCOMPARE(address->currentData().toString(), u"203.0.113.20"_s);
        QVERIFY(!saveResults->isEnabled());
        QVERIFY(saveResults->isChecked());
        saveTabs->setChecked(true);
        QVERIFY(saveResults->isEnabled());
        nic->setCurrentIndex(nic->findData(u"eth0"_s));
        QMetaObject::invokeMethod(nic, "activated", Q_ARG(int, nic->currentIndex()));
        QTRY_VERIFY(address->findData(u"192.0.2.2"_s) >= 0);
        address->setEditText(u"192.0.2.81"_s);
        locale->setCurrentIndex(locale->findData(u"zh_CN"_s));
        const auto patch = editor->changedFields();
        QCOMPARE(patch.value(u"current_network_interface"_s).toString(), u"eth0"_s);
        QCOMPARE(patch.value(u"current_interface_address"_s).toString(), u"192.0.2.81"_s);
        QCOMPARE(patch.value(u"locale"_s).toString(), u"zh_CN"_s);
        QVERIFY(patch.value(u"store_search_jobs"_s).toBool());
        QVERIFY(!patch.contains(u"store_search_job_results"_s));
        QVERIFY(editor->editsComplete());
    }

    void remoteDirectoryPaths_data()
    {
        QTest::addColumn<QString>("initialPath");
        QTest::addColumn<QString>("root");
        QTest::addColumn<QString>("child");
        QTest::newRow("posix-listing-backslash") << u"/srv"_s << u"/srv"_s << u"/srv/A\\B"_s;
        QTest::newRow("posix-input-backslash") << u"/srv/A\\B"_s << u"/srv/A\\B"_s << u"/srv/A\\B/child"_s;
        QTest::newRow("windows-drive") << u"C:\\srv"_s << u"C:/srv"_s << u"C:/srv/child"_s;
        QTest::newRow("windows-unc") << u"\\\\server\\share\\srv"_s << u"//server/share/srv"_s << u"//server/share/srv/child"_s;
    }

    void remoteDirectoryPaths()
    {
        QFETCH(QString, initialPath);
        QFETCH(QString, root);
        QFETCH(QString, child);
        directoryRoot = root;
        directoryChild = child;
        directoryRequests.clear();
        Remote::RemotePathDialog dialog(&connection, initialPath);
        dialog.show();
        auto *tree = dialog.findChild<QTreeView *>(u"remoteDirectoryList"_s);
        auto *path = dialog.findChild<QLineEdit *>(u"remoteDirectoryPath"_s);
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(tree && path && buttons);
        QTRY_COMPARE(tree->model()->rowCount(), 1);
        QCOMPARE(directoryRequests, QStringList {root});
        QCOMPARE(dialog.selectedPath(), root);
        QCOMPARE(path->text(), root);
        const QModelIndex index = tree->model()->index(0, 0);
        QCOMPARE(index.data().toString(), child.section(u'/', -1));
        QCOMPARE(index.data(Qt::UserRole).toString(), child);
        QVERIFY(QMetaObject::invokeMethod(tree, "doubleClicked", Qt::DirectConnection, Q_ARG(QModelIndex, index)));
        QTRY_COMPARE(directoryRequests.size(), 2);
        QCOMPARE(directoryRequests.last(), child);
        QTRY_COMPARE(dialog.selectedPath(), child);
        QCOMPARE(path->text(), child);
        QVERIFY(buttons->button(QDialogButtonBox::Ok)->isEnabled());
        buttons->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
    }

    void emailUsesSavedPreferences()
    {
        QWidget owner;
        auto *group = new QGroupBox(&owner);
        group->setObjectName(u"groupMailNotification"_s);
        group->setCheckable(true);
        auto *button = new QPushButton(group);
        button->setObjectName(u"sendTestEmail"_s);
        auto *server = new QLineEdit(group);
        server->setObjectName(u"lineEditSMTPServer"_s);
        auto *layout = new QVBoxLayout(&owner);
        Remote::ServerPreferencesEditor *editor = nullptr;
        editor = new Remote::ServerPreferencesEditor(&owner, &connection, layout, [&]
        {
            editor->setWritable(true);
        });
        editor->display({{u"mail_notification_enabled"_s, true}, {u"mail_notification_smtp"_s, u"mail.example.invalid"_s}});
        editor->setWritable(true);
        QVERIFY(button->isEnabled());
        server->setText(u"changes.example.invalid"_s);
        QVERIFY(!button->isEnabled());
        server->setText(u"mail.example.invalid"_s);
        QVERIFY(button->isEnabled());
        QTimer closeMessage;
        connect(&closeMessage, &QTimer::timeout, &owner, [&owner]
        {
            if (auto *message = owner.findChild<QMessageBox *>())
                message->accept();
        });
        closeMessage.start(20);
        button->click();
        QTRY_COMPARE(mailRequests, 1);
        QTRY_VERIFY(button->isEnabled());
    }

    void cookieValuesAreMaskedAndSessionExpirationIsOmitted()
    {
        Remote::ServerCookiesDialog dialog(&connection);
        dialog.show();
        auto *tree = dialog.findChild<QTreeWidget *>(u"serverCookieList"_s);
        QVERIFY(tree);
        QTRY_COMPARE(tree->topLevelItemCount(), 2);
        for (int column = 0; column < tree->columnCount(); ++column)
            QVERIFY(!tree->topLevelItem(0)->text(column).contains(u"opaque-mock-value"));
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        auto *save = buttons->button(QDialogButtonBox::Save);
        QVERIFY(!save->isEnabled());
        auto *edit = dialog.findChildren<QPushButton *>().at(1);
        bool foundMasked = false;
        QTimer::singleShot(0, &dialog, [&]
        {
            auto *form = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!form)
                return;
            for (auto *line : form->findChildren<QLineEdit *>())
                if (line->echoMode() == QLineEdit::Password && line->text() == u"opaque-mock-value")
                    foundMasked = true;
            form->reject();
        });
        edit->click();
        QVERIFY(foundMasked);
        tree->setCurrentItem(tree->topLevelItem(1));
        auto *remove = dialog.findChildren<QPushButton *>().at(2);
        remove->click();
        QVERIFY(save->isEnabled());
        save->click();
        QTRY_COMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        const auto query = QUrlQuery(QString::fromUtf8(cookieBody));
        const auto cookies = QJsonDocument::fromJson(query.queryItemValue(u"cookies"_s, QUrl::FullyDecoded).toUtf8()).array();
        QCOMPARE(cookies.size(), 1);
        QVERIFY(!cookies.at(0).toObject().contains(u"expirationDate"_s));
        QVERIFY(cookies.at(0).toObject().value(u"value"_s).toString() == u"opaque-mock-value");
    }
};

QTEST_MAIN(ServerAdminChecks)
#include "server_admin_checks.moc"

