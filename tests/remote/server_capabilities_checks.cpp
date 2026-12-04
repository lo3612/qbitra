// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAction>
#include <QDir>
#include <QFont>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTextBrowser>
#include <QTreeWidget>

#include "remote/appearance.h"
#include "remote/connection.h"
#include "remote/localization.h"
#include "remote/mainwindow.h"
#include "remote/servercapabilitiesdialog.h"
#include "remote/uitememanager.h"

using namespace Qt::Literals::StringLiterals;
using Remote::Connection;
using Remote::Feature;
using Remote::Operation;

namespace
{
    class Mock final : public QTcpServer
    {
    public:
        QByteArray application = "v5.3.0";
        QByteArray api = "2.16.2";
        int writes = 0;

        Mock()
        {
            connect(this, &QTcpServer::newConnection, this, [this]
            {
                while (auto *socket = nextPendingConnection())
                {
                    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                    connect(socket, &QTcpSocket::readyRead, this,
                        [this, socket, input = QByteArray(), done = false]() mutable
                    {
                        input += socket->readAll();
                        if (done || !input.contains("\r\n\r\n"))
                            return;
                        done = true;
                        writes += input.startsWith("POST ");
                        const QByteArray path = input.split(' ').value(1).split('?').first();
                        QByteArray status = "200 OK";
                        QByteArray response;
                        if ((path == "/api/v2/app/version") && !api.contains('.'))
                            status = "404 Not Found";
                        else if ((path == "/api/v2/app/version") || (path == "/version/qbittorrent"))
                            response = application;
                        else if ((path == "/api/v2/app/webapiVersion") || (path == "/version/api"))
                            response = api;
                        else if (path.startsWith("/api/v2/sync/maindata") || path.startsWith("/sync/maindata"))
                            response = R"({"rid":1,"full_update":true,"torrents":{},"server_state":{}})";
                        else
                            status = "404 Not Found";
                        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                            + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                        socket->disconnectFromHost();
                    });
                }
            });
        }

        Remote::ConnectionOptions options() const
        {
            Remote::ConnectionOptions result;
            result.baseUrl = QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort()));
            result.profileName = u"Capability test"_s;
            result.pollIntervalMs = 60000;
            result.autoReconnect = false;
            return result;
        }
    };

    QTreeWidgetItem *findOperation(QTreeWidget *table, const Operation operation)
    {
        for (int row = 0; row < table->topLevelItemCount(); ++row)
        {
            auto *item = table->topLevelItem(row);
            const QVariant value = item->data(0, Qt::UserRole);
            if (value.isValid() && (value.toInt() == static_cast<int>(operation)))
                return item;
        }
        return nullptr;
    }

    QTreeWidgetItem *findFeature(QTreeWidget *table, const Feature feature)
    {
        for (int row = 0; row < table->topLevelItemCount(); ++row)
        {
            auto *item = table->topLevelItem(row);
            const QVariant value = item->data(0, Qt::UserRole + 1);
            if (value.isValid() && (value.toInt() == static_cast<int>(feature)))
                return item;
        }
        return nullptr;
    }

    int visibleRows(QTreeWidget *table)
    {
        int count = 0;
        for (int row = 0; row < table->topLevelItemCount(); ++row)
            count += !table->topLevelItem(row)->isHidden();
        return count;
    }
}

