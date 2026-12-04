// SPDX-License-Identifier: GPL-3.0-or-later

#include <QComboBox>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkProxy>
#include <QPushButton>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTextEdit>
#include <QTreeWidget>
#include <QToolButton>
#include <QUrlQuery>

#include "remote/addtorrentdialog.h"
#include "remote/appearance.h"
#include "remote/localization.h"
#include "remote/preaddrenamejob.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;
using Remote::ContentRename;
using Remote::PreAddRenameJob;

namespace
{
    const QString hash(40, u'a');
    const QString v2(64, u'b');

    Remote::TorrentMetadata metadata()
    {
        Remote::TorrentMetadata result;
        result.name = u"sample"_s;
        result.infoHashV1 = hash;
        result.infoHashV2 = v2;
        result.files = {{u"sample/a.txt"_s, 5}, {u"sample/sub/b.txt"_s, 7}};
        result.totalSize = 12;
        return result;
    }

    class Server final : public QTcpServer
    {
    public:
        QByteArray api = "2.16.2";
        QString scenario;
        QString identity = hash;
        QStringList events;
        QList<QByteArray> adds;
        QList<QUrlQuery> renames;
        QStringList paths {u"sample/a.txt"_s, u"sample/sub/b.txt"_s};
        bool added = false;
        int afterRenameReads = 0;
        std::function<void()> afterRename;

