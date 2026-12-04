// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>

#include "remote/connection.h"
#include "remote/torrentexportdialog.h"
#include "remote/torrentsharelimitsdialog.h"

using namespace Qt::Literals::StringLiterals;
using namespace Remote;

namespace
{
    const QString A(40, u'a');
    const QString B(40, u'b');
    const QString C(40, u'c');
    const QString D(40, u'd');

    class Server : public QTcpServer
    {
    public:
        QList<QString> reads;
        QList<QUrlQuery> writes;
        QStringList exports;
        bool omitFromReadback = false;

        Server()
        {
            if (!listen(QHostAddress::LocalHost))
                qFatal("Could not listen");
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (hasPendingConnections())
                {
                    auto *socket = nextPendingConnection();
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, this, [this, socket]
                    {
                        const QByteArray input = socket->property("input").toByteArray() + socket->readAll();
                        socket->setProperty("input", input);
                        const qsizetype end = input.indexOf("\r\n\r\n");
                        if (end < 0)
                            return;
                        qsizetype length = 0;
                        for (const auto &line : input.first(end).split('\n'))
                        {
                            if (line.toLower().startsWith("content-length:"))
                                length = line.sliced(15).trimmed().toLongLong();
                        }
                        if (input.size() < (end + 4 + length))
                            return;
                        const QUrl url = QUrl::fromEncoded(input.split(' ').at(1));
                        const QUrlQuery query(url);
                        const QString path = url.path();
                        QByteArray body;
                        QByteArray status = "200 OK";
                        if (path == u"/api/v2/app/version")
                            body = "v5.3.0";
                        else if (path == u"/api/v2/app/webapiVersion")
                            body = "2.16.2";
                        else if (path == u"/api/v2/sync/maindata")
                        {
                            const QJsonObject torrents {
                                {A, QJsonObject {{u"name"_s, u"../duplicate?.torrent"_s}}},
                                {B, QJsonObject {{u"name"_s, u"../duplicate?.torrent"_s}}},
                                {C, QJsonObject {{u"name"_s, u"Broken item"_s}}},
                                {D, QJsonObject {{u"name"_s, u"CON"_s}}}
                            };
                            body = QJsonDocument(QJsonObject {{u"rid"_s, 1}, {u"full_update"_s, true},
                                {u"torrents"_s, torrents}, {u"server_state"_s, QJsonObject()}}).toJson();
                        }
                        else if (path == u"/api/v2/torrents/info")
                        {
                            const QString ids = query.queryItemValue(u"hashes"_s, QUrl::FullyDecoded);
                            reads.append(ids);
                            QJsonArray result;
                            QStringList hashes = ids.split(u'|');
                            std::reverse(hashes.begin(), hashes.end());
                            for (const auto &hash : hashes)
                            {
                                if (hash == C || (omitFromReadback && !writes.isEmpty() && hash == B))
                                    continue;
                                const bool changed = !writes.isEmpty();
                                result.append(QJsonObject {{u"hash"_s, hash}, {u"ratio_limit"_s, changed ? 2.5 : hash == A ? 1.0 : 3.0},
                                    {u"seeding_time_limit"_s, 60}, {u"inactive_seeding_time_limit"_s, -1},
                                    {u"share_limit_action"_s, changed || hash == A ? u"Stop"_s : u"Default"_s},
                                    {u"share_limits_mode"_s, u"MatchAny"_s}});
                            }
                            body = QJsonDocument(result).toJson();
                        }
                        else if (path == u"/api/v2/torrents/setShareLimits")
                            writes.append(QUrlQuery(QString::fromLatin1(input.mid(end + 4, length))));
                        else if (path == u"/api/v2/torrents/categories")
                        {
                            body = R"({"Category":{"ratio_limit":-2,"seeding_time_limit":-2,"inactive_seeding_time_limit":-2,"share_limit_action":"Default","share_limits_mode":"Default"}})";
                        }
                        else if (path == u"/api/v2/torrents/export")
                        {
                            const QString hash = query.queryItemValue(u"hash"_s);
                            exports.append(hash);
                            if (hash == C)
                            {
                                status = "404 Not Found";
                                body = "Missing metadata";
                            }
                            else
                                body = "d1:x40:" + hash.toLatin1() + "e";
                        }
                        else
                            body = "Ok.";
                        socket->write("HTTP/1.1 " + status + "\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                        socket->disconnectFromHost();
                    });
                }
            });
        }

        ConnectionOptions options() const
        {
            return {.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())), .apiKey = u"test-key"_s,
                .requestTimeoutMs = 3000, .retryDelayMs = 5, .pollIntervalMs = 60000};
        }
    };

    void confirmSave(QDialog &dialog, QPushButton *button)
    {
        QTimer::singleShot(0, &dialog, [&dialog]
        {
            auto *confirmation = dialog.findChild<QMessageBox *>(u"torrentSharingConfirmation"_s);
            if (!confirmation)
                qFatal("Expected a confirmation");
            confirmation->button(QMessageBox::Yes)->click();
        });
        button->click();
    }

    QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
}

class Checks : public QObject
{
    Q_OBJECT
private slots:
    void sharing_data();
    void sharing();
    void missingSelectionAndExistingScopes();
    void exportFiles();
};

void Checks::sharing_data()
{
    QTest::addColumn<bool>("missingOnReadback");
    QTest::newRow("all verified") << false;
    QTest::newRow("one missing after write") << true;
}