class ServerCapabilitiesChecks final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        Remote::initializeAppearance();
        Remote::setStyleChoice(Remote::StyleChoice::Fusion);
    }

    void disconnectedAndSearch()
    {
        Connection connection;
        Remote::ServerCapabilitiesDialog dialog(&connection);
        auto *table = dialog.findChild<QTreeWidget *>(u"serverCapabilitiesTable"_s);
        auto *filter = dialog.findChild<QLineEdit *>(u"serverCapabilitiesFilter"_s);
        auto *details = dialog.findChild<QTextBrowser *>(u"serverCapabilitiesDetails"_s);
        QVERIFY(table && filter && details);
        QCOMPARE(table->topLevelItemCount(), 108);
        int limitations = 0;
        for (int row = 0; row < table->topLevelItemCount(); ++row)
        {
            const auto *item = table->topLevelItem(row);
            QVERIFY(!item->icon(0).isNull());
            QVERIFY(!item->icon(1).isNull());
            QVERIFY(!item->toolTip(0).isEmpty());
            if (!item->data(0, Qt::UserRole).isValid())
            {
                QCOMPARE(item->text(1), u"Client limitation"_s);
                ++limitations;
            }
            else
                QCOMPARE(item->text(1), u"Not connected"_s);
        }
        QCOMPARE(limitations, 1);
        filter->setText(u"  BANDWIDTH  "_s);
        QCOMPARE(visibleRows(table), 1);
        QCOMPARE(table->currentItem(), findOperation(table, Operation::TorrentDownloadFile));
        QVERIFY(details->toPlainText().contains(u"saved prefix"));
        filter->setText(u"no-such-capability"_s);
        QCOMPARE(visibleRows(table), 0);
        QVERIFY(details->toPlainText().contains(u"No matching features"));
        filter->clear();
        QCOMPARE(visibleRows(table), 108);
        dialog.show();
        QVERIFY(dialog.isVisible());
        QTest::qWait(100);
        const QString folder = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
        if (!folder.isEmpty())
            QVERIFY(dialog.grab().save(folder + u"/capabilities-disconnected.png"_s));
        QTest::keyClick(&dialog, Qt::Key_Escape);
        QVERIFY(!dialog.isVisible());
    }

    void legacyDoesNotExposeV2Endpoints()
    {
        const auto profile = Remote::APIProfile::fromVersions(u"v4.0.4"_s, u"17"_s);
        QVERIFY(profile);
        for (int value = static_cast<int>(Operation::Login); value <= static_cast<int>(Operation::CreatorDeleteTask); ++value)
        {
            const auto endpoint = profile->endpoint(static_cast<Operation>(value));
            QVERIFY2(!endpoint || !endpoint->startsWith(u"/api/v2/"), qPrintable(endpoint.value_or(QString())));
        }
    }

    void versionSupport_data()
    {
        QTest::addColumn<QByteArray>("application");
        QTest::addColumn<QByteArray>("api");
        QTest::addColumn<bool>("metadata");
        QTest::addColumn<bool>("downloads");
        QTest::addColumn<bool>("renameFolder");
        QTest::addColumn<bool>("tiers");
        QTest::newRow("legacy") << QByteArray("v4.0.4") << QByteArray("17") << false << false << false << false;
        QTest::newRow("4.1") << QByteArray("v4.1.0") << QByteArray("2.0.0") << false << false << false << false;
        QTest::newRow("rename-exception") << QByteArray("v4.3.3") << QByteArray("2.7.0") << false << false << true << false;
        QTest::newRow("older-v2") << QByteArray("v4.3.9") << QByteArray("2.8.3") << false << false << true << false;
        QTest::newRow("4.6") << QByteArray("v4.6.0") << QByteArray("2.9.2") << false << false << true << false;
        QTest::newRow("5.0") << QByteArray("v5.0.0") << QByteArray("2.11.2") << false << false << true << false;
        QTest::newRow("5.3") << QByteArray("v5.3.0") << QByteArray("2.16.2") << true << true << true << true;
    }

    void versionSupport()
    {
        QFETCH(QByteArray, application);
        QFETCH(QByteArray, api);
        QFETCH(bool, metadata);
        QFETCH(bool, downloads);
        QFETCH(bool, renameFolder);
        QFETCH(bool, tiers);
        Mock mock;
        mock.application = application;
        mock.api = api;
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(mock.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::ServerCapabilitiesDialog dialog(&connection);
        auto *table = dialog.findChild<QTreeWidget *>(u"serverCapabilitiesTable"_s);
        const auto status = [](const bool available) { return available ? u"Available"_s : u"Unavailable"_s; };
        QCOMPARE(findOperation(table, Operation::FetchMetadata)->text(1), status(metadata));
        QCOMPARE(findOperation(table, Operation::TorrentDownloadFile)->text(1), status(downloads));
        QCOMPARE(findOperation(table, Operation::RenameFolder)->text(1), status(renameFolder));
        // Two rows use EditTracker, so find the tier row by its label.
        QCOMPARE(table->findItems(u"Tracker tiers"_s, Qt::MatchExactly).first()->text(1), status(tiers));
        QCOMPARE(findOperation(table, Operation::Start)->text(1), u"Available"_s);
        if (api == "2.16.2")
        {
            int available = 0;
            for (int row = 0; row < table->topLevelItemCount(); ++row)
                available += table->topLevelItem(row)->text(1) == u"Available";
            QCOMPARE(available, 107);
        }
        for (const auto operation : {Operation::MainData, Operation::TorrentProperties, Operation::TorrentPeers,
            Operation::TorrentFiles, Operation::TorrentPieceStates, Operation::RenameTorrent, Operation::SetLocation,
            Operation::AutomaticManagement, Operation::SequentialDownload, Operation::FirstLastPiecePriority,
            Operation::SuperSeeding, Operation::ToggleSpeedLimits, Operation::TorrentDownloadLimit,
            Operation::TorrentUploadLimit, Operation::SetCategory, Operation::AddTrackers, Operation::TorrentTrackers})
            QCOMPARE(findOperation(table, operation)->text(1), u"Available"_s);
        if (api == "17")
        {
            for (const auto operation : {Operation::ServerCookies, Operation::SendTestEmail,
                Operation::NetworkInterfaceList, Operation::RSSImportRules, Operation::RSSCloneRule,
                Operation::TorrentPieceAvailability, Operation::ShutdownServer})
                QCOMPARE(findOperation(table, operation)->text(1), u"Unavailable"_s);
            for (const auto feature : {Feature::ExplicitAddSavePath, Feature::StructuredAddResult,
                Feature::ReliableHTTPAddAcceptance, Feature::MultipleFilePriorities, Feature::FileIndexes,
                Feature::TrackerRemoveEncodedURLs, Feature::PartialCategoryEditing, Feature::SparsePreferences,
                Feature::InactiveSeedingLimit, Feature::TorrentShareLimitAction, Feature::SharingLimitMode,
                Feature::PreAddContentRename, Feature::AddContentLayout, Feature::AddQueueTop, Feature::AdvancedAddOptions,
                Feature::AddSeedMode})
                QCOMPARE(findFeature(table, feature)->text(1), u"Unavailable"_s);
        }
        auto *filter = dialog.findChild<QLineEdit *>(u"serverCapabilitiesFilter"_s);
        filter->setText(u"bandwidth"_s);
        connection.disconnectFromServer();
        QCOMPARE(filter->text(), u"bandwidth"_s);
        QCOMPARE(findOperation(table, Operation::TorrentDownloadFile)->text(1), u"Not connected"_s);
        connection.connectToServer(mock.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QCOMPARE(filter->text(), u"bandwidth"_s);
        QCOMPARE(findOperation(table, Operation::TorrentDownloadFile)->text(1), status(downloads));
        QCOMPARE(mock.writes, 0);
    }

    void expandedVersionBoundaries_data()
    {
        QTest::addColumn<QByteArray>("application");
        QTest::addColumn<QByteArray>("api");
        QTest::addColumn<int>("operation");
        QTest::addColumn<int>("feature");
        QTest::addColumn<bool>("available");
        const auto featureRow = [](const char *name, const char *application, const char *api,
            const Feature feature, const bool available)
        {
            QTest::newRow(name) << QByteArray(application) << QByteArray(api) << -1
                << static_cast<int>(feature) << available;
        };
        const auto operationRow = [](const char *name, const char *api, const Operation operation, const bool available)
        {
            QTest::newRow(name) << QByteArray("v5.3.0") << QByteArray(api)
                << static_cast<int>(operation) << -1 << available;
        };
        featureRow("save-path-before", "v4.1.5", "2.1.9", Feature::ExplicitAddSavePath, false);
        featureRow("save-path-at", "v4.1.5", "2.2.0", Feature::ExplicitAddSavePath, true);
        featureRow("multi-priority-before", "v4.1.5", "2.1.9", Feature::MultipleFilePriorities, false);
        featureRow("multi-priority-at", "v4.1.5", "2.2.0", Feature::MultipleFilePriorities, true);
        featureRow("file-index-before", "v4.3.8", "2.8.1", Feature::FileIndexes, false);
        featureRow("file-index-at", "v4.3.8", "2.8.2", Feature::FileIndexes, true);
        featureRow("structured-add-before", "v5.1.0", "2.13.0", Feature::StructuredAddResult, false);
        featureRow("structured-add-at", "v5.1.0", "2.14.0", Feature::StructuredAddResult, true);
        featureRow("http-add-before", "v4.1.3", "2.1.0", Feature::ReliableHTTPAddAcceptance, false);
        featureRow("http-add-at", "v4.1.4", "2.1.0", Feature::ReliableHTTPAddAcceptance, true);
        featureRow("encoded-trackers-before", "v5.0.3", "2.11.2", Feature::TrackerRemoveEncodedURLs, false);
        featureRow("encoded-trackers-at", "v5.0.4", "2.11.2", Feature::TrackerRemoveEncodedURLs, true);
        featureRow("partial-category-before", "v5.3.0", "2.16.1", Feature::PartialCategoryEditing, false);
        featureRow("partial-category-at", "v5.3.0", "2.16.2", Feature::PartialCategoryEditing, true);
        featureRow("partial-settings-before", "v4.3.1", "2.6.0", Feature::SparsePreferences, false);
        featureRow("partial-settings-at", "v4.3.1", "2.6.1", Feature::SparsePreferences, true);
        featureRow("inactive-old-app", "v4.5.5", "2.9.2", Feature::InactiveSeedingLimit, false);
        featureRow("inactive-old-api", "v4.6.0", "2.9.1", Feature::InactiveSeedingLimit, false);
        featureRow("inactive-at", "v4.6.0", "2.9.2", Feature::InactiveSeedingLimit, true);
        featureRow("limit-action-before", "v5.2.0", "2.15.0", Feature::TorrentShareLimitAction, false);
        featureRow("limit-action-at", "v5.2.0", "2.15.1", Feature::TorrentShareLimitAction, true);
        featureRow("limit-mode-old-app", "v5.2.0", "2.16.2", Feature::SharingLimitMode, false);
        featureRow("limit-mode-old-api", "v5.3.0", "2.16.1", Feature::SharingLimitMode, false);
        featureRow("limit-mode-at", "v5.3.0", "2.16.2", Feature::SharingLimitMode, true);
        featureRow("pre-add-rename-before", "v5.1.0", "2.13.0", Feature::PreAddContentRename, false);
        featureRow("pre-add-rename-at", "v5.1.0", "2.14.0", Feature::PreAddContentRename, true);
        featureRow("add-layout-before", "v4.3.0", "2.6.1", Feature::AddContentLayout, false);
        featureRow("add-layout-at", "v4.3.0", "2.7.0", Feature::AddContentLayout, true);
        featureRow("advanced-add-before", "v5.3.0", "2.16.1", Feature::AdvancedAddOptions, false);
        featureRow("advanced-add-at", "v5.3.0", "2.16.2", Feature::AdvancedAddOptions, true);
        featureRow("queue-top-before", "v4.5.5", "2.9.2", Feature::AddQueueTop, false);
        featureRow("queue-top-at", "v4.6.0", "2.9.2", Feature::AddQueueTop, true);
        featureRow("seed-mode-v2", "v4.1.0", "2.0.0", Feature::AddSeedMode, true);
        operationRow("reannounce-before", "2.0.1", Operation::Reannounce, false);
        operationRow("reannounce-at", "2.0.2", Operation::Reannounce, true);
        operationRow("build-info-before", "2.2.0", Operation::BuildInfo, false);
        operationRow("build-info-at", "2.3.0", Operation::BuildInfo, true);
        operationRow("rotate-key-before", "2.16.1", Operation::RotateAPIKey, false);
        operationRow("rotate-key-at", "2.16.2", Operation::RotateAPIKey, true);
        operationRow("revoke-key-before", "2.16.1", Operation::DeleteAPIKey, false);
        operationRow("revoke-key-at", "2.16.2", Operation::DeleteAPIKey, true);
        operationRow("move-rss", "2.0.0", Operation::RSSMoveItem, true);
        operationRow("preview-rss", "2.0.0", Operation::RSSMatchingArticles, true);
    }

    void expandedVersionBoundaries()
    {
        QFETCH(QByteArray, application);
        QFETCH(QByteArray, api);
        QFETCH(int, operation);
        QFETCH(int, feature);
        QFETCH(bool, available);
        Mock mock;
        mock.application = application;
        mock.api = api;
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(mock.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        Remote::ServerCapabilitiesDialog dialog(&connection);
        auto *table = dialog.findChild<QTreeWidget *>(u"serverCapabilitiesTable"_s);
        QVERIFY(table);
        auto *item = (feature >= 0) ? findFeature(table, static_cast<Feature>(feature))
            : findOperation(table, static_cast<Operation>(operation));
        QVERIFY(item);
        QCOMPARE(item->text(1), available ? u"Available"_s : u"Unavailable"_s);
        QCOMPARE(mock.writes, 0);
    }

    void localizedLayout_data()
    {
        QTest::addColumn<bool>("chinese");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("large");
        QTest::newRow("en-light") << false << false << false;
        QTest::newRow("en-dark") << false << true << false;
        QTest::newRow("zh-light") << true << false << false;
        QTest::newRow("zh-dark") << true << true << false;
        QTest::newRow("zh-large") << true << true << true;
    }

    void localizedLayout()
    {
        QFETCH(bool, chinese);
        QFETCH(bool, dark);
        QFETCH(bool, large);
        Remote::Localization localization(*qApp);
        QVERIFY(localization.install(chinese ? Remote::Localization::Language::SimplifiedChinese
            : Remote::Localization::Language::English));
        Remote::setColorScheme(dark ? Remote::ColorScheme::Dark : Remote::ColorScheme::Light);
        const QFont original = qApp->font();
        if (large)
        {
            QFont font = original;
            font.setPointSizeF(original.pointSizeF() * 1.4);
            qApp->setFont(font);
        }
        Mock mock;
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(mock.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        {
            Remote::MainWindow window(&connection);
            auto *action = window.findChild<QAction *>(u"actionServerCapabilities"_s);
            QVERIFY(action && !action->icon().isNull());
            Remote::ServerCapabilitiesDialog dialog(&connection);
            auto *filter = dialog.findChild<QLineEdit *>(u"serverCapabilitiesFilter"_s);
            auto *table = dialog.findChild<QTreeWidget *>(u"serverCapabilitiesTable"_s);
            auto *details = dialog.findChild<QTextBrowser *>(u"serverCapabilitiesDetails"_s);
            if (chinese)
            {
                QCOMPARE(dialog.windowTitle(), u"服务端能力"_s);
                QCOMPARE(table->headerItem()->text(0), u"功能"_s);
                filter->setText(u"带宽"_s);
                QCOMPARE(visibleRows(table), 1);
                QVERIFY(details->toPlainText().contains(u"前缀"_s));
                filter->clear();
            }
            table->setCurrentItem(findOperation(table, Operation::TorrentDownloadFile));
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            QTest::qWait(100);
            QVERIFY(!dialog.windowIcon().isNull());
            QVERIFY(table->viewport()->width() > 0);
            QVERIFY(details->height() >= details->fontMetrics().lineSpacing() * 5);
            const QString folder = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
            if (!folder.isEmpty())
                QVERIFY(dialog.grab().save(folder + u"/capabilities-%1.png"_s.arg(QString::fromLatin1(QTest::currentDataTag()))));
            filter->setText(chinese ? u"API 密钥"_s : u"API key"_s);
            QCOMPARE(visibleRows(table), 2);
            table->setCurrentItem(findOperation(table, Operation::RotateAPIKey));
            QVERIFY(details->toPlainText().contains(chinese ? u"旧密钥失效"_s : u"invalidates the old one"_s));
            QTest::qWait(50);
            if (!folder.isEmpty())
                QVERIFY(dialog.grab().save(folder + u"/capabilities-api-keys-%1.png"_s.arg(QString::fromLatin1(QTest::currentDataTag()))));
            filter->setText(chinese ? u"添加前重命名"_s : u"Rename content before adding"_s);
            QCOMPARE(visibleRows(table), 1);
            QCOMPARE(table->currentItem()->text(1), chinese ? u"可用"_s : u"Available"_s);
            QVERIFY(details->toPlainText().contains(chinese ? u"回读验证"_s : u"read back"_s));
            QTest::qWait(50);
            if (!folder.isEmpty())
                QVERIFY(dialog.grab().save(folder + u"/capabilities-preadd-rename-%1.png"_s.arg(QString::fromLatin1(QTest::currentDataTag()))));
            filter->clear();
            const auto oldStatusIcon = table->topLevelItem(0)->icon(1).cacheKey();
            Remote::setColorScheme(dark ? Remote::ColorScheme::Light : Remote::ColorScheme::Dark);
            QVERIFY(!table->topLevelItem(0)->icon(1).isNull());
            QVERIFY(table->topLevelItem(0)->icon(1).cacheKey() != oldStatusIcon);
        }
        qApp->setFont(original);
    }
};

QTEST_MAIN(ServerCapabilitiesChecks)
#include "server_capabilities_checks.moc"
