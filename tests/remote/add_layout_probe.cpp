// SPDX-License-Identifier: GPL-3.0-or-later


#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>
#include "remote/addtorrentdialog.h"
#include "remote/connection.h"
#include "remote/tagselector.h"

using namespace Qt::Literals::StringLiterals;
using Remote::AddTorrentDialog;
using Remote::Connection;

class Server : public QTcpServer
{
public:
    explicit Server(QByteArray version = "2.16.2") : api(std::move(version))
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
                    const QUrl url = QUrl::fromEncoded(request.split(' ').value(1));
                    const auto path = url.path();
                    qInfo() << "mock" << path << url.query();
                    const QUrlQuery query(url);
                    QByteArray data, status = "200 OK", type = "text/plain";
                    int delay = 0;
                    if (path.endsWith(u"/app/version"))
                        data = "v5.3.0";
                    else if (path.endsWith(u"/app/webapiVersion"))
                        data = api;
                    else if (path.endsWith(u"/sync/maindata"))
                    {
                        data = R"({"rid":1,"full_update":true,"categories":{"Docs":{"name":"Docs","savePath":"/category-disk"}},"server_state":{},"torrents":{},"tags":)" + tags + "}";
                        type = "application/json";
                    }
                    else if (path.endsWith(u"/app/preferences"))
                    {
                        data = R"({"save_path":"/srv/downloads","auto_tmm_enabled":true,"use_category_paths_in_manual_mode":false,"temp_path":"/srv/incomplete","temp_path_enabled":true,"add_stopped_enabled":false,"torrent_content_layout":"Original","torrent_stop_condition":"None"})";
                        type = "application/json";
                    }
                    else if (path.endsWith(u"/app/getFreeSpaceAtPath"))
                    {
                        const auto queried = query.queryItemValue(u"path"_s, QUrl::FullyDecoded);
                        data = (queried == u"/missing") ? "-1" : "4294967296";
                        if (queried == u"/old")
                        {
                            data = "10";
                            delay = 900;
                        }
                    }
                    else if (path.endsWith(u"/torrents/fetchMetadata") || path.endsWith(u"/torrents/parseMetadata"))
                    {
                        type = "application/json";
                        data = R"({"hash":")" + QByteArray(40, 'b') + R"(","infohash_v1":")" + QByteArray(40, 'a')
                            + R"(","infohash_v2":")" + QByteArray(64, 'b')
                            + R"(","info":{"name":"sample","length":5,"files":[{"path":"test","length":5}]}})";
                        if (!metadataOverride.isEmpty())
                            data = metadataOverride;
                        if (path.endsWith(u"/torrents/parseMetadata"))
                            data = "[" + data + "]";
                    }
                    else if (path.endsWith(u"/torrents/saveMetadata"))
                    {
                        type = "application/x-bittorrent";
                        data = torrent;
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
                    if (path.endsWith(u"/torrents/fetchMetadata") || path.endsWith(u"/torrents/parseMetadata"))
                        delay = 325;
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

    Remote::ConnectionOptions options() const
    {
        Remote::ConnectionOptions result;
        result.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort()));
        return result;
    }

    QByteArray api;
    QList<QByteArray> adds;
    const QByteArray torrent = "d4:infod6:lengthi5e4:name4:testee";
    QByteArray metadataOverride;
    QByteArray tags = "[]";
};

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QScopeGuard>
#include <QSplitter>
#include <QTextEdit>
#include <QTextOption>
#include <QToolButton>
#include <QTreeWidget>
#include "remote/appearance.h"
#include "remote/localization.h"

#include <QListWidget>
#include <algorithm>

class LayoutChecks : public QObject
{
    Q_OBJECT

private slots:
    void capture_data()
    {
        QTest::addColumn<bool>("files");
        QTest::addColumn<bool>("chinese");
        QTest::newRow("file-en") << true << false;
        QTest::newRow("links-en") << false << false;
        QTest::newRow("file-zh") << true << true;
        QTest::newRow("links-zh") << false << true;
    }

