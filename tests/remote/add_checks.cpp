// SPDX-License-Identifier: GPL-3.0-or-later

#include <QToolButton>

#include <QApplication>
#include <QAbstractButton>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QTextEdit>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>
#include <QVersionNumber>
#include "remote/addtorrentdialog.h"
#include "remote/apiprofile.h"
#include "remote/connection.h"
#include "remote/tagselector.h"

using namespace Qt::Literals::StringLiterals;
using Remote::AddTorrentDialog;
using Remote::Connection;

class Server : public QTcpServer
{
public:
    explicit Server(QByteArray version = "2.16.2", QByteArray app = "v5.3.0")
        : api(std::move(version)), application(std::move(app))
    {
        if (!listen(QHostAddress::LocalHost))
            qFatal("Cannot bind loopback");
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (auto *socket = nextPendingConnection())
            {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket, request = QByteArray()]() mutable
                {
                    request += socket->readAll();
                    auto end = request.indexOf("\r\n\r\n");
                    if (end < 0)
                        return;
                    qsizetype length = 0;
                    for (const auto &line : request.left(end).split('\n'))
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(15).trimmed().toLongLong();
                    if (request.size() < end + 4 + length)
                        return;
                    const QByteArray target = request.split(' ').value(1);
                    const QUrl url = QUrl::fromEncoded(target);
                    const auto path = url.path();
                    requestPaths.append(path);
                    qInfo() << "mock" << path << url.query();
                    const QByteArray headers = request.first(end).toLower();
                    const bool formPost = headers.contains("content-type: application/x-www-form-urlencoded");
                    const QUrlQuery query = formPost
                        ? QUrlQuery(QString::fromLatin1(request.sliced(end + 4, length))) : QUrlQuery(url);
                    QByteArray data, status = "200 OK", type = "text/plain";
                    int delay = 0;
                    if (path == u"/api/v2/app/version")
                    {
                        if (application.startsWith("v3.") || application.startsWith("v4.0."))
                            status = "404 Not Found";
                        else
                            data = application;
                    }
                    else if (path == u"/version/qbittorrent")
                        data = application;
                    else if (path == u"/api/v2/app/webapiVersion" || path == u"/version/api")
                        data = api;
                    else if (path.endsWith(u"/sync/maindata"))
                    {
                        data = R"({"rid":1,"full_update":true,"categories":{"Docs":{"name":"Docs","savePath":"/category-disk","download_path":"/category-temp"},"No temp":{"name":"No temp","savePath":"finished","download_path":false}},"server_state":{},"torrents":{}})";
                        auto snapshot = QJsonDocument::fromJson(data).object();
                        snapshot.insert(u"rid"_s, syncRID);
                        snapshot.insert(u"tags"_s, QJsonArray::fromStringList(availableTags));
                        data = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
                        type = "application/json";
                    }
                    else if (path.endsWith(u"/app/preferences"))
                    {
                        data = preferences;
                        type = "application/json";
                    }
                    else if (path.endsWith(u"/app/getFreeSpaceAtPath"))
                    {
                        const auto queried = query.queryItemValue(u"path"_s, QUrl::FullyDecoded);
                        diskPaths.append(queried);
                        data = (queried == u"/missing") ? "-1" : "4294967296";
                        if (queried == u"/old")
                        {
                            data = "10";
                            delay = 900;
                        }
                    }
                    else if (path.endsWith(u"/torrents/fetchMetadata"))
                    {
                        fetchSources.append(metadataSource(target, request.sliced(end + 4, length), formPost));
                        type = "application/json";
                        data = R"({"hash":")" + QByteArray(40, 'b') + R"(","infohash_v1":")" + QByteArray(40, 'a')
                            + R"(","infohash_v2":")" + QByteArray(64, 'b')
                            + R"(","info":{"name":"sample","length":5,"files":[{"path":"test","length":5}]}})";
                    }
                    else if (path.endsWith(u"/torrents/saveMetadata"))
                    {
                        const QString source = metadataSource(target, request.sliced(end + 4, length), formPost);
                        sources.append(source);
                        if (fetchSources.contains(source) || (source == QString(64, u'b')))
                        {
                            type = "application/x-bittorrent";
                            data = torrent;
                            delay = saveDelay;
                        }
                        else
                        {
                            status = "404 Not Found";
                        }
                    }
                    else if (path == u"/command/download" || path == u"/command/upload")
                    {
                        adds.append(request.mid(end + 4));
                        requestContentTypes.append(request.left(end));
                        data = path.endsWith(u"upload") ? QByteArray() : legacyResponse;
                        status = legacyStatus;
                    }
                    else if (path.endsWith(u"/torrents/add"))
                    {
                        adds.append(request.mid(end + 4));
                        type = "application/json";
                        data = R"({"success_count":1,"failure_count":0,"pending_count":0,"added_torrent_ids":[]})";
                    }
                    else
                    {
                        status = "404 Not Found";
                    }
                    auto respond = [socket, data, type, status]
                    {
                        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Type: " + type
                            + "\r\nContent-Length: " + QByteArray::number(data.size()) + "\r\n\r\n" + data);
                        socket->disconnectFromHost();
                    };
                    if (delay)
                        QTimer::singleShot(delay, socket, respond);
                    else
                        respond();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    QString metadataSource(const QByteArray &target, QByteArray body, const bool formPost) const
    {
        const bool legacy = QVersionNumber::fromString(QString::fromLatin1(application).sliced(1))
            < QVersionNumber(5, 3, 1);
        QString source;
        if (formPost)
        {
            source = QUrlQuery(QString::fromUtf8(body.replace('+', ' ')))
                .queryItemValue(u"source"_s, QUrl::FullyDecoded);
        }
        else
        {
            const auto separator = target.indexOf('?');
            if (separator < 0)
                return {};
            for (const QByteArray &parameter : target.sliced(separator + 1).split('&'))
            {
                const auto equals = parameter.indexOf('=');
                if ((equals < 0) || (parameter.first(equals) != "source"))
                    continue;
                QByteArray value = parameter.sliced(equals + 1);
                // Upstream's GET parser replaced '+' after decoding until 5.3.1.
                if (!legacy)
                    value.replace('+', ' ');
                value = QByteArray::fromPercentEncoding(value);
                if (legacy)
                    value.replace('+', ' ');
                source = QString::fromUtf8(value);
                break;
            }
        }
        source = source.trimmed();
        return legacy ? QUrl::fromPercentEncoding(source.toLatin1()) : source;
    }

    Remote::ConnectionOptions options() const
    {
        Remote::ConnectionOptions result;
        result.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort()));
        return result;
    }

    QByteArray api;
    QByteArray application;
    QByteArray legacyResponse = "Ok.";
    QByteArray legacyStatus = "200 OK";
    QList<QByteArray> requestContentTypes;
    QByteArray preferences = R"({"save_path":"/server-default","auto_tmm_enabled":true,"use_category_paths_in_manual_mode":false,"temp_path":"/server-temp","temp_path_enabled":true,"add_stopped_enabled":true,"torrent_content_layout":"Subfolder","torrent_stop_condition":"FilesChecked"})";
    QStringList diskPaths, fetchSources, sources, requestPaths;
    QStringList availableTags {u"Docs"_s, u"docs"_s, u"电影"_s};
    int syncRID = 1;
    QList<QByteArray> adds;
    const QByteArray torrent = "d4:infod6:lengthi5e4:name4:testee";
    int saveDelay = 0;
};