void Checks::sharing()
{
    QFETCH(bool, missingOnReadback);
    Server server;
    server.omitFromReadback = missingOnReadback;
    Connection connection;
    connection.connectToServer(server.options());
    QTRY_COMPARE(connection.state(), Connection::State::Connected);
    TorrentShareLimitsDialog dialog(&connection, QStringList {A, B, A});
    dialog.show();
    auto *ratio = dialog.findChild<QComboBox *>(u"comboBoxRatioMode"_s);
    auto *ratioValue = dialog.findChild<QDoubleSpinBox *>(u"spinBoxRatioValue"_s);
    auto *action = dialog.findChild<QComboBox *>(u"comboBoxAction"_s);
    auto *time = dialog.findChild<QComboBox *>(u"comboBoxSeedingTimeMode"_s);
    auto *save = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    auto *status = dialog.findChild<QLabel *>(u"torrentSharingStatus"_s);
    QTRY_VERIFY(ratio->isEnabled());
    QCOMPARE(ratio->currentIndex(), -1);
    QCOMPARE(action->currentIndex(), -1);
    QVERIFY(!ratioValue->isEnabled());
    QCOMPARE(time->currentData().toInt(), 0);
    QVERIFY(!save->isEnabled());
    ratio->setCurrentIndex(ratio->findData(0));
    ratioValue->setValue(2.5);
    QVERIFY(!save->isEnabled());
    action->setCurrentIndex(action->findData(u"Stop"_s));
    QVERIFY(save->isEnabled());
    confirmSave(dialog, save);
    const QString ids = A + u'|' + B;
    QTRY_COMPARE(server.reads, QList<QString>({ids, ids}));
    QCOMPARE(server.writes.size(), 1);
    const auto &request = server.writes.first();
    QCOMPARE(request.queryItemValue(u"hashes"_s, QUrl::FullyDecoded), ids);
    QCOMPARE(request.queryItemValue(u"ratioLimit"_s), u"2.5"_s);
    QCOMPARE(request.queryItemValue(u"seedingTimeLimit"_s), u"60"_s);
    QCOMPARE(request.queryItemValue(u"inactiveSeedingTimeLimit"_s), u"-1"_s);
    QCOMPARE(request.queryItemValue(u"shareLimitAction"_s), u"Stop"_s);
    QCOMPARE(request.queryItemValue(u"shareLimitsMode"_s), u"MatchAny"_s);
    if (missingOnReadback)
    {
        QTRY_VERIFY(status->text().contains(u"1 of 2"));
        QCOMPARE(dialog.result(), int(QDialog::Rejected));
        QVERIFY(dialog.isVisible());
        QVERIFY(!save->isEnabled());
    }
    else
        QTRY_COMPARE(dialog.result(), int(QDialog::Accepted));
}

void Checks::missingSelectionAndExistingScopes()
{
    Server server;
    Connection connection;
    connection.connectToServer(server.options());
    QTRY_COMPARE(connection.state(), Connection::State::Connected);
    TorrentShareLimitsDialog incomplete(&connection, QStringList {A, C});
    auto *status = incomplete.findChild<QLabel *>(u"torrentSharingStatus"_s);
    QTRY_VERIFY(status->text().contains(u"missing"));
    QVERIFY(!incomplete.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->isEnabled());
    TorrentShareLimitsDialog single(&connection, TorrentShareLimitsDialog::Scope::Torrent, A);
    TorrentShareLimitsDialog category(&connection, TorrentShareLimitsDialog::Scope::Category, u"Category"_s);
    QTRY_VERIFY(single.findChild<QComboBox *>(u"comboBoxRatioMode"_s)->isEnabled());
    QTRY_COMPARE(category.findChild<QComboBox *>(u"comboBoxRatioMode"_s)->currentData().toInt(), -2);
    QTRY_VERIFY(category.findChild<QComboBox *>(u"comboBoxRatioMode"_s)->isEnabled());
    QVERIFY(server.writes.isEmpty());
}

void Checks::exportFiles()
{
    Server server;
    Connection connection;
    connection.connectToServer(server.options());
    QTRY_COMPARE(connection.state(), Connection::State::Connected);
    QTRY_COMPARE(connection.store()->torrents().size(), 4);
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString existing = folder.filePath(u".._duplicate_.torrent"_s);
    QFile file(existing);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("existing"), 8);
    file.close();
    TorrentExportDialog dialog(&connection, QStringList {A, B, C, D, A});
    dialog.show();
    dialog.findChild<QLineEdit *>()->setText(folder.path());
    dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
    auto *status = dialog.findChild<QLabel *>(u"remoteTorrentExportStatus"_s);
    QTRY_VERIFY(status->text() == u"Exported 3 of 4 torrent files.");
    QCOMPARE(server.exports, QStringList({A, B, C, D}));
    QCOMPARE(contents(existing), QByteArray("existing"));
    QCOMPARE(contents(folder.filePath(u".._duplicate_ (2).torrent"_s)), "d1:x40:" + A.toLatin1() + "e");
    QCOMPARE(contents(folder.filePath(u".._duplicate_ (3).torrent"_s)), "d1:x40:" + B.toLatin1() + "e");
    QCOMPARE(contents(folder.filePath(u"_CON.torrent"_s)), "d1:x40:" + D.toLatin1() + "e");
    auto *failures = dialog.findChild<QPlainTextEdit *>();
    QVERIFY(failures->isVisible());
    QVERIFY(failures->toPlainText().contains(u"Broken item"));
    QVERIFY(failures->toPlainText().contains(C));

    TorrentExportDialog single(&connection, B);
    const QString singlePath = folder.filePath(u"selected-name.torrent"_s);
    single.findChild<QLineEdit *>()->setText(singlePath);
    single.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
    QTRY_COMPARE(single.result(), int(QDialog::Accepted));
    QCOMPARE(contents(singlePath), "d1:x40:" + B.toLatin1() + "e");
}

QTEST_MAIN(Checks)
#include "batch_checks.moc"