        Server()
        {
            if (!listen(QHostAddress::LocalHost)) qFatal("Cannot bind loopback");
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (auto *socket = nextPendingConnection())
                {
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, socket,
                        [this, socket, input = QByteArray(), done = false]() mutable
                    {
                        input += socket->readAll();
                        const auto end = input.indexOf("\r\n\r\n");
                        if (done || end < 0) return;
                        qsizetype length = 0;
                        for (const auto &line : input.left(end).split('\n'))
                            if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toLongLong();
                        if (input.size() < end + 4 + length) return;
                        done = true;
                        const QUrl url = QUrl::fromEncoded(input.split(' ').value(1));
                        const QString path = url.path();
                        const QByteArray body = input.mid(end + 4);
                        QByteArray data, status = "200 OK", type = "application/json";
                        if (path.endsWith(u"/app/version")) { data = "v5.3.0"; type = "text/plain"; }
                        else if (path.endsWith(u"/app/webapiVersion")) { data = api; type = "text/plain"; }
                        else if (path.endsWith(u"/sync/maindata"))
                            data = R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})";
                        else if (path.endsWith(u"/app/preferences"))
                            data = R"({"save_path":"/downloads","add_stopped_enabled":false})";
                        else if (path.endsWith(u"/app/getFreeSpaceAtPath")) data = "1000000";
                        else if (path.endsWith(u"/torrents/fetchMetadata"))
                            data = QJsonDocument(QJsonObject {{u"infohash_v1"_s, hash}, {u"infohash_v2"_s, v2},
                                {u"info"_s, QJsonObject {{u"name"_s, u"sample"_s}, {u"length"_s, 12},
                                    {u"files"_s, QJsonArray {QJsonObject {{u"path"_s, u"sample/a.txt"_s}, {u"length"_s, 5}},
                                        QJsonObject {{u"path"_s, u"sample/sub/b.txt"_s}, {u"length"_s, 7}}}}}}}).toJson();
                        else if (path.endsWith(u"/torrents/info"))
                        {
                            events.append(added ? u"inspect"_s : u"preflight"_s);
                            const bool exists = added || scenario == u"duplicate";
                            data = QJsonDocument(exists ? QJsonArray {QJsonObject {{u"hash"_s, identity},
                                {u"state"_s, scenario == u"active" ? u"downloading"_s : u"stoppedDL"_s}}} : QJsonArray()).toJson();
                        }
                        else if (path.endsWith(u"/torrents/files"))
                        {
                            events.append(u"files"_s);
                            auto actual = paths;
                            if (scenario == u"delayed" && !renames.isEmpty() && afterRenameReads++ == 0)
                                actual = {u"sample/a.txt"_s, u"sample/sub/b.txt"_s};
                            if (scenario == u"bad-path") actual[0] = u"unexpected.txt"_s;
                            QJsonArray files;
                            for (int i = 0; i < actual.size(); ++i)
                                files.append(QJsonObject {{u"index"_s, scenario == u"bad-index" ? 0 : i},
                                    {u"name"_s, actual[i]}, {u"size"_s, scenario == u"bad-size" ? 99 : i == 0 ? 5 : 7}});
                            data = QJsonDocument(files).toJson();
                        }
                        else if (path.endsWith(u"/torrents/add"))
                        {
                            events.append(u"add"_s); adds.append(body); added = true;
                            QJsonArray ids {identity};
                            if (scenario == u"missing-id") ids = {};
                            if (scenario == u"wrong-id") ids = {QString(40, u'c')};
                            if (scenario == u"multiple-id") ids.append(QString(40, u'c'));
                            data = QJsonDocument(QJsonObject {{u"success_count"_s, 1},
                                {u"failure_count"_s, scenario == u"partial" ? 1 : 0}, {u"pending_count"_s, 0},
                                {u"added_torrent_ids"_s, ids}}).toJson();
                            if (scenario == u"unstructured") { data = "Ok."; type = "text/plain"; }
                        }
                        else if (path.endsWith(u"/renameFile") || path.endsWith(u"/renameFolder"))
                        {
                            events.append(path.endsWith(u"/renameFile") ? u"file"_s : u"folder"_s);
                            const QUrlQuery query(QString::fromUtf8(body));
                            renames.append(query);
                            if (scenario == u"rename-failure" || (scenario == u"second-rename-failure" && renames.size() == 2)) status = "409 Conflict";
                            else
                            {
                                const ContentRename rename {query.queryItemValue(u"oldPath"_s, QUrl::FullyDecoded),
                                    query.queryItemValue(u"newPath"_s, QUrl::FullyDecoded), path.endsWith(u"/renameFolder")};
                                const auto changed = PreAddRenameJob::applyRename(paths, rename);
                                if (!changed) qFatal("Invalid mock rename");
                                paths = *changed;
                            }
                            if (afterRename) QTimer::singleShot(0, this, afterRename);
                        }
                        else if (path.endsWith(u"/setForceStart")) events.append(u"force"_s);
                        else if (path.endsWith(u"/start")) events.append(u"start"_s);
                        else status = "404 Not Found";
                        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Type: " + type
                            + "\r\nContent-Length: " + QByteArray::number(data.size()) + "\r\n\r\n" + data);
                        socket->disconnectFromHost();
                    });
                }
            });
        }

        Remote::ConnectionOptions options() const
        {
            Remote::ConnectionOptions result;
            result.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort()));
            result.pollIntervalMs = 60000;
            result.autoReconnect = false;
            return result;
        }
    };

    Remote::AddTorrentOptions options(const bool stopped = true)
    {
        Remote::AddTorrentOptions result;
        result.stopped = stopped;
        result.filePriorities = {6, 0};
        return result;
    }
}

