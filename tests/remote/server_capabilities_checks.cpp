// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAction>
#include <QDir>
#include <QFont>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkProxy>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTextBrowser>
#include <QTreeWidget>

#include "remote/apicompatibilitycatalog.h"
#include "remote/appearance.h"
#include "remote/connection.h"
#include "remote/localization.h"
#include "remote/mainwindow.h"
#include "remote/servercapabilitiesdialog.h"
#include "remote/uitememanager.h"

using namespace Qt::Literals::StringLiterals;
using Remote::APIEndpointUsage;
using Remote::APIProfile;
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
        QCOMPARE(table->topLevelItemCount(), 109);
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
        QCOMPARE(visibleRows(table), 109);
        dialog.show();
        QVERIFY(dialog.isVisible());
        QTest::qWait(100);
        const QString folder = qEnvironmentVariable("QBITRA_LAYOUT_DIR");
        if (!folder.isEmpty())
            QVERIFY(dialog.grab().save(folder + u"/capabilities-disconnected.png"_s));
        QTest::keyClick(&dialog, Qt::Key_Escape);
        QVERIFY(!dialog.isVisible());
    }

    void catalogInventory()
    {
        const auto newest = APIProfile::fromVersions(u"v5.3.0"_s, u"2.16.2"_s);
        QVERIFY(newest);
        const QString prefix = u"/api/v2/"_s;
        const auto endpoints = Remote::apiEndpointCatalog();
        QSet<Operation> operations;
        QSet<Operation> declaredOnly;
        for (const auto &entry : endpoints)
        {
            QVERIFY(!operations.contains(entry.operation));
            operations.insert(entry.operation);
            if (entry.usage == APIEndpointUsage::DeclaredOnly)
                declaredOnly.insert(entry.operation);
            QVERIFY(!entry.category.isEmpty() && !entry.name.isEmpty()
                && !entry.requirement.isEmpty() && !entry.description.isEmpty());
            const auto path = newest->endpoint(entry.operation);
            QVERIFY(path && path->startsWith(prefix));
            QVERIFY2(entry.name.startsWith(path->sliced(prefix.size())), qPrintable(entry.name));
        }
        constexpr int operationCount = static_cast<int>(Operation::Count);
        QCOMPARE(endpoints.size(), operationCount);
        for (int value = 0; value < operationCount; ++value)
            QVERIFY(operations.contains(static_cast<Operation>(value)));
        QCOMPARE(declaredOnly, (QSet<Operation> {Operation::Logout, Operation::SearchDownloadTorrent}));

        const auto endpointEntry = [&endpoints](const Operation operation) -> Remote::APIEndpointEntry
        {
            for (const auto &entry : endpoints)
            {
                if (entry.operation == operation)
                    return entry;
            }
            return {};
        };
        for (const auto operation : {Operation::Login, Operation::ApplicationVersion, Operation::APIVersion,
                Operation::MainData, Operation::TorrentInfo, Operation::Categories})
            QVERIFY(endpointEntry(operation).usage == APIEndpointUsage::Internal);
        QVERIFY(endpointEntry(Operation::Start).usage == APIEndpointUsage::UserFacing);
        QVERIFY(endpointEntry(Operation::Logout).description.contains(u"not called"));
        QVERIFY(endpointEntry(Operation::SearchDownloadTorrent).description.contains(u"torrents/add"));
        QVERIFY(endpointEntry(Operation::SetPreferences).requirement.contains(u"2.6.1"));
        QVERIFY(endpointEntry(Operation::SetPreferences).description.contains(u"both API families"));
        QVERIFY(endpointEntry(Operation::RSSMoveItem).requirement.contains(u"no additional version gate"));

        const auto parameters = Remote::apiParameterCatalog();
        QSet<Feature> features;
        for (const auto &entry : parameters)
        {
            QVERIFY(!entry.category.isEmpty() && !entry.name.isEmpty() && !entry.icon.isEmpty()
                && !entry.requirement.isEmpty() && !entry.description.isEmpty());
            if (entry.operation)
                QVERIFY(operations.contains(*entry.operation));
            if (!entry.feature)
                continue;
            QVERIFY(newest->supports(*entry.feature));
            QVERIFY(!features.contains(*entry.feature));
            features.insert(*entry.feature);
        }
        constexpr int featureCount = static_cast<int>(Feature::Count);
        QCOMPARE(features.size(), featureCount);
        for (int value = 0; value < featureCount; ++value)
            QVERIFY(features.contains(static_cast<Feature>(value)));
    }

    void legacyDoesNotExposeV2Endpoints_data()
    {
        QTest::addColumn<QString>("application");
        QTest::addColumn<QString>("api");
        QTest::newRow("legacy-16") << u"v4.0.0"_s << u"16"_s;
        QTest::newRow("legacy-17") << u"v4.0.4"_s << u"17"_s;
    }

    void legacyDoesNotExposeV2Endpoints()
    {
        QFETCH(QString, application);
        QFETCH(QString, api);
        const auto profile = APIProfile::fromVersions(application, api);
        QVERIFY(profile);
        QVERIFY(profile->family() == Remote::APIFamily::Legacy);
        int legacyRoutes = 0;
        const auto endpoints = Remote::apiEndpointCatalog();
        for (const auto &entry : endpoints)
        {
            const auto endpoint = profile->endpoint(entry.operation);
            QVERIFY2(!endpoint || !endpoint->startsWith(u"/api/v2/"), qPrintable(endpoint.value_or(QString())));
            legacyRoutes += endpoint.has_value();
        }
        QCOMPARE(legacyRoutes, 39);
        QCOMPARE(profile->endpoint(Operation::Start).value_or(QString()), u"/command/resume"_s);
        QCOMPARE(profile->endpoint(Operation::Stop).value_or(QString()), u"/command/pause"_s);
        QCOMPARE(profile->endpoint(Operation::SetPreferences).value_or(QString()), u"/command/setPreferences"_s);
        QCOMPARE(profile->stoppedParameter(), u"paused"_s);
        QSet<Feature> supported;
        for (const auto &entry : Remote::apiParameterCatalog())
        {
            if (entry.feature && profile->supports(*entry.feature))
                supported.insert(*entry.feature);
        }
        QCOMPARE(supported, (QSet<Feature> {Feature::AddCategory, Feature::AddRename, Feature::AddSeedMode}));
        QVERIFY(!APIProfile::fromVersions(application, u"2.0.0"_s));
        QVERIFY(!APIProfile::fromVersions(u"v4.1.0"_s, api));
    }

    void legacyPreferencesRemainReadOnly()
    {
        Mock mock;
        mock.application = "v4.0.4";
        mock.api = "17";
        QVERIFY(mock.listen(QHostAddress::LocalHost));
        Connection connection;
        connection.connectToServer(mock.options());
        QTRY_COMPARE(connection.state(), Connection::State::Connected);
        QVERIFY(connection.profile()->endpoint(Operation::Preferences));
        QVERIFY(connection.profile()->endpoint(Operation::SetPreferences));
        QSignalSpy failures(&connection, &Connection::commandFailed);
        const quint64 id = connection.submit(Operation::SetPreferences, {{u"json"_s, uR"({"dl_limit":4096})"_s}});
        QCOMPARE(failures.size(), 1);
        QCOMPARE(failures.first().at(0).toULongLong(), id);
        QVERIFY(failures.first().at(2).toString().contains(u"cannot safely apply partial settings updates"));
        QCOMPARE(mock.writes, 0);
    }

    void catalogEndpointBoundaries()
    {
        const auto check = [](const QString &application, const QString &api, const Operation operation,
            const QString &expectedPath = {})
        {
            const auto profile = APIProfile::fromVersions(application, api);
            QVERIFY(profile);
            const auto path = profile->endpoint(operation);
            QCOMPARE(path.has_value(), !expectedPath.isEmpty());
            QCOMPARE(path.value_or(QString()), expectedPath);
        };
        const QString start4 = u"/api/v2/torrents/resume"_s;
        const QString stop4 = u"/api/v2/torrents/pause"_s;
        check(u"4.1.0"_s, u"2.0.0"_s, Operation::Start, start4);
        check(u"4.6.0"_s, u"2.9.2"_s, Operation::Stop, stop4);
        check(u"5.0.0"_s, u"2.11.2"_s, Operation::Start, u"/api/v2/torrents/start"_s);
        check(u"5.0.0"_s, u"2.11.2"_s, Operation::Stop, u"/api/v2/torrents/stop"_s);
        check(u"4.1.3"_s, u"2.1.0"_s, Operation::Categories);
        check(u"4.1.4"_s, u"2.0.9"_s, Operation::Categories);
        check(u"4.1.4"_s, u"2.1.0"_s, Operation::Categories, u"/api/v2/torrents/categories"_s);
        check(u"4.1.7"_s, u"2.2.0"_s, Operation::RSSRefreshItem);
        check(u"4.1.8"_s, u"2.2.0"_s, Operation::RSSRefreshItem, u"/api/v2/rss/refreshItem"_s);
        check(u"4.3.2"_s, u"2.7.0"_s, Operation::RenameFolder);
        check(u"4.3.3"_s, u"2.7.0"_s, Operation::RenameFolder, u"/api/v2/torrents/renameFolder"_s);
        check(u"4.3.3"_s, u"2.7.1"_s, Operation::RenameFolder);
        check(u"4.3.4"_s, u"2.8.0"_s, Operation::RenameFolder, u"/api/v2/torrents/renameFolder"_s);
        check(u"4.4.5"_s, u"2.8.11"_s, Operation::ExportTorrent);
        check(u"4.5.0"_s, u"2.8.10"_s, Operation::ExportTorrent);
        check(u"4.5.0"_s, u"2.8.11"_s, Operation::ExportTorrent, u"/api/v2/torrents/export"_s);
        for (const auto operation : {Operation::DirectoryContent, Operation::CreatorAddTask,
                Operation::CreatorStatus, Operation::CreatorTorrentFile, Operation::CreatorDeleteTask})
        {
            check(u"4.6.9"_s, u"2.11.2"_s, operation);
            check(u"5.0.0"_s, u"2.11.1"_s, operation);
        }
        check(u"5.0.0"_s, u"2.11.2"_s, Operation::DirectoryContent, u"/api/v2/app/getDirectoryContent"_s);
        for (const auto operation : {Operation::PauseSession, Operation::ResumeSession, Operation::SetCategoryShareLimits})
        {
            check(u"5.2.0"_s, u"2.16.2"_s, operation);
            check(u"5.3.0"_s, u"2.16.1"_s, operation);
        }
        check(u"5.3.0"_s, u"2.16.2"_s, Operation::PauseSession, u"/api/v2/transfer/pauseSession"_s);
        check(u"5.3.0"_s, u"2.16.2"_s, Operation::ResumeSession, u"/api/v2/transfer/resumeSession"_s);
        check(u"5.3.0"_s, u"2.16.2"_s, Operation::SetCategoryShareLimits, u"/api/v2/torrents/editCategory"_s);
        check(u"4.1.3"_s, u"2.1.1"_s, Operation::SearchStart);
        check(u"4.1.4"_s, u"2.1.0"_s, Operation::SearchStart);
        check(u"4.1.4"_s, u"2.1.1"_s, Operation::SearchStart, u"/api/v2/search/start"_s);
        check(u"5.3.0"_s, u"2.15.9"_s, Operation::SearchDownloadTorrent);
        check(u"5.3.0"_s, u"2.16.0"_s, Operation::SearchDownloadTorrent, u"/api/v2/search/downloadTorrent"_s);
        for (const auto operation : {Operation::FetchMetadata, Operation::ParseMetadata, Operation::TorrentSaveMetadata})
            check(u"5.3.0"_s, u"2.11.8"_s, operation);
        check(u"5.3.0"_s, u"2.11.9"_s, Operation::FetchMetadata, u"/api/v2/torrents/fetchMetadata"_s);
        check(u"5.3.0"_s, u"2.11.9"_s, Operation::ParseMetadata, u"/api/v2/torrents/parseMetadata"_s);
        check(u"5.3.0"_s, u"2.11.9"_s, Operation::TorrentSaveMetadata, u"/api/v2/torrents/saveMetadata"_s);
    }

    void catalogParameterBoundaries()
    {
        const auto check = [](const QString &application, const QString &api, const Feature feature, const bool expected)
        {
            const auto profile = APIProfile::fromVersions(application, api);
            QVERIFY(profile);
            QCOMPARE(profile->supports(feature), expected);
        };
        check(u"4.1.5"_s, u"2.2.0"_s, Feature::Tags, false);
        check(u"4.2.0"_s, u"2.3.0"_s, Feature::Tags, true);
        check(u"4.3.1"_s, u"2.6.1"_s, Feature::AddTorrentTags, false);
        check(u"4.3.2"_s, u"2.6.2"_s, Feature::AddTorrentTags, true);
        check(u"4.1.0"_s, u"2.0.0"_s, Feature::CategorySavePath, false);
        check(u"4.1.3"_s, u"2.1.0"_s, Feature::CategorySavePath, true);
        check(u"4.1.3"_s, u"2.1.0"_s, Feature::ReliableHTTPAddAcceptance, false);
        check(u"4.1.4"_s, u"2.1.0"_s, Feature::ReliableHTTPAddAcceptance, true);
        check(u"5.0.3"_s, u"2.11.2"_s, Feature::TrackerRemoveEncodedURLs, false);
        check(u"5.0.4"_s, u"2.11.2"_s, Feature::TrackerRemoveEncodedURLs, true);
        check(u"5.3.0"_s, u"2.16.1"_s, Feature::ExplicitTorrentDownloadPath, false);
        check(u"5.3.0"_s, u"2.16.2"_s, Feature::ExplicitTorrentDownloadPath, true);
    }

    void catalogVersionVariants()
    {
        const auto v4 = APIProfile::fromVersions(u"v4.6.0"_s, u"2.9.2"_s);
        const auto v530 = APIProfile::fromVersions(u"v5.3.0"_s, u"2.16.2"_s);
        const auto v531 = APIProfile::fromVersions(u"v5.3.1"_s, u"2.16.2"_s);
        const auto api217 = APIProfile::fromVersions(u"v5.3.1"_s, u"2.17.0"_s);
        QVERIFY(v4 && v530 && v531 && api217);
        QCOMPARE(v4->stoppedParameter(), u"paused"_s);
        QCOMPARE(v530->stoppedParameter(), u"stopped"_s);
        const auto endpoints = Remote::apiEndpointCatalog();
        for (const auto &entry : endpoints)
        {
            const auto path = v530->endpoint(entry.operation).value_or(QString());
            QCOMPARE(v531->endpoint(entry.operation).value_or(QString()), path);
            QCOMPARE(api217->endpoint(entry.operation).value_or(QString()), path);
        }
        const auto parameters = Remote::apiParameterCatalog();
        bool metadataEncoding = false;
        bool selectedTrackers = false;
        bool bearer = false;
        bool no217Specific = false;
        for (const auto &entry : parameters)
        {
            if (entry.feature)
            {
                QCOMPARE(v530->supports(*entry.feature), v531->supports(*entry.feature));
                QCOMPARE(v531->supports(*entry.feature), api217->supports(*entry.feature));
            }
            metadataEncoding |= entry.requirement.contains(u"5.3.1") && entry.description.contains(u"5.3.0")
                && entry.description.contains(u"2.11.9");
            selectedTrackers |= !entry.feature && (entry.operation == Operation::Reannounce)
                && entry.requirement.contains(u"2.16.2") && entry.description.contains(u"urls");
            bearer |= entry.description.contains(u"Authorization: Bearer") && entry.description.contains(u"2.16.2");
            no217Specific |= entry.description.contains(u"no operation or parameter specific to 2.17");
        }
        QVERIFY(metadataEncoding && selectedTrackers && bearer && no217Specific);
    }

    void legacyVersionAndFeatureBoundaries()
    {
        const auto rejected31 = Remote::APIProfile::fromVersions(u"3.1.9"_s, u"1"_s);
        QVERIFY(!rejected31);
        const auto rejectedOld = Remote::APIProfile::fromVersions(u"3.2.0"_s, u"1"_s);
        QVERIFY(!rejectedOld);
        const auto api2 = Remote::APIProfile::fromVersions(u"3.2.0"_s, u"2"_s);
        const auto api6 = Remote::APIProfile::fromVersions(u"3.3.0"_s, u"6"_s);
        const auto api7 = Remote::APIProfile::fromVersions(u"3.3.1"_s, u"7"_s);
        const auto api13 = Remote::APIProfile::fromVersions(u"3.3.12"_s, u"13"_s);
        const auto api14 = Remote::APIProfile::fromVersions(u"3.3.13"_s, u"14"_s);
        const auto api15 = Remote::APIProfile::fromVersions(u"3.3.16"_s, u"15"_s);
        QVERIFY(api2 && api6 && api7 && api13 && api14 && api15);
        QVERIFY(!api6->supportsLegacy(Remote::LegacyFeature::DownloadMultipart));
        QVERIFY(api7->supportsLegacy(Remote::LegacyFeature::DownloadMultipart));
        QVERIFY(!api13->supportsLegacy(Remote::LegacyFeature::AddSkipChecking));
        QVERIFY(api14->supportsLegacy(Remote::LegacyFeature::AddSkipChecking));
        QVERIFY(!api14->supportsLegacy(Remote::LegacyFeature::AddRootFolder));
        QVERIFY(!api15->supportsLegacy(Remote::LegacyFeature::AddRootFolder));
        QVERIFY(!api2->endpoint(Operation::TorrentPeers));
        QVERIFY(api15->endpoint(Operation::TorrentPeers));
        QVERIFY(!api2->endpoint(Operation::SetCategory));
        QVERIFY(!api2->supports(Remote::Feature::AddCategory));
        QCOMPARE(api6->endpoint(Operation::SetCategory), std::optional<QString>(u"/command/setLabel"_s));
        QVERIFY(api6->supports(Remote::Feature::AddCategory));
        QCOMPARE(api15->endpoint(Operation::SetCategory), std::optional<QString>(u"/command/setCategory"_s));
        QVERIFY(api15->supportsLegacy(Remote::LegacyFeature::RefererRequired));
        QVERIFY(!api13->supportsLegacy(Remote::LegacyFeature::RefererRequired));
        const auto legacy40 = Remote::APIProfile::fromVersions(u"4.0.0"_s, u"16"_s);
        QVERIFY(legacy40);
        QVERIFY(legacy40->endpoint(Operation::AddTorrentFiles));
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
        QVERIFY(table);
        const auto status = [](const bool available) { return available ? u"Available"_s : u"Unavailable"_s; };
        const auto verifyState = [](const QTreeWidgetItem *item, const QString &expected)
        {
            QVERIFY(item);
            QCOMPARE(item->text(1), expected);
        };
        verifyState(findOperation(table, Operation::FetchMetadata), status(metadata));
        verifyState(findOperation(table, Operation::TorrentDownloadFile), status(downloads));
        verifyState(findOperation(table, Operation::RenameFolder), status(renameFolder));
        verifyState(findFeature(table, Feature::TrackerTiers), status(tiers));
        verifyState(findOperation(table, Operation::Start), u"Available"_s);
        if (api == "2.16.2")
        {
            int available = 0;
            for (int row = 0; row < table->topLevelItemCount(); ++row)
                available += table->topLevelItem(row)->text(1) == u"Available";
            QCOMPARE(available, 108);
        }
        for (const auto operation : {Operation::MainData, Operation::TorrentProperties, Operation::TorrentPeers,
            Operation::TorrentFiles, Operation::TorrentPieceStates, Operation::RenameTorrent, Operation::SetLocation,
            Operation::AutomaticManagement, Operation::SequentialDownload, Operation::FirstLastPiecePriority,
            Operation::SuperSeeding, Operation::ToggleSpeedLimits, Operation::TorrentDownloadLimit,
            Operation::TorrentUploadLimit, Operation::SetCategory, Operation::AddTrackers, Operation::TorrentTrackers})
            verifyState(findOperation(table, operation), u"Available"_s);
        if (api == "17")
        {
            for (const auto operation : {Operation::ServerCookies, Operation::SendTestEmail,
                Operation::NetworkInterfaceList, Operation::RSSImportRules, Operation::RSSCloneRule,
                Operation::TorrentPieceAvailability, Operation::ShutdownServer})
                verifyState(findOperation(table, operation), u"Unavailable"_s);
            for (const auto feature : {Feature::ExplicitAddSavePath, Feature::StructuredAddResult,
                Feature::ReliableHTTPAddAcceptance, Feature::MultipleFilePriorities, Feature::FileIndexes,
                Feature::TrackerRemoveEncodedURLs, Feature::PartialCategoryEditing, Feature::SparsePreferences,
                Feature::InactiveSeedingLimit, Feature::TorrentShareLimitAction, Feature::SharingLimitMode,
                Feature::PreAddContentRename, Feature::AddContentLayout, Feature::AddQueueTop, Feature::AddStopCondition, Feature::AddForced})
                verifyState(findFeature(table, feature), u"Unavailable"_s);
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
        featureRow("add-rename-initial", "v4.1.0", "2.0.0", Feature::AddRename, true);
        featureRow("stop-condition-before", "v4.4.5", "2.8.17", Feature::AddStopCondition, false);
        featureRow("stop-condition-at", "v4.5.0", "2.8.18", Feature::AddStopCondition, true);
        featureRow("forced-before", "v5.0.5", "2.11.2", Feature::AddForced, false);
        featureRow("forced-at", "v5.1.0", "2.11.4", Feature::AddForced, true);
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