class Checks : public QObject
{
    Q_OBJECT

    static void selectDestination(const QString &path)
    {
        QTimer::singleShot(0, [path]
        {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                qFatal("Expected a save file dialog");
            dialog->selectFile(path);
            QMetaObject::invokeMethod(dialog, "accept");
        });
    }

    static bool setSource(AddTorrentDialog &dialog, const bool files, QTemporaryDir &directory, const QByteArray &torrent)
    {
        if (!files)
        {
            dialog.setURLs({u"https://example.test/first.torrent"_s, u"https://example.test/second.torrent"_s});
            return true;
        }
        const QString path = directory.filePath(u"sample.torrent"_s);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || (file.write(torrent) != torrent.size()))
            return false;
        file.close();
        dialog.addLocalFiles({path});
        return true;
    }

private slots:
    void legacyRequests_data()
    {
        QTest::addColumn<QByteArray>("application");
        QTest::addColumn<QByteArray>("api");
        QTest::newRow("api2") << QByteArray("v3.2.0") << QByteArray("2");
        QTest::newRow("api6") << QByteArray("v3.3.0") << QByteArray("6");
        QTest::newRow("api7") << QByteArray("v3.3.1") << QByteArray("7");
        QTest::newRow("api13") << QByteArray("v3.3.12") << QByteArray("13");
        QTest::newRow("api14") << QByteArray("v3.3.13") << QByteArray("14");
        QTest::newRow("api15") << QByteArray("v3.3.16") << QByteArray("15");
        QTest::newRow("api16") << QByteArray("v4.0.0") << QByteArray("16");
        QTest::newRow("api17") << QByteArray("v4.0.4") << QByteArray("17");
    }

    void legacyRequests()
    {
        QFETCH(QByteArray, application);
        QFETCH(QByteArray, api);
        Server server(api, application);
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QSignalSpy finished(&connection, &Connection::torrentAddFinished);
        QSignalSpy failed(&connection, &Connection::torrentAddFailed);
        const QString source = u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789&dn=a+b%25&tr=https://tracker.test/a?x=1&y=2"_s;
        connection.addTorrents({source}, {});
        QTRY_COMPARE(server.adds.size(), 1);
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(failed.isEmpty());
        const auto headers = server.requestContentTypes.last().toLower();
        QVERIFY(headers.contains("referer: http://127.0.0.1:"));
        if (api.toInt() < 7)
        {
            QVERIFY(headers.contains("application/x-www-form-urlencoded"));
            QCOMPARE(server.adds.last(), QByteArray("urls=") + QUrl::toPercentEncoding(source));
        }
        else
        {
            QVERIFY(headers.contains("multipart/form-data"));
            QVERIFY(server.adds.last().contains(source.toUtf8()));
        }
        Remote::AddTorrentOptions options;
        options.stopped = true;
        const int beforeStopped = server.adds.size();
        connection.addTorrents({source}, {}, {}, options);
        if (api.toInt() < 14)
        {
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(server.adds.size(), beforeStopped);
        }
        else
        {
            QTRY_COMPARE(server.adds.size(), beforeStopped + 1);
            QTRY_COMPARE(finished.size(), 2);
            QVERIFY(server.adds.last().contains("name=\"paused\"\r\n\r\ntrue"));
        }
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString filePath = temporary.filePath(u"test.torrent"_s);
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(server.torrent);
        file.close();
        const auto previous = finished.size();
        connection.addTorrents({}, {filePath});
        QTRY_COMPARE(finished.size(), previous + 1);
        QVERIFY(server.requestPaths.contains(u"/command/upload"_s));
        QVERIFY(!server.adds.last().contains("name=\"paused\""));
        QVERIFY(!server.adds.last().contains("name=\"skip_checking\""));
        QVERIFY(!server.adds.last().contains("name=\"root_folder\""));
    }

    void legacyUncertainHTTPIsNotReplayed()
    {
        Server server("6", "v3.3.0");
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QSignalSpy finished(&connection, &Connection::torrentAddFinished);
        QSignalSpy failed(&connection, &Connection::torrentAddFailed);
        server.legacyResponse = "Fails.";
        connection.addTorrents({u"https://example.test/a.torrent"_s}, {});
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(1).value<Remote::AddTorrentResult>().disposition,
            Remote::AddTorrentResult::Disposition::Unconfirmed);
        QCOMPARE(server.adds.size(), 1);
        server.legacyStatus = "500 Internal Server Error";
        connection.addTorrents({u"https://example.test/a.torrent"_s}, {});
        QTRY_COMPARE(failed.size(), 1);
        QTest::qWait(100);
        QCOMPARE(server.adds.size(), 2);
    }

    void normalizedTagNames()
    {
        QCOMPARE(Remote::TagSelector::normalizedTags({u" Docs "_s, QString(), u" "_s, u"Docs"_s,
            u" docs "_s, u"电影"_s, u"电影"_s, u"甲，乙"_s}),
            (QStringList {u"Docs"_s, u"docs"_s, u"电影"_s, u"甲，乙"_s}));
        const QStringList invalidNames {u"a,b"_s, QString(QChar::Null), u"line\nbreak"_s};
        QCOMPARE(Remote::TagSelector::normalizedTags(invalidNames), invalidNames);
    }

    void tagSubmission_data()
    {
        QTest::addColumn<bool>("files");
        QTest::addColumn<QStringList>("input");
        QTest::addColumn<QStringList>("expected");
        QTest::addColumn<bool>("clear");
        for (const bool files : {false, true})
        {
            const auto add = [files](const QString &name, const QStringList &input,
                const QStringList &expected, const bool clear = false)
            {
                QTest::newRow(qPrintable((files ? u"file-"_s : u"links-"_s) + name))
                    << files << input << expected << clear;
            };
            add(u"existing"_s, {u"Docs"_s, u"电影"_s}, {u"Docs"_s, u"电影"_s});
            add(u"new"_s, {u"new-local"_s}, {u"new-local"_s});
            add(u"normalized"_s, {u" Docs "_s, QString(), u" "_s, u"Docs"_s, u" docs "_s,
                u"电影"_s, u"电影"_s}, {u"Docs"_s, u"docs"_s, u"电影"_s});
            add(u"chinese-comma"_s, {u"甲，乙"_s}, {u"甲，乙"_s});
            add(u"empty"_s, {QString(), u" "_s}, {});
            add(u"cleared"_s, {u"Docs"_s, u"new-local"_s}, {}, true);
        }
    }

    void tagSubmission()
    {
        QFETCH(bool, files);
        QFETCH(QStringList, input);
        QFETCH(QStringList, expected);
        QFETCH(bool, clear);
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QTRY_COMPARE(connection.store()->tags(), server.availableTags);
        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(setSource(dialog, files, directory, server.torrent));
        dialog.show();
        if (!files)
            dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s)->click();
        auto *tags = dialog.findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
        QVERIFY(tags && tags->isVisible());
        tags->setTags(input);
        if (clear)
        {
            auto *summary = tags->findChild<QToolButton *>(u"torrentTagSummary"_s);
            auto *clearButton = tags->findChild<QAbstractButton *>(u"torrentTagClear"_s);
            auto *done = tags->findChild<QAbstractButton *>(u"torrentTagDone"_s);
            QVERIFY(summary && clearButton && done);
            summary->click();
            clearButton->click();
            done->click();
        }
        QCOMPARE(tags->tags(), expected);
        auto *ok = dialog.findChild<QDialogButtonBox *>(u"buttonBox"_s)->button(QDialogButtonBox::Ok);
        QTRY_VERIFY(ok->isEnabled());
        ok->click();
        QTRY_COMPARE(server.adds.size(), 1);
        const QByteArray marker = "name=\"tags\"\r\n\r\n";
        const QByteArray &body = server.adds.first();
        QCOMPARE(body.count(marker), expected.isEmpty() ? 0 : 1);
        if (!expected.isEmpty())
        {
            const qsizetype begin = body.indexOf(marker) + marker.size();
            const qsizetype end = body.indexOf("\r\n", begin);
            QVERIFY(end >= begin);
            QCOMPARE(body.mid(begin, end - begin), expected.join(u',').toUtf8());
        }
        QCOMPARE(server.requestPaths.count(u"/api/v2/torrents/createTags"_s), 0);
    }

    void tagSelectionIsLocal_data()
    {
        QTest::addColumn<bool>("files");
        QTest::newRow("file") << true;
        QTest::newRow("links") << false;
    }

    void tagSelectionIsLocal()
    {
        QFETCH(bool, files);
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QTRY_COMPARE(connection.store()->tags(), server.availableTags);
        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(setSource(dialog, files, directory, server.torrent));
        dialog.show();
        if (!files)
            dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s)->click();
        auto *tags = dialog.findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
        QVERIFY(tags);
        auto *summary = tags->findChild<QToolButton *>(u"torrentTagSummary"_s);
        auto *popup = tags->findChild<QWidget *>(u"torrentTagPopup"_s);
        auto *list = tags->findChild<QListWidget *>(u"torrentTagList"_s);
        auto *search = tags->findChild<QLineEdit *>(u"torrentTagSearch"_s);
        auto *newNames = tags->findChild<QLineEdit *>(u"torrentTagNewNames"_s);
        auto *addNames = tags->findChild<QAbstractButton *>(u"torrentTagAddNames"_s);
        auto *selectedOnly = tags->findChild<QWidget *>(u"torrentTagSelectedOnly"_s);
        auto *fullName = tags->findChild<QWidget *>(u"torrentTagFullName"_s);
        auto *clearButton = tags->findChild<QAbstractButton *>(u"torrentTagClear"_s);
        auto *done = tags->findChild<QAbstractButton *>(u"torrentTagDone"_s);
        QVERIFY(summary && popup && list && search && newNames && addNames && selectedOnly && fullName && clearButton && done);
        summary->setFocus();
        QTest::keyClick(summary, Qt::Key_Down, Qt::AltModifier);
        QTRY_VERIFY(popup->isVisible());
        QTRY_VERIFY(search->hasFocus());
        QTest::keyClick(search, Qt::Key_Down);
        QTRY_VERIFY(list->hasFocus());
        QVERIFY(list->currentItem());
        QStringList candidates;
        for (int row = 0; row < list->count(); ++row)
            candidates.append(list->item(row)->text());
        candidates.sort();
        auto expectedCandidates = server.availableTags;
        expectedCandidates.sort();
        QCOMPARE(candidates, expectedCandidates);
        const auto docs = list->findItems(u"Docs"_s, Qt::MatchExactly);
        QCOMPARE(docs.size(), 1);
        docs.first()->setCheckState(Qt::Checked);
        QCOMPARE(tags->tags(), (QStringList {u"Docs"_s}));
        newNames->setText(u"tab-draft"_s);
        search->setFocus();
        QTRY_VERIFY(search->hasFocus());
        const QList<QWidget *> tabOrder {search, selectedOnly, list, fullName, newNames, addNames, clearButton, done};
        for (qsizetype index = 1; index < tabOrder.size(); ++index)
        {
            QTest::keyClick(tabOrder.at(index - 1), Qt::Key_Tab);
            QTRY_VERIFY(tabOrder.at(index)->hasFocus());
        }
        newNames->clear();
        search->setText(u"电影"_s);
        const auto filteredDocs = list->findItems(u"Docs"_s, Qt::MatchExactly);
        QCOMPARE(filteredDocs.size(), 1);
        QVERIFY(filteredDocs.first()->isHidden());
        QCOMPARE(tags->tags(), (QStringList {u"Docs"_s}));
        newNames->setFocus();
        for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter})
        {
            QTest::keyClick(newNames, key);
            QTest::keyClick(newNames, key, Qt::ControlModifier);
        }
        QTest::qWait(100);
        QVERIFY(server.adds.isEmpty());
        QVERIFY(dialog.isVisible());
        QTest::keyClick(newNames, Qt::Key_Escape);
        QTRY_VERIFY(!popup->isVisible());
        QVERIFY(dialog.isVisible());
        QCOMPARE(tags->tags(), (QStringList {u"Docs"_s}));
        summary->click();
        QTRY_VERIFY(popup->isVisible());
        newNames->setFocus();
        QInputMethodEvent preedit(u"pinyin"_s, {});
        QCoreApplication::sendEvent(newNames, &preedit);
        QCOMPARE(newNames->text(), QString());
        QCOMPARE(tags->tags(), (QStringList {u"Docs"_s}));
        QInputMethodEvent commit;
        commit.setCommitString(u"拼音草稿"_s);
        QCoreApplication::sendEvent(newNames, &commit);
        QCOMPARE(newNames->text(), u"拼音草稿"_s);
        QCOMPARE(tags->tags(), (QStringList {u"Docs"_s}));
        newNames->setText(u" , 新标签, Docs,新标签, 甲，乙 , "_s);
        addNames->setFocus();
        QTRY_VERIFY(addNames->hasFocus());
        QTest::keyClick(addNames, Qt::Key_Return, Qt::ControlModifier);
        QTest::keyClick(addNames, Qt::Key_Enter, Qt::ControlModifier);
        QCOMPARE(tags->tags(), (QStringList {u"Docs"_s}));
        QTest::keyClick(addNames, Qt::Key_Return);
        const QStringList selected {u"Docs"_s, u"新标签"_s, u"甲，乙"_s};
        QCOMPARE(tags->tags(), selected);
        QVERIFY(popup->isVisible());
        QVERIFY(dialog.isVisible());
        done->setFocus();
        QTRY_VERIFY(done->hasFocus());
        QTest::keyClick(done, Qt::Key_Return, Qt::ControlModifier);
        QTest::keyClick(done, Qt::Key_Enter, Qt::ControlModifier);
        QVERIFY(popup->isVisible());
        QTest::keyClick(done, Qt::Key_Return);
        QTRY_VERIFY(!popup->isVisible());
        QVERIFY(dialog.isVisible());
        QCOMPARE(tags->tags(), selected);
        server.availableTags = {u"docs"_s, u"服务端新增"_s};
        ++server.syncRID;
        connection.refresh();
        QTRY_COMPARE(connection.store()->tags(), server.availableTags);
        summary->click();
        QTRY_VERIFY(popup->isVisible());
        search->clear();
        QTRY_COMPARE(list->findItems(u"服务端新增"_s, Qt::MatchExactly).size(), 1);
        QVERIFY(list->findItems(u"电影"_s, Qt::MatchExactly).isEmpty());
        QCOMPARE(tags->tags(), selected);
        tags->setEnabled(false);
        QTRY_VERIFY(!popup->isVisible());
        tags->setEnabled(true);
        if (!popup->isVisible())
            summary->click();
        QTRY_VERIFY(popup->isVisible());
        QVERIFY(popup->isEnabled());
        if (files)
            QVERIFY(dialog.close());
        else
            dialog.reject();
        QTRY_VERIFY(!dialog.isVisible());
        QTRY_VERIFY(!popup->isVisible());
        QTest::qWait(100);
        QVERIFY(server.adds.isEmpty());
        QCOMPARE(server.requestPaths.count(u"/api/v2/torrents/createTags"_s), 0);
    }

    void summaryPreservesSubmitShortcut_data()
    {
        QTest::addColumn<bool>("files");
        QTest::addColumn<int>("key");
        QTest::newRow("file-ctrl-return") << true << static_cast<int>(Qt::Key_Return);
        QTest::newRow("links-ctrl-return") << false << static_cast<int>(Qt::Key_Return);
        QTest::newRow("file-ctrl-enter") << true << static_cast<int>(Qt::Key_Enter);
        QTest::newRow("links-ctrl-enter") << false << static_cast<int>(Qt::Key_Enter);
    }

    void summaryPreservesSubmitShortcut()
    {
        QFETCH(bool, files);
        QFETCH(int, key);
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(setSource(dialog, files, directory, server.torrent));
        dialog.show();
        if (!files)
            dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s)->click();
        auto *tags = dialog.findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
        QVERIFY(tags);
        tags->setTags({u"Docs"_s});
        auto *summary = tags->findChild<QToolButton *>(u"torrentTagSummary"_s);
        auto *popup = tags->findChild<QWidget *>(u"torrentTagPopup"_s);
        auto *ok = dialog.findChild<QDialogButtonBox *>(u"buttonBox"_s)->button(QDialogButtonBox::Ok);
        QVERIFY(summary && popup);
        QTRY_VERIFY(ok->isEnabled());
        summary->setFocus();
        QTRY_VERIFY(summary->hasFocus());
        QVERIFY(!popup->isVisible());
        QTest::keyClick(summary, static_cast<Qt::Key>(key), Qt::ControlModifier);
        QTRY_COMPARE(server.adds.size(), 1);
        QVERIFY(!popup->isVisible());
        QVERIFY(server.adds.first().contains("name=\"tags\"\r\n\r\nDocs\r\n"));
        QCOMPARE(server.requestPaths.count(u"/api/v2/torrents/createTags"_s), 0);
    }

    void tagCapabilities_data()
    {
        QTest::addColumn<QString>("application");
        QTest::addColumn<QString>("api");
        QTest::addColumn<bool>("globalTags");
        QTest::addColumn<bool>("addTags");
        QTest::newRow("global-tags-only") << u"v4.2.0"_s << u"2.3.0"_s << true << false;
        QTest::newRow("before-add-tags") << u"v4.3.0"_s << u"2.6.1"_s << true << false;
        QTest::newRow("add-tags") << u"v4.3.0"_s << u"2.6.2"_s << true << true;
        QTest::newRow("legacy") << u"v4.0.4"_s << u"17"_s << false << false;
    }

    void tagCapabilities()
    {
        QFETCH(QString, application);
        QFETCH(QString, api);
        QFETCH(bool, globalTags);
        QFETCH(bool, addTags);
        const auto profile = Remote::APIProfile::fromVersions(application, api);
        QVERIFY(profile);
        QCOMPARE(profile->supports(Remote::Feature::Tags), globalTags);
        QCOMPARE(profile->supports(Remote::Feature::AddTorrentTags), addTags);
    }

    void tagAPIBoundary_data()
    {
        QTest::addColumn<bool>("files");
        QTest::addColumn<QByteArray>("api");
        QTest::addColumn<bool>("supported");
        QTest::newRow("file-before") << true << QByteArray("2.6.1") << false;
        QTest::newRow("links-before") << false << QByteArray("2.6.1") << false;
        QTest::newRow("file-supported") << true << QByteArray("2.6.2") << true;
        QTest::newRow("links-supported") << false << QByteArray("2.6.2") << true;
    }

    void tagAPIBoundary()
    {
        QFETCH(bool, files);
        QFETCH(QByteArray, api);
        QFETCH(bool, supported);
        Server server(api);
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs);
        dialog.show();
        if (!files)
            dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s)->click();
        auto *tags = dialog.findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
        auto *label = dialog.findChild<QLabel *>(u"tagsLabel"_s);
        QVERIFY(tags && label);
        QCOMPARE(tags->isVisible(), supported);
        QCOMPARE(label->isVisible(), supported);
        QVERIFY(server.adds.isEmpty());
        QCOMPARE(server.requestPaths.count(u"/api/v2/torrents/createTags"_s), 0);
    }

    void serverDefaults_data()
    {
        QTest::addColumn<bool>("files");
        QTest::addColumn<QByteArray>("api");
        QTest::newRow("file") << true << QByteArray("2.16.2");
        QTest::newRow("magnet") << false << QByteArray("2.16.2");
        QTest::newRow("older") << false << QByteArray("2.11.0");
    }

    void serverDefaults()
    {
        QFETCH(bool, files);
        QFETCH(QByteArray, api);
        Server server(api);
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QTRY_VERIFY(connection.store()->categories().contains(u"Docs"_s));
        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs);
        if (!files)
            dialog.setURLs({u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789"_s,
                u"https://example.test/sample.torrent"_s});
        dialog.show();
        if (!files)
            dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s)->click();
        const auto combo = [&](const QString &name) { return dialog.findChild<QComboBox *>(name); };
        const auto edit = [&](const QString &name) { return dialog.findChild<QLineEdit *>(name); };
        auto *category = combo(u"torrentAddCategory"_s);
        auto *management = combo(u"torrentAddManagement"_s);
        auto *finalPath = edit(u"remoteSavePath"_s);
        auto *finalPreview = edit(u"remoteSavePathPreview"_s);
        auto *tempMode = combo(u"remoteDownloadPathMode"_s);
        auto *tempPath = edit(u"remoteDownloadPath"_s);
        auto *tempPreview = edit(u"remoteDownloadPathPreview"_s);
        QTRY_COMPARE(finalPath->placeholderText(), u"/server-default"_s);
        QCOMPARE(finalPath->text(), QString());
        QCOMPARE(category->currentText(), u"Uncategorized"_s);
        QCOMPARE(management->currentText(), u"Automatic"_s);
        QCOMPARE(combo(u"torrentAddState"_s)->currentText(), u"Add stopped"_s);
        QCOMPARE(combo(u"torrentAddContentLayout"_s)->currentText(), u"Create subfolder"_s);
        QCOMPARE(tempPreview->text(), u"/server-temp"_s);
        QVERIFY(tempPreview->isVisible());
        if (api != "2.16.2")
        {
            QVERIFY(!tempMode->isVisible());
            QVERIFY(server.diskPaths.isEmpty());
            return;
        }
        QCOMPARE(combo(u"torrentAddStopCondition"_s)->currentText(), u"Files checked"_s);
        category->setCurrentText(u"Docs/Reports"_s);
        QCOMPARE(finalPath->placeholderText(), u"/category-disk/Reports (category setting)"_s);
        QCOMPARE(tempPreview->text(), u"/category-temp (category setting)"_s);
        QTRY_COMPARE(server.diskPaths.value(server.diskPaths.size() - 1), u"/category-disk/Reports"_s);
        category->setCurrentText(u"No temp"_s);
        QCOMPARE(finalPath->placeholderText(), u"/server-default/finished (category setting)"_s);
        QCOMPARE(tempMode->currentText(), u"Disabled (category setting)"_s);
        QVERIFY(!tempPreview->isVisible());
        finalPath->setText(u"destination"_s);
        QCOMPARE(management->currentText(), u"Manual (path override)"_s);
        QCOMPARE(finalPreview->text(), u"/server-default/destination"_s);
        QCOMPARE(tempPreview->text(), u"/server-temp"_s);
        tempMode->setCurrentIndex(1);
        tempPath->setText(u"work"_s);
        QCOMPARE(tempPreview->text(), u"/server-temp/work"_s);
        management->setCurrentIndex(2);
        QVERIFY(!finalPath->isVisible() && !tempMode->isVisible() && !tempPath->isVisible());
        QCOMPARE(finalPreview->text(), u"/server-default/finished (category setting)"_s);
        QCOMPARE(tempPreview->text(), u"Disabled (category setting)"_s);
        management->setCurrentIndex(0);
        QCOMPARE(finalPath->text(), u"destination"_s);
        QCOMPARE(tempPath->text(), u"work"_s);
        finalPath->clear();
        tempMode->setCurrentIndex(0);
        category->setCurrentIndex(0);
        if (files)
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            const auto path = dir.filePath(u"sample.torrent"_s);
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(server.torrent);
            file.close();
            dialog.addLocalFiles({path});
            dialog.accept();
        }
        else
            dialog.accept();
        QTRY_COMPARE(server.adds.size(), 1);
        for (const QByteArray &name : {"savepath", "autoTMM", "category", "useDownloadPath",
            "downloadPath", "stopped", "contentLayout", "stopCondition"})
            QVERIFY2(!server.adds.first().contains("name=\"" + name + "\""), name.constData());
    }

    void searchSourceRemainsReadOnly()
    {
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        AddTorrentDialog dialog(&connection);
        dialog.setSearchSource(u"https://example.test/search.torrent"_s, u"test-plugin"_s);
        dialog.show();
        auto *urls = dialog.findChild<QTextEdit *>(u"textUrls"_s);
        auto *save = dialog.findChild<QPushButton *>(u"saveTorrentMetadata"_s);
        QVERIFY(urls && save);
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(urls->isReadOnly());
        QCOMPARE(urls->toPlainText(), u"https://example.test/search.torrent"_s);
        AddTorrentDialog ordinary(&connection);
        QVERIFY(!ordinary.findChild<QTextEdit *>(u"textUrls"_s)->isReadOnly());
    }

    void diskSpace()
    {
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QTRY_VERIFY(connection.store()->categories().contains(u"Docs"_s));
        AddTorrentDialog dialog(&connection);
        dialog.show();
        auto *options = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
        QVERIFY(options);
        options->click();
        auto *path = dialog.findChild<QLineEdit *>(u"remoteSavePath"_s);
        auto *label = dialog.findChild<QLabel *>(u"remoteSavePathFreeSpace"_s);
        auto *category = dialog.findChild<QComboBox *>(u"torrentAddCategory"_s);
        auto *management = dialog.findChild<QComboBox *>(u"torrentAddManagement"_s);
        QVERIFY(path && label && category && management);
        QTRY_VERIFY(server.diskPaths.contains(u"/server-default"_s));
        QTRY_VERIFY(label->text().endsWith(u"free"));
        category->setCurrentText(u"Docs"_s);
        QTest::qWait(700);
        const bool typedCategoryUsed = server.diskPaths.contains(u"/category-disk"_s);
        category->setCurrentIndex(category->findText(u"Docs"_s));
        QTRY_VERIFY(server.diskPaths.contains(u"/category-disk"_s));
        path->setText(u"subdir"_s);
        QTRY_VERIFY(server.diskPaths.contains(u"/server-default/subdir"_s));
        path->setText(u"/old"_s);
        QTRY_VERIFY(server.diskPaths.contains(u"/old"_s));
        path->setText(u"/missing"_s);
        QTRY_COMPARE(label->text(), u"Free space unavailable"_s);
        QTest::qWait(900);
        QCOMPARE(label->text(), u"Free space unavailable"_s);
        management->setCurrentIndex(2);
        QVERIFY(!path->isEnabled());
        QTRY_COMPARE(server.diskPaths.last(), u"/category-disk"_s);
        QVERIFY2(typedCategoryUsed, "Typing an existing category while Use server default is selected does not update the space preview; selecting the same category from the dropdown does");
    }

    void temporaryPathModes()
    {
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        for (const int index : {0, 1, 2})
        {
            AddTorrentDialog dialog(&connection);
            dialog.setURLs({u"https://example.test/a.torrent"_s, u"https://example.test/b.torrent"_s});
            dialog.show();
            auto *options = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
            QVERIFY(options);
            options->click();
            auto *mode = dialog.findChild<QComboBox *>(u"remoteDownloadPathMode"_s);
            auto *path = dialog.findChild<QLineEdit *>(u"remoteDownloadPath"_s);
            auto *management = dialog.findChild<QComboBox *>(u"torrentAddManagement"_s);
            QVERIFY(mode && mode->isVisible() && path && management);
            mode->setCurrentIndex(index);
            QCOMPARE(path->isEnabled(), index == 1);
            if (index == 1)
            {
                dialog.accept();
                QTest::qWait(100);
                QCOMPARE(server.adds.size(), index);
                path->setText(u"/remote-temp"_s);
                management->setCurrentIndex(2);
                QVERIFY(!mode->isEnabled());
                management->setCurrentIndex(0);
            }
            dialog.accept();
            QTRY_COMPARE(server.adds.size(), index + 1);
            const auto &body = server.adds.last();
            QCOMPARE(body.contains("name=\"useDownloadPath\""), index > 0);
            QCOMPARE(body.contains("name=\"downloadPath\""), index == 1);
            if (index == 1)
                QVERIFY(body.contains("name=\"useDownloadPath\"\r\n\r\ntrue") && body.contains("/remote-temp"));
            if (index == 2)
                QVERIFY(body.contains("name=\"useDownloadPath\"\r\n\r\nfalse") && body.contains("name=\"autoTMM\"\r\n\r\nfalse"));
        }
    }

    void metadataSourceEncodingRoundTripsReservedCharacters_data()
    {
        QTest::addColumn<QByteArray>("version");
        QTest::addColumn<QString>("source");
        for (const QByteArray &version : {QByteArray("v5.3.0"), QByteArray("v5.3.1")})
        {
            QTest::newRow((version + "-http").constData()) << version
                << u"https://example.test/文档+a%2B%25.torrent?x=%2B&value=+%25&next=a=b#片段"_s;
            QTest::newRow((version + "-magnet").constData()) << version
                << u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789&dn=文档+a%2B%25&tr=https%3A%2F%2Fexample.test%2Fa%3Fx%3D1%26y%3D2"_s;
        }
    }

    void metadataSourceEncodingRoundTripsReservedCharacters()
    {
        QFETCH(QByteArray, version);
        QFETCH(QString, source);
        Server server("2.16.2", version);
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QSignalSpy received(&connection, &Connection::resourceReceived);
        QSignalSpy binary(&connection, &Connection::binaryResourceReceived);
        QSignalSpy failed(&connection, &Connection::resourceFailed);
        const quint64 id = connection.fetchTorrentMetadata(source);
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.first().first().toULongLong(), id);
        QCOMPARE(server.fetchSources, QStringList {source});
        const quint64 saveID = connection.readBinaryResource(Remote::Operation::TorrentSaveMetadata,
            {{u"source"_s, source}});
        QTRY_COMPARE(binary.size(), 1);
        QCOMPARE(binary.first().first().toULongLong(), saveID);
        QCOMPARE(binary.first().at(1).toByteArray(), server.torrent);
        QCOMPARE(server.sources, QStringList {source});
        QVERIFY(failed.isEmpty());
    }

    void savesMetadataAndDropsStaleExports()
    {
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        AddTorrentDialog dialog(&connection);
        dialog.setURLs({u"https://example.test/source%20name.torrent?x=%25"_s});
        dialog.show();
        auto *options = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
        QVERIFY(options);
        options->click();
        auto *save = dialog.findChild<QPushButton *>(u"saveTorrentMetadata"_s);
        QVERIFY(save && save->isVisible() && !save->isEnabled());
        QTRY_VERIFY(save->isEnabled());
        QCOMPARE(server.fetchSources, QStringList {u"https://example.test/source%20name.torrent?x=%25"_s});
        QTemporaryDir local;
        QVERIFY(local.isValid());
        const QString output = local.filePath(u"metadata.torrent"_s);
        selectDestination(output);
        save->click();
        QTRY_VERIFY(QFile::exists(output));
        QCOMPARE(server.sources, QStringList {QString(64, u'b')});
        QFile file(output);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), server.torrent);
        QTRY_VERIFY(save->isEnabled());

        server.saveDelay = 900;
        const QString stale = local.filePath(u"stale.torrent"_s);
        selectDestination(stale);
        save->click();
        QTRY_COMPARE(server.sources.size(), 2);
        dialog.setURLs({u"https://example.test/new.torrent"_s, u"https://example.test/other.torrent"_s});
        QTest::qWait(950);
        QVERIFY(!QFile::exists(stale));
    }

    void olderAPIGating()
    {
        Server server("2.11.9");
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        AddTorrentDialog dialog(&connection);
        dialog.setURLs({u"https://example.test/a.torrent"_s});
        dialog.show();
        auto *options = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
        QVERIFY(options);
        options->click();
        QVERIFY(dialog.findChild<QGroupBox *>(u"remoteDownloadPathGroup"_s)->isHidden());
        QVERIFY(dialog.findChild<QLabel *>(u"remoteSavePathFreeSpace"_s)->isHidden());
        QTRY_VERIFY(dialog.findChild<QPushButton *>(u"saveTorrentMetadata"_s)->isEnabled());
        QVERIFY(server.diskPaths.isEmpty());
    }
};

QTEST_MAIN(Checks)
#include "add_checks.moc"