    void capture()
    {
        QFETCH(bool, files);
        QFETCH(bool, chinese);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(chinese ? Remote::Localization::Language::SimplifiedChinese
                                             : Remote::Localization::Language::English));
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);

        QWidget owner;
        const auto available = owner.screen()->availableGeometry();
        owner.setGeometry(QRect(available.topLeft() + QPoint(available.width() / 3, available.height() / 5),
            QSize(available.width() / 3, available.height() / 2)));
        owner.show();
        QTest::qWait(50);
        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs, &owner);
        if (!files)
            dialog.setURLs({});
        dialog.show();
        const auto capture = [&](const QString &suffix)
        {
            const auto name = QString::fromLatin1(QTest::currentDataTag()) + suffix + u".png"_s;
            return dialog.grab().save(QDir(qEnvironmentVariable("QBITRA_LAYOUT_DIR")).filePath(name));
        };
        const auto checkedGeometry = [&](QSize preferred, QPoint center)
        {
            QCOMPARE(dialog.size(), preferred.boundedTo(available.size() * 0.9));
            const auto frame = dialog.frameGeometry();
            QVERIFY(available.contains(frame));
            QRect ideal(QPoint(0, 0), frame.size());
            ideal.moveCenter(center);
            const QPoint expected(
                std::clamp(ideal.x(), available.left(), available.right() - frame.width() + 1),
                std::clamp(ideal.y(), available.top(), available.bottom() - frame.height() + 1));
            QVERIFY2((frame.topLeft() - expected).manhattanLength() <= 3, qPrintable(
                QString(u"Frame top left (%1, %2), expected (%3, %4)"_s)
                    .arg(frame.x()).arg(frame.y()).arg(expected.x()).arg(expected.y())));
            qInfo() << "dialog" << frame << "anchor" << center << "work area" << available;
        };
        auto *scroll = dialog.findChild<QScrollArea *>(u"scrollArea_2"_s);
        auto *tree = dialog.findChild<QTreeWidget *>(u"torrentMetadataFiles"_s);
        auto *pane = dialog.findChild<QWidget *>(u"layoutWidget"_s);
        auto *retrieve = dialog.findChild<QPushButton *>(u"previewTorrentMetadata"_s);
        auto *toggle = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
        QVERIFY(scroll && tree && pane && retrieve);
        auto *save = dialog.findChild<QLineEdit *>(u"remoteSavePath"_s);
        QVERIFY(save);
        QTRY_COMPARE(save->placeholderText(), u"/srv/downloads"_s);
        QVERIFY(!pane->isVisible());
        QCOMPARE(dialog.findChild<QLabel *>(u"label_infos"_s)->isHidden(), files);
        QCOMPARE(dialog.findChild<QComboBox *>(u"torrentAddCategory"_s)->currentText(), chinese ? u"未分类"_s : u"Uncategorized"_s);
        checkedGeometry(files ? QSize(460, 640) : QSize(501, 220), owner.frameGeometry().center());
        QVERIFY(!QTest::currentTestFailed());
        QVERIFY(capture(u"-entry"_s));

        const QString magnet = u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789"_s;
        if (files)
        {
            const auto path = QDir(qEnvironmentVariable("QBITRA_LAYOUT_DIR")).filePath(u"Example Linux image.torrent"_s);
            QFile torrent(path);
            QVERIFY(torrent.open(QIODevice::WriteOnly));
            torrent.write("d4:infod6:lengthi5e4:name4:testee");
            torrent.close();
            dialog.addLocalFiles({path});
        }
        else
        {
            QVERIFY(toggle && !toggle->isChecked() && !scroll->isVisible());
            dialog.setURLs({magnet});
            QTRY_COMPARE(tree->topLevelItemCount(), 1);
            QVERIFY(!tree->isVisible());
            checkedGeometry(QSize(501, 220), owner.frameGeometry().center());
            QVERIFY(!QTest::currentTestFailed());
            dialog.setURLs({});
            QVERIFY(!tree->isVisible());
            const QPoint beforeOptions = dialog.frameGeometry().center();
            toggle->click();
            QVERIFY(scroll->isVisible() && !pane->isVisible());
            checkedGeometry(QSize(501, 610), beforeOptions);
            QVERIFY(!QTest::currentTestFailed());
            QVERIFY(capture(u"-options"_s));
            dialog.setURLs({magnet});
        }

        const QSize pendingSize = files ? QSize(460, 640) : QSize(501, 610);
        const QSize detailedSize = files ? QSize(900, 680) : QSize(900, 720);
        const QPoint beforeDetails = dialog.frameGeometry().center();
        QTRY_VERIFY(retrieve->isVisible());
        QVERIFY(!pane->isVisible());
        checkedGeometry(pendingSize, beforeDetails);
        QVERIFY(!QTest::currentTestFailed());
        QVERIFY(capture(u"-waiting"_s));
        QTRY_VERIFY(pane->isVisible() && tree->isVisible() && tree->topLevelItemCount() == 1);
        checkedGeometry(detailedSize, beforeDetails);
        QVERIFY(!QTest::currentTestFailed());
        if (dialog.width() >= 700)
        {
            QTest::qWait(80);
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        }
        const auto verticalBounds = [&](const QString &name)
        {
            const auto *widget = dialog.findChild<QWidget *>(name);
            return QRect(widget->mapTo(&dialog, QPoint()), widget->size());
        };
        const QStringList optionRows {u"torrentAddState"_s, u"torrentAddStopCondition"_s,
            u"torrentAddQueueTop"_s, u"torrentAddSequential"_s, u"torrentAddFirstLast"_s,
            u"torrentAddContentLayout"_s};
        for (qsizetype i = 1; i < optionRows.size(); ++i)
            QVERIFY2(verticalBounds(optionRows[i - 1]).bottom() < verticalBounds(optionRows[i]).top(),
                qPrintable(optionRows[i - 1] + u" / "_s + optionRows[i]));
        QVERIFY(capture(u"-details"_s));

        const QPoint beforeReset = dialog.frameGeometry().center();
        if (files)
        {
            auto *list = dialog.findChild<QListWidget *>(u"torrentFiles"_s);
            auto *remove = dialog.findChild<QPushButton *>(u"removeTorrentFiles"_s);
            QVERIFY(list && remove);
            list->selectAll();
            remove->click();
        }
        else
        {
            dialog.setURLs({magnet, u"https://example.test/sample.torrent"_s});
        }
        QTRY_VERIFY(!pane->isVisible());
        checkedGeometry(pendingSize, beforeReset);
        QVERIFY(!QTest::currentTestFailed());

        if (!files)
        {
            const QPoint beforeCollapse = dialog.frameGeometry().center();
            toggle->click();
            QVERIFY(!scroll->isVisible());
            QVERIFY(dialog.findChild<QTextEdit *>(u"textUrls"_s)->toPlainText().contains(magnet));
            checkedGeometry(QSize(501, 220), beforeCollapse);
            QVERIFY(!QTest::currentTestFailed());
        }
    }

    void tagSelectorLayout_data()
    {
        QTest::addColumn<bool>("files");
        QTest::addColumn<bool>("chinese");
        QTest::addColumn<bool>("dark");
        for (const bool files : {true, false})
        {
            for (const bool chinese : {false, true})
            {
                for (const bool dark : {false, true})
                {
                    QByteArray name = files ? "file" : "links";
                    name += chinese ? "-zh" : "-en";
                    name += dark ? "-dark" : "-light";
                    QTest::newRow(name.constData()) << files << chinese << dark;
                }
            }
        }
    }

    void tagSelectorLayout()
    {
        QFETCH(bool, files);
        QFETCH(bool, chinese);
        QFETCH(bool, dark);
        const auto previousStyle = Remote::styleChoice();
        const auto previousScheme = Remote::colorScheme();
        const auto restoreAppearance = qScopeGuard([previousStyle, previousScheme]
        {
            Remote::setStyleChoice(previousStyle);
            Remote::setColorScheme(previousScheme);
        });
        Remote::setStyleChoice(Remote::StyleChoice::Fusion);
        Remote::setColorScheme(dark ? Remote::ColorScheme::Dark : Remote::ColorScheme::Light);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(chinese ? Remote::Localization::Language::SimplifiedChinese
                                             : Remote::Localization::Language::English));

        const auto longEnglish = u"Very long release "_s + QString(110, u'x');
        const auto longChinese = u"长标签-"_s + QString(124, u'测');
        QStringList availableTags {longEnglish, longChinese};
        for (int row = 0; row < 498; ++row)
            availableTags.append(u"Release %1"_s.arg(row + 1, 3, 10, u'0'));
        const auto selectedTags = availableTags.mid(0, 50);
        Server server;
        server.tags = QJsonDocument(QJsonArray::fromStringList(availableTags)).toJson(QJsonDocument::Compact);
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);

        AddTorrentDialog dialog(&connection, files ? AddTorrentDialog::Mode::Files : AddTorrentDialog::Mode::URLs);
        if (!files)
            dialog.setURLs({});
        dialog.show();
        auto *scroll = dialog.findChild<QScrollArea *>(u"scrollArea_2"_s);
        auto *selector = dialog.findChild<Remote::TagSelector *>(u"torrentAddTags"_s);
        auto *category = dialog.findChild<QComboBox *>(u"torrentAddCategory"_s);
        auto *save = dialog.findChild<QLineEdit *>(u"remoteSavePath"_s);
        QVERIFY(scroll && selector && category && save);
        QTRY_COMPARE(save->placeholderText(), u"/srv/downloads"_s);
        if (!files)
        {
            auto *toggle = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
            QVERIFY(toggle && !toggle->isChecked());
            toggle->click();
        }
        QTRY_VERIFY(selector->isVisible());
        scroll->ensureWidgetVisible(selector);
        const auto emptyDialogSize = dialog.size();
        const auto emptySelectorSize = selector->size();
        selector->setAvailableTags(availableTags);
        selector->setTags(selectedTags);
        QCoreApplication::processEvents();
        QCOMPARE(selector->tags().size(), selectedTags.size());
        QCOMPARE(dialog.size(), emptyDialogSize);
        QCOMPARE(selector->size(), emptySelectorSize);
        QCOMPARE(selector->mapTo(&dialog, QPoint()).x(), category->mapTo(&dialog, QPoint()).x());
        QVERIFY(scroll->widget()->rect().contains(QRect(selector->mapTo(scroll->widget(), QPoint()), selector->size())));

        auto *summary = selector->findChild<QAbstractButton *>(u"torrentTagSummary"_s);
        auto *popup = selector->findChild<QWidget *>(u"torrentTagPopup"_s);
        auto *search = selector->findChild<QLineEdit *>(u"torrentTagSearch"_s);
        auto *list = selector->findChild<QListWidget *>(u"torrentTagList"_s);
        auto *newNames = selector->findChild<QLineEdit *>(u"torrentTagNewNames"_s);
        auto *addNames = selector->findChild<QAbstractButton *>(u"torrentTagAddNames"_s);
        auto *selectedOnly = selector->findChild<QAbstractButton *>(u"torrentTagSelectedOnly"_s);
        auto *clear = selector->findChild<QAbstractButton *>(u"torrentTagClear"_s);
        auto *done = selector->findChild<QAbstractButton *>(u"torrentTagDone"_s);
        auto *fullName = selector->findChild<QPlainTextEdit *>(u"torrentTagFullName"_s);
        QVERIFY(summary && popup && search && list && newNames && addNames && selectedOnly && clear && done && fullName);
        const auto capture = [&](QWidget *widget, const QString &suffix)
        {
            const auto name = u"tags-"_s + QString::fromLatin1(QTest::currentDataTag()) + suffix + u".png"_s;
            return widget->grab().save(QDir(qEnvironmentVariable("QBITRA_LAYOUT_DIR")).filePath(name));
        };
        QVERIFY(capture(&dialog, u"-selected"_s));
        QTest::mouseClick(summary, Qt::LeftButton);
        QTRY_VERIFY(popup->isVisible());
        QTRY_COMPARE(list->count(), availableTags.size());
        const auto fullTag = chinese ? longChinese : longEnglish;
        auto *longItem = list->findItems(fullTag, Qt::MatchExactly).value(0);
        QVERIFY(longItem);
        list->setCurrentItem(longItem);
        list->scrollToItem(longItem);
        QTRY_VERIFY(fullName->isVisible() && fullName->toPlainText().contains(fullTag));
        QVERIFY(fullName->isReadOnly());
        QCOMPARE(fullName->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QCOMPARE(fullName->wordWrapMode(), QTextOption::WrapAtWordBoundaryOrAnywhere);
        QCoreApplication::processEvents();
        const QList<QWidget *> popupFields {search, list, newNames, addNames, selectedOnly, clear, done, fullName};
        const auto verifyPopupGeometry = [&]
        {
            QVERIFY(popup->screen()->availableGeometry().contains(popup->frameGeometry()));
            QVERIFY(list->viewport()->width() > 0 && list->viewport()->height() > 0);
            QCOMPARE(list->horizontalScrollBar()->maximum(), 0);
            for (qsizetype row = 0; row < popupFields.size(); ++row)
            {
                const auto *field = popupFields[row];
                QVERIFY2(field->isVisible(), qPrintable(field->objectName()));
                const QRect bounds(field->mapTo(popup, QPoint()), field->size());
                QVERIFY2(popup->rect().contains(bounds), qPrintable(field->objectName()));
                for (qsizetype otherRow = row + 1; otherRow < popupFields.size(); ++otherRow)
                {
                    const auto *other = popupFields[otherRow];
                    const QRect otherBounds(other->mapTo(popup, QPoint()), other->size());
                    QVERIFY2(!bounds.intersects(otherBounds), qPrintable(field->objectName() + u" / "_s + other->objectName()));
                }
            }
        };
        verifyPopupGeometry();
        QVERIFY(!QTest::currentTestFailed());
        QVERIFY(capture(popup, u"-popup"_s));
        QTest::mouseClick(done, Qt::LeftButton);
        QTRY_VERIFY(!popup->isVisible());
        QVERIFY(dialog.isVisible());
        QCOMPARE(selector->tags().size(), selectedTags.size());

        const auto available = dialog.screen()->availableGeometry();
        dialog.move(available.right() - dialog.frameGeometry().width() + 1,
            available.bottom() - dialog.frameGeometry().height() + 1);
        QTest::mouseClick(summary, Qt::LeftButton);
        QTRY_VERIFY(popup->isVisible());
        QCoreApplication::processEvents();
        verifyPopupGeometry();
        QVERIFY(!QTest::currentTestFailed());
        QVERIFY(capture(popup, u"-popup-edge"_s));
        QTest::mouseClick(done, Qt::LeftButton);
        QTRY_VERIFY(!popup->isVisible());
        QCOMPARE(server.adds.size(), 0);
    }

    void longChineseMagnetDetails()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(Remote::Localization::Language::SimplifiedChinese));
        Server server;
        QJsonArray files;
        for (int row = 0; row < 45; ++row)
        {
            const auto filename = u"演示目录/%1—"_s.arg(row + 1) + QString(u'测').repeated(42) + u".mkv"_s;
            files.append(QJsonObject {{u"path"_s, filename}, {u"length"_s, 3072}});
        }
        server.metadataOverride = QJsonDocument(QJsonObject {
            {u"infohash_v1"_s, QString(40, u'a')},
            {u"comment"_s, QString(u'注').repeated(120)},
            {u"info"_s, QJsonObject {{u"name"_s, QString(u'长').repeated(100)}, {u"length"_s, 45 * 3072}, {u"files"_s, files}}}
        }).toJson();
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);

        AddTorrentDialog dialog(&connection, AddTorrentDialog::Mode::URLs);
        dialog.setURLs({});
        dialog.show();
        auto *toggle = dialog.findChild<QToolButton *>(u"addTorrentOptionsButton"_s);
        auto *notice = dialog.findChild<QLabel *>(u"torrentMetadataStatus"_s);
        auto *buttonBox = dialog.findChild<QWidget *>(u"buttonBox"_s);
        auto *pane = dialog.findChild<QWidget *>(u"layoutWidget"_s);
        auto *scroll = dialog.findChild<QScrollArea *>(u"scrollArea_2"_s);
        auto *tree = dialog.findChild<QTreeWidget *>(u"torrentMetadataFiles"_s);
        QVERIFY(toggle && notice && buttonBox && pane && tree && scroll);
        dialog.setURLs({u"magnet:?xt=urn:btih:0123456789012345678901234567890123456789"_s});
        QTRY_VERIFY(notice->isVisible());
        QVERIFY(notice->mapTo(&dialog, QPoint()).y() + notice->height() <= buttonBox->mapTo(&dialog, QPoint()).y());
        QVERIFY(notice->width() > buttonBox->width());
        toggle->click();
        QTRY_VERIFY(tree->isVisible() && tree->topLevelItemCount() == 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 45);

        const auto position = [&](const QString &name)
        {
            return dialog.findChild<QWidget *>(name)->mapTo(&dialog, QPoint()).x();
        };
        const auto fieldsX = position(u"torrentAddRename"_s);
        QVERIFY(dialog.findChild<Remote::TagSelector *>(u"torrentAddTags"_s));
        QCOMPARE(position(u"torrentAddCategory"_s), fieldsX);
        QCOMPARE(position(u"torrentAddTags"_s), fieldsX);
        QCOMPARE(position(u"torrentAddStopCondition"_s), fieldsX);
        QCOMPARE(position(u"torrentAddContentLayout"_s), fieldsX);
        auto *file = tree->topLevelItem(0)->child(0);
        auto *priority = qobject_cast<QComboBox *>(tree->itemWidget(file, 2));
        QVERIFY(priority && priority->isVisible());
        QTRY_VERIFY(tree->columnWidth(2) >= priority->sizeHint().width());
        QVERIFY(tree->visualItemRect(file).height() >= priority->sizeHint().height());
        QVERIFY(priority->geometry().right() < tree->viewport()->width());
        QVERIFY(tree->columnWidth(0) > tree->columnWidth(2));
        QCOMPARE(file->textAlignment(1), Qt::AlignRight | Qt::AlignVCenter);
        priority->setCurrentIndex(2);
        QCOMPARE(priority->currentData().toInt(), 7);

        QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0 && tree->verticalScrollBar()->maximum() > 0);
        const QPoint detailsPosition = pane->mapTo(&dialog, QPoint());
        const int fileScroll = tree->verticalScrollBar()->value();
        scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
        QCOMPARE(pane->mapTo(&dialog, QPoint()), detailsPosition);
        QCOMPARE(tree->verticalScrollBar()->value(), fileScroll);
        scroll->verticalScrollBar()->setValue(0);
        QVERIFY(dialog.grab().save(QDir(qEnvironmentVariable("QBITRA_LAYOUT_DIR")).filePath(u"long-magnet-details-zh.png"_s)));
    }

    void metadataCompatibilityNotice()
    {
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(Remote::Localization::Language::SimplifiedChinese));

        Server unsupported("2.11.8");
        Server minimumSupported("2.11.9");
        Connection connection;
        connection.connectToServer(unsupported.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);

        AddTorrentDialog dialog(&connection, AddTorrentDialog::Mode::Files);
        dialog.show();
        auto *notice = dialog.findChild<QLabel *>(u"torrentMetadataCompatibility"_s);
        QVERIFY(notice && notice->isVisible() && notice->wordWrap());
        QCOMPARE(notice->text(), u"文件预览需要 WebAPI 2.11.9 及以上（当前：2.11.8）。"_s);
        auto *scroll = dialog.findChild<QScrollArea *>(u"scrollArea_2"_s);
        auto *buttons = dialog.findChild<QWidget *>(u"buttonBox"_s);
        QVERIFY(scroll && buttons);
        QVERIFY(notice->geometry().top() > scroll->mapTo(&dialog, QPoint()).y() + scroll->height() - 1);
        QVERIFY(notice->geometry().bottom() < buttons->mapTo(&dialog, QPoint()).y());
        QVERIFY2(notice->height() <= 2 * notice->fontMetrics().lineSpacing() + 4, qPrintable(QString::number(notice->height())));
        QVERIFY(buttons->mapTo(&dialog, QPoint()).y() - notice->geometry().bottom() <= 18);
        QVERIFY(dialog.grab().save(QDir(qEnvironmentVariable("QBITRA_LAYOUT_DIR")).filePath(u"metadata-compatibility-zh.png"_s)));

        AddTorrentDialog links(&connection, AddTorrentDialog::Mode::URLs);
        links.show();
        QVERIFY(links.findChild<QLabel *>(u"torrentMetadataCompatibility"_s)->isHidden());
        connection.disconnectFromServer();
        QVERIFY(notice->isHidden());

        connection.connectToServer(minimumSupported.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        AddTorrentDialog supportedDialog(&connection, AddTorrentDialog::Mode::Files);
        supportedDialog.show();
        QVERIFY(supportedDialog.findChild<QLabel *>(u"torrentMetadataCompatibility"_s)->isHidden());
    }

    void clampsWindowNearScreenEdge()
    {
        Server server;
        Connection connection;
        connection.connectToServer(server.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QWidget owner;
        const auto available = owner.screen()->availableGeometry();
        owner.resize(170, 140);
        owner.move(available.right() - 175, available.bottom() - 150);
        owner.show();
        AddTorrentDialog dialog(&connection, AddTorrentDialog::Mode::URLs, &owner);
        dialog.setURLs({});
        dialog.show();
        QTRY_VERIFY(available.contains(dialog.frameGeometry()));
        QCOMPARE(dialog.frameGeometry().right(), available.right());
        QCOMPARE(dialog.frameGeometry().bottom(), available.bottom());
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    Remote::initializeAppearance(nullptr);
    LayoutChecks checks;
    return QTest::qExec(&checks, argc, argv);
}
#include "add_layout_probe.moc"