class PreAddRenameChecks final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        Remote::initializeAppearance();
        Remote::setStyleChoice(Remote::StyleChoice::Fusion);
    }

    void names_data()
    {
        QTest::addColumn<QString>("name"); QTest::addColumn<bool>("valid");
        QTest::newRow("unicode") << u"文档 2026.txt"_s << true;
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("whitespace") << u" name"_s << false;
        QTest::newRow("trailing-dot") << u"name."_s << false;
        QTest::newRow("separator") << u"a/b"_s << false;
        QTest::newRow("backslash") << u"a\\b"_s << false;
        QTest::newRow("traversal") << u".."_s << false;
        QTest::newRow("device") << u"CON.txt"_s << false;
        QTest::newRow("device-number") << u"lpt1"_s << false;
        QTest::newRow("colon") << u"a:b"_s << false;
        QTest::newRow("control") << QString(QChar(1)) << false;
    }
    void names() { QFETCH(QString, name); QFETCH(bool, valid); QCOMPARE(PreAddRenameJob::validName(name), valid); }

    void pathPlan()
    {
        const QStringList paths {u"root/a.txt"_s, u"root/sub/b.txt"_s, u"other/c.txt"_s};
        const auto folder = PreAddRenameJob::applyRename(paths, {u"root"_s, u"文档"_s, true});
        QVERIFY(folder);
        QCOMPARE(*folder, (QStringList {u"文档/a.txt"_s, u"文档/sub/b.txt"_s, u"other/c.txt"_s}));
        const auto nested = PreAddRenameJob::applyRename(*folder, {u"文档/sub/b.txt"_s, u"文档/sub/new.txt"_s, false});
        QVERIFY(nested); QCOMPARE(nested->at(1), u"文档/sub/new.txt"_s);
        QVERIFY(!PreAddRenameJob::applyRename(paths, {u"root"_s, u"other"_s, true}));
        QVERIFY(!PreAddRenameJob::applyRename(paths, {u"root/a.txt"_s, u"root/sub"_s, false}));
        QVERIFY(!PreAddRenameJob::applyRename(paths, {u"root/a.txt"_s, u"other/a.txt"_s, false}));
        QVERIFY(!PreAddRenameJob::applyRename(paths, {u"missing"_s, u"new"_s, false}));
        QVERIFY(!PreAddRenameJob::applyRename(paths, {u"root/a.txt"_s, u"../escape"_s, false}));
        QVERIFY(!PreAddRenameJob::applyRename({u"a"_s, u"B"_s}, {u"a"_s, u"b"_s, false}));
    }

    void workflow_data()
    {
        QTest::addColumn<QString>("scenario"); QTest::addColumn<int>("state");
        QTest::addColumn<bool>("success"); QTest::addColumn<int>("writes");
        for (const auto &name : {"stopped", "start", "forced", "delayed", "older-supported"})
            QTest::newRow(name) << QString::fromLatin1(name) << (QByteArray(name) == "start" ? 1 : QByteArray(name) == "forced" ? 2 : 0) << true << 2;
        QTest::newRow("duplicate") << u"duplicate"_s << 1 << false << 0;
        QTest::newRow("old-api") << u"old-api"_s << 1 << false << 0;
        for (const auto &name : {"missing-id", "wrong-id", "multiple-id", "partial", "unstructured", "active", "bad-index", "bad-size", "bad-path"})
            QTest::newRow(name) << QString::fromLatin1(name) << 1 << false << 0;
        QTest::newRow("rename-failure") << u"rename-failure"_s << 1 << false << 1;
        QTest::newRow("second-rename-failure") << u"second-rename-failure"_s << 1 << false << 2;
        QTest::newRow("disconnect") << u"disconnect"_s << 1 << false << 1;
        QTest::newRow("session-change") << u"session-change"_s << 1 << false << 1;
    }

    void workflow()
    {
        QFETCH(QString, scenario); QFETCH(int, state); QFETCH(bool, success); QFETCH(int, writes);
        Server server; server.scenario = scenario;
        if (scenario == u"old-api") server.api = "2.13.0";
        if (scenario == u"older-supported") server.api = "2.14.0";
        Connection connection; connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        if (scenario == u"disconnect") server.afterRename = [&connection] { connection.disconnectFromServer(); };
        if (scenario == u"session-change") server.afterRename = [&connection] { emit connection.sessionReset(); };
        PreAddRenameJob job(&connection); QSignalSpy finished(&job, &PreAddRenameJob::finished);
        auto addOptions = options(state == 0); addOptions.forced = state == 2;
        job.start(v2, u"/downloads"_s, addOptions, metadata(),
            {{u"sample"_s, u"renamed"_s, true}, {u"renamed/a.txt"_s, u"renamed/文档.txt"_s, false}});
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(0).toBool(), success);
        QCOMPARE(server.renames.size(), writes);
        QCOMPARE(server.adds.size(), (scenario == u"duplicate" || scenario == u"old-api") ? 0 : 1);
        if (!server.adds.isEmpty())
        {
            const auto payload = server.adds.first();
            QVERIFY(payload.contains("name=\"stopped\"\r\n\r\ntrue"));
            QVERIFY(payload.contains("name=\"contentLayout\"\r\n\r\nOriginal"));
            QVERIFY(payload.contains("name=\"filePriorities\"\r\n\r\n6,0"));
            QVERIFY(payload.contains(v2.toUtf8()));
            QVERIFY(!payload.contains("name=\"forced\""));
        }
        if (success)
        {
            QCOMPARE(server.paths, (QStringList {u"renamed/文档.txt"_s, u"renamed/sub/b.txt"_s}));
            QCOMPARE(server.renames.first().queryItemValue(u"hash"_s), hash);
            const QStringList expected {u"preflight"_s, u"add"_s, u"inspect"_s, u"files"_s,
                u"folder"_s, u"inspect"_s, u"files"_s};
            QCOMPARE(server.events.mid(0, 7), expected);
            QVERIFY(server.events.indexOf(u"file"_s) > server.events.indexOf(u"folder"_s));
            if (state) { QCOMPARE(server.events.last(), u"start"_s); QCOMPARE(server.events.at(server.events.size() - (state == 2 ? 3 : 2)), u"files"_s); }
            if (state == 2) QCOMPARE(server.events.at(server.events.size() - 2), u"force"_s);
        }
        if (!success || !state) QVERIFY(!server.events.contains(u"start"_s));
        QTest::qWait(250); QCOMPARE(finished.size(), 1); QCOMPARE(server.renames.size(), writes);
    }

    void singleFile_data()
    {
        QTest::addColumn<int>("format");
        QTest::newRow("v1") << 1;
        QTest::newRow("v2") << 2;
        QTest::newRow("hybrid") << 3;
    }

    void singleFile()
    {
        QFETCH(int, format);
        Server server; server.paths = {u"single.txt"_s};
        if (format == 2) server.identity = v2.left(40);
        Connection connection; connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        auto preview = metadata(); preview.files = {{u"single.txt"_s, 5}};
        if (format == 1) preview.infoHashV2.clear();
        if (format == 2) preview.infoHashV1.clear();
        auto addOptions = options(); addOptions.filePriorities = {7};
        PreAddRenameJob job(&connection); QSignalSpy finished(&job, &PreAddRenameJob::finished);
        job.start(format == 1 ? hash : v2, {}, addOptions, preview, {{u"single.txt"_s, u"单文件.txt"_s, false}});
        QTRY_COMPARE(finished.size(), 1); QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(server.paths, QStringList {u"单文件.txt"_s});
        QCOMPARE(server.renames.size(), 1); QVERIFY(!server.events.contains(u"start"_s));
    }

    void invalidPlanNeverSubmits()
    {
        Server server; Connection connection; connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        PreAddRenameJob job(&connection); QSignalSpy finished(&job, &PreAddRenameJob::finished);
        job.start(v2, {}, options(), metadata(), {{u"sample"_s, u"../escape"_s, true}});
        QCOMPARE(finished.size(), 1); QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(server.events.isEmpty());
    }

    void dialogPreview_data()
    {
        QTest::addColumn<bool>("chinese"); QTest::addColumn<bool>("large"); QTest::addColumn<bool>("older");
        QTest::newRow("en") << false << false << false;
        QTest::newRow("zh") << true << false << false;
        QTest::newRow("zh-large") << true << true << false;
        QTest::newRow("old-server") << false << false << true;
    }

    void dialogPreview()
    {
        QFETCH(bool, chinese); QFETCH(bool, large); QFETCH(bool, older);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(chinese ? Remote::Localization::Language::SimplifiedChinese : Remote::Localization::Language::English));
        const QFont original = qApp->font();
        if (large) { auto font = original; font.setPointSizeF(font.pointSizeF() * 1.4); qApp->setFont(font); }
        Server server; if (older) server.api = "2.13.0";
        Connection connection; connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        {
            Remote::AddTorrentDialog dialog(&connection, Remote::AddTorrentDialog::Mode::URLs);
            dialog.setURLs({u"magnet:?xt=urn:btih:"_s + hash}); dialog.show();
            dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s)->click();
            dialog.raise();
            dialog.activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(&dialog));
            auto *tree = dialog.findChild<QTreeWidget *>(u"torrentMetadataFiles"_s);
            QVERIFY(tree); QTRY_COMPARE(tree->topLevelItemCount(), 1);
            auto *rename = dialog.findChild<QPushButton *>(u"renamePreviewContent"_s);
            auto *reset = dialog.findChild<QPushButton *>(u"resetPreviewNames"_s);
            auto *state = dialog.findChild<QComboBox *>(u"torrentAddState"_s);
            QVERIFY(rename && reset && state);
            if (chinese) QCOMPARE(rename->text(), u"重命名所选项…"_s);
            QVERIFY(tree->isVisible() && rename->isVisible());
            tree->setCurrentItem(tree->topLevelItem(0));
            QCOMPARE(rename->isEnabled(), !older);
            if (!older)
            {
                const auto enterName = [&dialog](const QString &name)
                {
                    QTimer::singleShot(0, &dialog, [name, &dialog]
                    {
                        auto *input = dialog.findChild<QInputDialog *>(u"previewContentRenameDialog"_s);
                        if (!input) qFatal("Missing rename dialog");
                        input->setTextValue(name); input->accept();
                    });
                };
                enterName(u"新文件夹"_s); rename->click();
                QCOMPARE(tree->topLevelItem(0)->text(0), u"新文件夹"_s);
                QCOMPARE(state->currentIndex(), 1);
                auto *file = tree->topLevelItem(0)->child(0); tree->setCurrentItem(file);
                file->setCheckState(0, Qt::Unchecked);
                auto *priority = qobject_cast<QComboBox *>(tree->itemWidget(file, 2));
                QVERIFY(priority); priority->setCurrentIndex(2);
                dialog.activateWindow();
                QVERIFY(QTest::qWaitForWindowActive(&dialog));
                QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualItemRect(file).center());
                tree->setFocus();
                QTRY_VERIFY(tree->hasFocus());
                enterName(u"新文件.txt"_s); QTest::keyClick(tree, Qt::Key_F2);
                QTRY_COMPARE(file->text(0), u"新文件.txt"_s);
                QVERIFY(file->toolTip(0).contains(u"新文件夹/新文件.txt"_s));
                QTest::qWait(100);
                const QString folder = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
                if (!folder.isEmpty()) QVERIFY(dialog.grab().save(folder + u"/rename-preview-%1.png"_s.arg(QString::fromLatin1(QTest::currentDataTag()))));
                reset->click();
                QCOMPARE(tree->topLevelItem(0)->text(0), u"sample"_s);
                file = tree->topLevelItem(0)->child(0);
                QCOMPARE(file->text(0), u"a.txt"_s); QCOMPARE(file->checkState(0), Qt::Unchecked);
                priority = qobject_cast<QComboBox *>(tree->itemWidget(file, 2));
                QCOMPARE(priority->currentData().toInt(), 7); QVERIFY(!reset->isEnabled());
                tree->setCurrentItem(tree->topLevelItem(0));
                enterName(u"renamed"_s); rename->click();
                dialog.accept();
                QTRY_COMPARE(server.renames.size(), 1);
                QTRY_VERIFY(dialog.findChild<QDialogButtonBox *>(u"buttonBox"_s)->button(QDialogButtonBox::Cancel)->isEnabled());
                QCOMPARE(server.paths.first(), u"renamed/a.txt"_s);
                QVERIFY(!server.events.contains(u"start"_s));
            }
            QCOMPARE(server.adds.size(), older ? 0 : 1);
        }
        qApp->setFont(original);
    }
};

QTEST_MAIN(PreAddRenameChecks)
#include "preadd_rename_checks.moc"
