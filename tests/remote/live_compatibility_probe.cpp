// SPDX-License-Identifier: GPL-3.0-or-later

// Standalone live compatibility probe. This is deliberately not a CTest test:
// it requires an already running, isolated qBittorrent server.
//
// Contract:
//   live_compatibility_probe --url http://127.0.0.1:PORT \
//       --torrent ABSOLUTE_SANITIZED_TORRENT --output ABSOLUTE_JSON
//   QBITRA_COMPAT_USERNAME / QBITRA_COMPAT_PASSWORD supply credentials.
//   QBITRA_COMPAT_ROOT optionally names the dedicated, initially empty content
//   directory so preallocation can be observed without deleting any path.
//
// The probe only uses the real Remote::Connection transport. It never invokes
// downloaded code, never deletes files through the filesystem, and never
// replays an add or a command whose outcome is uncertain. Cleanup is limited
// to task IDs created by this process.

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QNetworkProxy>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVector>

#include "remote/addtorrentresult.h"
#include "remote/apiprofile.h"
#include "remote/connection.h"
#include "remote/syncstore.h"

using namespace Qt::Literals::StringLiterals;
using Remote::AddTorrentOptions;
using Remote::AddTorrentResult;
using Remote::APIFamily;
using Remote::APIProfile;
using Remote::Connection;
using Remote::Operation;

namespace
{
    constexpr int kCommandTimeoutMs = 15000;
    constexpr int kSyncTimeoutMs = 20000;
    constexpr int kConnectTimeoutMs = 30000;

    QString shortened(QString message)
    {
        message.replace(u'\r', u' ');
        message.replace(u'\n', u' ');
        message = message.trimmed();
        if (message.size() > 300)
            message = message.left(297) + u"..."_s;
        return message;
    }

    QString statusText(const bool failed, const bool blocked)
    {
        if (failed)
            return u"failed"_s;
        if (blocked)
            return u"blocked"_s;
        return u"passed"_s;
    }

    struct Step
    {
        QString name;
        QString status;
        QString detail;
    };

    struct CommandOutcome
    {
        bool finished = false;
        bool failed = false;
        QString message;
    };

    struct AddOutcome
    {
        bool finished = false;
        bool failed = false;
        AddTorrentResult result;
        QString message;
    };

    struct DetailsOutcome
    {
        bool finished = false;
        bool failed = false;
        QJsonValue value;
        QString message;
    };

    struct PreferencesOutcome
    {
        bool received = false;
        bool failed = false;
        QJsonObject value;
        QString message;
    };

    struct RootScan
    {
        int files = 0;
        int nonzeroFiles = 0;
        qint64 maxSize = 0;
    };
}

class CompatibilityProbe final : public QObject
{
public:
    CompatibilityProbe(QUrl url, QString torrentPath, QString outputPath)
        : m_url {std::move(url)}
        , m_torrentPath {std::move(torrentPath)}
        , m_outputPath {std::move(outputPath)}
    {
        connect(&m_connection, &Connection::errorOccurred, this,
            [this](const Connection::Failure failure, const QString &message)
        {
            m_hasFailure = true;
            m_lastFailure = failure;
            m_lastError = message;
        });
        connect(&m_connection, &Connection::synchronized, this, [this] { ++m_syncCount; });
        connect(&m_connection, &Connection::commandFinished, this, [this](const quint64 requestID)
        {
            m_commands[requestID].finished = true;
        });
        connect(&m_connection, &Connection::commandFailed, this,
            [this](const quint64 requestID, const Connection::Failure, const QString &message)
        {
            CommandOutcome &outcome = m_commands[requestID];
            outcome.failed = true;
            outcome.message = message;
        });
        connect(&m_connection, &Connection::torrentAddFinished, this,
            [this](const quint64 requestID, const AddTorrentResult &result)
        {
            AddOutcome &outcome = m_adds[requestID];
            outcome.finished = true;
            outcome.result = result;
        });
        connect(&m_connection, &Connection::torrentAddFailed, this,
            [this](const quint64 requestID, const Connection::Failure, const QString &message)
        {
            AddOutcome &outcome = m_adds[requestID];
            outcome.failed = true;
            outcome.message = message;
        });
        connect(&m_connection, &Connection::preferencesReceived, this,
            [this](const quint64 requestID, const QJsonObject &preferences)
        {
            PreferencesOutcome &outcome = m_preferences[requestID];
            outcome.received = true;
            outcome.value = preferences;
        });
        connect(&m_connection, &Connection::preferencesFailed, this,
            [this](const quint64 requestID, const QString &message)
        {
            PreferencesOutcome &outcome = m_preferences[requestID];
            outcome.failed = true;
            outcome.message = message;
        });
        connect(&m_connection, &Connection::torrentDetailsReceived, this,
            [this](const quint64 requestID, const QJsonValue &value)
        {
            DetailsOutcome &outcome = m_details[requestID];
            outcome.finished = true;
            outcome.value = value;
        });
        connect(&m_connection, &Connection::torrentDetailsFailed, this,
            [this](const quint64 requestID, const Connection::Failure, const QString &message)
        {
            DetailsOutcome &outcome = m_details[requestID];
            outcome.failed = true;
            outcome.message = message;
        });
    }

    int execute()
    {
        run();

        QString outputError;
        if (!writeOutput(&outputError))
        {
            QTextStream(stderr) << "error: " << outputError << Qt::endl;
            return 3;
        }

        QTextStream(stdout) << "status=" << overallStatus()
            << " output=" << QFileInfo(m_outputPath).absoluteFilePath() << Qt::endl;
        if (overallStatus() == u"passed"_s)
            return 0;
        return (overallStatus() == u"blocked"_s) ? 2 : 1;
    }

private:
    void run()
    {
        // Equivalent to a finally block: cleanup runs on every exit path.
        [[maybe_unused]] auto cleanupGuard = qScopeGuard([this] { cleanup(); });

        if (!checkFixture())
            return;

        Remote::ConnectionOptions options;
        options.baseUrl = m_url;
        options.profileName = u"Live compatibility probe"_s;
        options.username = qEnvironmentVariable("QBITRA_COMPAT_USERNAME");
        options.password = qEnvironmentVariable("QBITRA_COMPAT_PASSWORD");
        options.requestTimeoutMs = 10000;
        options.pollIntervalMs = 500;
        options.autoReconnect = false;
        options.maxReconnectAttempts = 0;

        m_connection.connectToServer(options);
        const bool reachedTerminalState = waitFor([this]
        {
            const Connection::State state = m_connection.state();
            return (state == Connection::State::Connected) || (state == Connection::State::Failed)
                || (state == Connection::State::AuthenticationRequired);
        }, kConnectTimeoutMs);

        if (!reachedTerminalState || (m_connection.state() != Connection::State::Connected))
        {
            const bool unsupported = m_hasFailure && (m_lastFailure == Connection::Failure::Unsupported);
            const bool authentication = (m_connection.state() == Connection::State::AuthenticationRequired)
                || (m_hasFailure && ((m_lastFailure == Connection::Failure::Authentication)
                    || (m_lastFailure == Connection::Failure::InvalidCredentials)
                    || (m_lastFailure == Connection::Failure::SessionExpired)));
            QString detail;
            if (authentication)
                detail = u"authentication failed; check QBITRA_COMPAT_USERNAME/QBITRA_COMPAT_PASSWORD without printing their values"_s;
            else if (!reachedTerminalState)
                detail = u"connection handshake did not finish within %1 ms"_s.arg(kConnectTimeoutMs);
            else
                detail = m_hasFailure ? shortened(m_lastError) : u"connection failed before a version was read"_s;
            (unsupported ? fail("connect", detail) : block("connect", detail));
            return;
        }

        if ((m_syncCount == 0) && !waitFor([this] { return m_syncCount > 0; }, 10000))
        {
            fail("connect", u"connected but no initial synchronization was received"_s);
            return;
        }

        const std::optional<APIProfile> &profile = m_connection.profile();
        if (!profile)
        {
            fail("connect", u"connected server did not yield a supported WebAPI profile"_s);
            return;
        }

        pass("connect", u"server_version=%1 api_version=%2 family=%3"_s
            .arg(m_connection.applicationVersion())
            .arg(m_connection.apiVersion())
            .arg(profile->family() == APIFamily::V2 ? u"v2"_s : u"legacy"_s));

        if (!m_connection.store()->torrents().isEmpty())
        {
            block("empty_server", u"server already contains %1 task(s); refusing to modify preexisting tasks"_s
                .arg(m_connection.store()->torrents().size()));
            return;
        }
        pass("empty_server", u"no preexisting tasks at connection"_s);

        if (!checkCapabilities(*profile))
            return;
        if (!checkPreferences(*profile))
            return;
        if (!checkContentRoot())
            return;

        QString torrentID;
        QString addError;
        if (!addStoppedOnce(&torrentID, &addError))
        {
            fail("add_initial", addError);
            return;
        }
        pass("add_initial", m_supportsStopped
            ? u"local file submitted with stopped=true; new task synchronized"_s
            : u"local file submitted with the profile add_paused default; new task synchronized"_s);

        QJsonObject properties;
        QString readError;
        if (!readProperties(torrentID, &properties, &readError))
        {
            fail("properties", readError);
            return;
        }
        pass("properties", u"total_size=%1 piece_size=%2 pieces_num=%3"_s
            .arg(properties.value(u"total_size"_s).toInteger(-1))
            .arg(properties.value(u"piece_size"_s).toInteger(-1))
            .arg(properties.value(u"pieces_num"_s).toInteger(-1)));

        QJsonArray files;
        if (!readFiles(torrentID, &files, &readError))
        {
            fail("files", readError);
            return;
        }
        if (files.isEmpty())
        {
            fail("files", u"server returned no files for the added metadata"_s);
            return;
        }
        pass("files", u"files=%1"_s.arg(files.size()));

        if (!zeroFilePriorities(torrentID, files, &readError))
        {
            fail("file_priorities", readError);
            return;
        }
        pass("file_priorities", u"set priority 0 for every file and read it back"_s);

        if (!verifyNoPreallocation("preallocation_after_add", false))
            return;
        if (!verifyNoDownloadedBytes("downloaded_bytes_initial", torrentID))
            return;

        if (!startStop(torrentID, &readError))
        {
            fail("start_stop", readError);
            return;
        }
        pass("start_stop", u"Start and Stop completed; synchronized stopped state observed"_s);
        if (!verifyNoPreallocation("preallocation_running", false))
            return;
        if (!verifyNoDownloadedBytes("downloaded_bytes_running", torrentID))
            return;

        if (!recheckStop(torrentID, &readError))
        {
            fail("recheck_stop", readError);
            return;
        }
        pass("recheck_stop", u"Recheck completed and the task was stopped again"_s);
        if (!verifyNoPreallocation("preallocation_recheck", false))
            return;
        if (!verifyNoDownloadedBytes("downloaded_bytes_recheck", torrentID))
            return;

        if (!deleteKeepFiles(torrentID, &readError))
        {
            fail("delete_keep_files", readError);
            return;
        }
        pass("delete_keep_files", u"task removed with content retained; task list is empty"_s);

        QString readdedID;
        if (!addStoppedOnce(&readdedID, &addError))
        {
            fail("add_again", addError);
            return;
        }
        pass("add_again", u"local file submitted again after delete-keep-files; new task synchronized"_s);

        if (!readProperties(readdedID, &properties, &readError))
        {
            fail("readded_properties", readError);
            return;
        }
        pass("readded_properties", u"total_size=%1 piece_size=%2 pieces_num=%3"_s
            .arg(properties.value(u"total_size"_s).toInteger(-1))
            .arg(properties.value(u"piece_size"_s).toInteger(-1))
            .arg(properties.value(u"pieces_num"_s).toInteger(-1)));

        if (!verifyNoPreallocation("preallocation_after_readd", false))
            return;
        if (!verifyNoDownloadedBytes("downloaded_bytes_readded", readdedID))
            return;

        if (!deleteFiles(readdedID, &readError))
        {
            fail("delete_files", readError);
            return;
        }
        pass("delete_files", u"owned task removed with its content; task list is empty"_s);

        if (!verifyNoPreallocation("content_cleanup", true))
            return;
        if (!m_connection.store()->torrents().isEmpty())
        {
            fail("server_empty", u"server still reports tasks after the final delete"_s);
            return;
        }
        m_serverEmpty = true;
        pass("server_empty", u"no tasks remain on the isolated server"_s);
    }

    bool checkFixture()
    {
        if (!QFileInfo(m_torrentPath).isAbsolute())
        {
            block("fixture", u"--torrent must be an absolute path"_s);
            return false;
        }
        const QFileInfo info(m_torrentPath);
        if (!info.isFile())
        {
            block("fixture", u"--torrent does not name a regular file"_s);
            return false;
        }
        if (info.size() <= 0)
        {
            block("fixture", u"--torrent is empty"_s);
            return false;
        }
        QFile file(m_torrentPath);
        if (!file.open(QIODevice::ReadOnly))
        {
            block("fixture", u"--torrent is not readable"_s);
            return false;
        }
        file.close();
        pass("fixture", u"absolute sanitized metadata accepted externally; bytes=%1"_s.arg(info.size()));
        return true;
    }

    bool checkCapabilities(const APIProfile &profile)
    {
        const QList<std::pair<Operation, QString>> required {
            {Operation::Preferences, u"preferences"_s},
            {Operation::TorrentProperties, u"torrent properties"_s},
            {Operation::TorrentFiles, u"torrent files"_s},
            {Operation::FilePriority, u"file priority"_s},
            {Operation::Start, u"start"_s},
            {Operation::Stop, u"stop"_s},
            {Operation::Recheck, u"recheck"_s},
            {Operation::Delete, u"delete keep files"_s},
            {Operation::DeleteFiles, u"delete files"_s},
            {Operation::AddTorrentFiles, u"add local file"_s}
        };
        QStringList missing;
        for (const auto &entry : required)
        {
            if (!profile.endpoint(entry.first))
                missing.append(entry.second);
        }
        if (!missing.isEmpty())
        {
            fail("capabilities", u"server profile lacks required operation endpoints: %1"_s
                .arg(missing.join(u", "_s)));
            return false;
        }
        pass("capabilities", u"required add, property, file-priority, stop, recheck and delete endpoints are available"_s);
        return true;
    }

    bool checkPreferences(const APIProfile &profile)
    {
        const quint64 requestID = m_connection.readPreferences();
        if (!waitFor([&]
        {
            const auto it = m_preferences.constFind(requestID);
            return (it != m_preferences.cend()) && (it->received || it->failed);
        }, kCommandTimeoutMs))
        {
            block("preferences", u"readPreferences did not finish within %1 ms"_s.arg(kCommandTimeoutMs));
            return false;
        }
        const PreferencesOutcome outcome = m_preferences.value(requestID);
        if (outcome.failed)
        {
            block("preferences", u"readPreferences failed: %1"_s.arg(shortened(outcome.message)));
            return false;
        }

        const QJsonObject preferences = outcome.value;
        QStringList discovery;
        bool discoveryEnabled = false;
        for (const QString &key : {u"dht"_s, u"pex"_s, u"lsd"_s})
        {
            const QJsonValue value = preferences.value(key);
            if (!value.isBool())
            {
                block("preferences", u"cannot verify %1; the preference is missing or not a boolean"_s.arg(key));
                return false;
            }
            discovery.append(u"%1=%2"_s.arg(key).arg(value.toBool() ? u"true"_s : u"false"_s));
            discoveryEnabled = discoveryEnabled || value.toBool();
        }
        if (discoveryEnabled)
        {
            block("preferences", u"discovery must be disabled by the harness: %1"_s.arg(discovery.join(u' ')));
            return false;
        }

        // The legacy paused/skip_checking add fields begin with 3.3.13 /
        // WebAPI 14. API 13 servers (3.3.12) silently ignore them, so the probe
        // uses the server default instead of trusting a stale profile gate.
        const bool legacyAddPaused = (profile.family() == APIFamily::Legacy)
            && (profile.apiVersion().majorVersion() >= 14);
        m_supportsStopped = (profile.family() == APIFamily::V2) || legacyAddPaused;
        if (!m_supportsStopped)
        {
            // Pre-API-14 legacy add has no paused field. The harness must have
            // set the server's add-paused default, otherwise the probe cannot
            // guarantee that the task starts stopped.
            QStringList pausedKeys;
            for (const QString &key : {u"add_stopped_enabled"_s, u"add_paused_enabled"_s, u"start_paused"_s})
            {
                const QJsonValue value = preferences.value(key);
                if (value.isBool())
                    pausedKeys.append(u"%1=%2"_s.arg(key).arg(value.toBool() ? u"true"_s : u"false"_s));
            }
            bool defaultPaused = false;
            for (const QString &key : {u"add_stopped_enabled"_s, u"add_paused_enabled"_s, u"start_paused"_s})
            {
                const QJsonValue value = preferences.value(key);
                defaultPaused = defaultPaused || (value.isBool() && value.toBool());
            }
            if (!defaultPaused)
            {
                block("preferences", u"legacy API has no add-paused field and no known true add_paused default (%1)"_s
                    .arg(pausedKeys.isEmpty() ? u"keys missing"_s : pausedKeys.join(u' ')));
                return false;
            }
            m_addPausedDefault = pausedKeys.join(u' ');
        }

        QString detail = u"%1; add_stopped=%2%3"_s
            .arg(discovery.join(u' '))
            .arg(m_supportsStopped ? u"supported"_s : u"profile default"_s)
            .arg(m_addPausedDefault.isEmpty() ? QString() : u" (%1)"_s.arg(m_addPausedDefault));
        const QJsonValue preallocate = preferences.value(u"preallocate_all"_s);
        if (preallocate.isBool())
            detail += u"; preallocate_all=%1"_s.arg(preallocate.toBool() ? u"true"_s : u"false"_s);
        pass("preferences", detail);
        return true;
    }

    bool checkContentRoot()
    {
        const QString configured = qEnvironmentVariable("QBITRA_COMPAT_ROOT").trimmed();
        if (configured.isEmpty())
        {
            skip("content_root", u"QBITRA_COMPAT_ROOT is not set; preallocation checks are skipped"_s);
            return true;
        }
        if (!QDir::isAbsolutePath(configured))
        {
            block("content_root", u"QBITRA_COMPAT_ROOT must be an absolute directory"_s);
            return false;
        }
        const QFileInfo info(configured);
        if (!info.isDir() || !info.isReadable())
        {
            block("content_root", u"QBITRA_COMPAT_ROOT does not name a readable directory"_s);
            return false;
        }
        m_rootPath = QDir(configured).absolutePath();
        m_rootConfigured = true;
        const RootScan scan = scanRoot();
        if (scan.files != 0)
        {
            block("content_root", u"QBITRA_COMPAT_ROOT is not empty (%1 regular file(s)); refusing to modify it"_s
                .arg(scan.files));
            return false;
        }
        pass("content_root", u"dedicated content directory is empty"_s);
        return true;
    }

    bool addStoppedOnce(QString *torrentID, QString *error)
    {
        const QSet<QString> before = currentTorrentIDs();

        AddTorrentOptions options;
        if (m_supportsStopped)
            options.stopped = true;

        const quint64 requestID = m_connection.addTorrents(QStringList {},
            QStringList {m_torrentPath}, QString {}, options);
        const bool completed = waitFor([&]
        {
            const auto it = m_adds.constFind(requestID);
            return (it != m_adds.cend()) && (it->finished || it->failed);
        }, kSyncTimeoutMs);

        if (!completed)
        {
            // The add outcome is uncertain. Never resubmit it. Wait once for
            // any observable new task so cleanup can own it if it appears.
            syncUntil([&] { return !newIDsSince(before).isEmpty(); }, kSyncTimeoutMs);
            const QStringList discovered = newIDsSince(before);
            adoptOwned(discovered);
            *error = u"add did not finish within %1 ms; it was not retried (observed %2 new task(s))"_s
                .arg(kSyncTimeoutMs).arg(discovered.size());
            return false;
        }

        const AddOutcome outcome = m_adds.value(requestID);
        QStringList reportedIDs;
        if (outcome.finished)
            reportedIDs = outcome.result.addedTorrentIDs;

        if (!reportedIDs.isEmpty())
        {
            bool reportedNew = true;
            for (const QString &id : std::as_const(reportedIDs))
                reportedNew = reportedNew && !before.contains(id);
            if (!reportedNew)
            {
                adoptOwned(newIDsSince(before));
                *error = u"server reported an ID that predates this add; ownership is unsafe"_s;
                return false;
            }
            // A reported ID is explicitly owned even if synchronization is slow.
            adoptOwned(reportedIDs);
            const bool visible = syncUntil([&]
            {
                for (const QString &id : reportedIDs)
                {
                    if (!torrentIDs().contains(id))
                        return false;
                }
                return true;
            }, kSyncTimeoutMs);
            if (!visible)
            {
                adoptOwned(newIDsSince(before));
                *error = u"add reported a new ID that never appeared in synchronization"_s;
                return false;
            }
        }
        else if (!outcome.failed)
        {
            syncUntil([&] { return !newIDsSince(before).isEmpty(); }, kSyncTimeoutMs);
        }
        else
        {
            syncUntil([&] { return !newIDsSince(before).isEmpty(); }, 5000);
        }

        // Structured results explicitly name our task. Legacy results have no
        // IDs, so in the isolated server any new ID must belong to this add.
        const QStringList owned = reportedIDs.isEmpty() ? newIDsSince(before) : reportedIDs;
        adoptOwned(owned);

        if (outcome.failed)
        {
            *error = shortened(outcome.message);
            return false;
        }
        if (outcome.finished && (outcome.result.disposition == AddTorrentResult::Disposition::Unconfirmed))
        {
            *error = u"server returned an unconfirmed add result; it was not retried"_s;
            return false;
        }
        if (owned.isEmpty())
        {
            *error = u"add was accepted but no new task ID became observable"_s;
            return false;
        }
        if (owned.size() != 1)
        {
            *error = u"expected exactly one new task, observed %1; no command was replayed"_s.arg(owned.size());
            return false;
        }

        *torrentID = owned.first();
        const int syncBefore = m_syncCount;
        m_connection.refresh();
        if (!waitFor([&] { return m_syncCount > syncBefore; }, kSyncTimeoutMs))
        {
            *error = u"new task ID was adopted but synchronization did not confirm it"_s;
            return false;
        }
        return true;
    }

    bool readProperties(const QString &torrentID, QJsonObject *properties, QString *error)
    {
        return readDetailsObject(Operation::TorrentProperties, torrentID, properties, error);
    }

    bool readDetailsObject(const Operation operation, const QString &torrentID,
                           QJsonObject *object, QString *error)
    {
        const std::optional<APIProfile> &profile = m_connection.profile();
        if (!profile || !profile->endpoint(operation))
        {
            *error = u"current profile does not expose the requested details endpoint"_s;
            return false;
        }
        const quint64 requestID = m_connection.readTorrentDetails(operation, torrentID);
        if (!waitFor([&]
        {
            const auto it = m_details.constFind(requestID);
            return (it != m_details.cend()) && (it->finished || it->failed);
        }, kCommandTimeoutMs))
        {
            *error = u"torrent details request timed out"_s;
            return false;
        }
        const DetailsOutcome outcome = m_details.value(requestID);
        if (outcome.failed || !outcome.value.isObject())
        {
            *error = outcome.failed ? shortened(outcome.message)
                : u"server returned a non-object properties response"_s;
            return false;
        }
        *object = outcome.value.toObject();
        return true;
    }

    bool readFiles(const QString &torrentID, QJsonArray *files, QString *error)
    {
        const std::optional<APIProfile> &profile = m_connection.profile();
        if (!profile || !profile->endpoint(Operation::TorrentFiles))
        {
            *error = u"current profile does not expose the torrent files endpoint"_s;
            return false;
        }
        const quint64 requestID = m_connection.readTorrentDetails(Operation::TorrentFiles, torrentID);
        if (!waitFor([&]
        {
            const auto it = m_details.constFind(requestID);
            return (it != m_details.cend()) && (it->finished || it->failed);
        }, kCommandTimeoutMs))
        {
            *error = u"torrent files request timed out"_s;
            return false;
        }
        const DetailsOutcome outcome = m_details.value(requestID);
        if (outcome.failed || !outcome.value.isArray())
        {
            *error = outcome.failed ? shortened(outcome.message)
                : u"server returned a non-array files response"_s;
            return false;
        }
        *files = outcome.value.toArray();
        return true;
    }

    bool zeroFilePriorities(const QString &torrentID, const QJsonArray &files, QString *error)
    {
        QVector<int> indexes;
        QSet<int> seenIndexes;
        for (qsizetype position = 0; position < files.size(); ++position)
        {
            const QJsonObject file = files.at(position).toObject();
            const QJsonValue indexValue = file.value(u"index"_s);
            const int index = indexValue.isDouble() ? indexValue.toInt(static_cast<int>(position))
                : static_cast<int>(position);
            if (index < 0)
            {
                *error = u"server returned a negative file index"_s;
                return false;
            }
            if (!seenIndexes.contains(index))
            {
                seenIndexes.insert(index);
                indexes.append(index);
            }
        }
        if (indexes.isEmpty())
        {
            *error = u"no file indexes were available to update"_s;
            return false;
        }

        for (const int index : std::as_const(indexes))
        {
            const quint64 requestID = m_connection.submit(Operation::FilePriority,
                {{u"hash"_s, torrentID}, {u"id"_s, QString::number(index)}, {u"priority"_s, u"0"_s}});
            if (!awaitCommand(requestID, error, u"set file priority 0 for index %1"_s.arg(index)))
                return false;
        }

        QJsonArray readback;
        if (!readFiles(torrentID, &readback, error))
            return false;
        for (const QJsonValue &value : readback)
        {
            const QJsonObject file = value.toObject();
            const QJsonValue priority = file.value(u"priority"_s);
            if (!priority.isDouble() || (priority.toInt(-1) != 0))
            {
                *error = u"file priority readback was not zero for every file"_s;
                return false;
            }
        }
        return true;
    }

    bool startStop(const QString &torrentID, QString *error)
    {
        quint64 requestID = m_connection.submit(Operation::Start, {{u"hashes"_s, torrentID}});
        if (!awaitCommand(requestID, error, u"start"_s))
            return false;
        if (!waitForNextSync())
        {
            *error = u"no synchronization was received after Start"_s;
            return false;
        }

        requestID = m_connection.submit(Operation::Stop, {{u"hashes"_s, torrentID}});
        if (!awaitCommand(requestID, error, u"stop"_s))
            return false;
        QString stateDetail;
        if (!syncUntil([&]
        {
            QString detail;
            const bool stopped = torrentIsStopped(torrentID, &detail);
            if (stopped)
                stateDetail = detail;
            return stopped;
        }, kSyncTimeoutMs))
        {
            *error = u"stopped state was not observed after Stop%1"_s
                .arg(stateDetail.isEmpty() ? QString() : u" (%1)"_s.arg(stateDetail));
            return false;
        }
        return true;
    }

    bool recheckStop(const QString &torrentID, QString *error)
    {
        quint64 requestID = m_connection.submit(Operation::Recheck, {{u"hashes"_s, torrentID}});
        if (!awaitCommand(requestID, error, u"recheck"_s))
            return false;
        if (!waitForNextSync())
        {
            *error = u"no synchronization was received after Recheck"_s;
            return false;
        }

        requestID = m_connection.submit(Operation::Stop, {{u"hashes"_s, torrentID}});
        if (!awaitCommand(requestID, error, u"stop after recheck"_s))
            return false;
        QString stateDetail;
        if (!syncUntil([&]
        {
            QString detail;
            const bool stopped = torrentIsStopped(torrentID, &detail);
            if (stopped)
                stateDetail = detail;
            return stopped;
        }, kSyncTimeoutMs))
        {
            *error = u"stopped state was not observed after Recheck/Stop%1"_s
                .arg(stateDetail.isEmpty() ? QString() : u" (%1)"_s.arg(stateDetail));
            return false;
        }
        return true;
    }

    QMap<QString, QString> deleteParameters(const QString &hashes, const bool removeFiles) const
    {
        QMap<QString, QString> parameters {{u"hashes"_s, hashes}};
        const std::optional<APIProfile> &profile = m_connection.profile();
        // Legacy has separate delete/deletePerm routes and already encodes the
        // intent in the endpoint. The v2 route needs the deleteFiles field.
        if (profile && (profile->family() == APIFamily::V2))
            parameters.insert(u"deleteFiles"_s, removeFiles ? u"true"_s : u"false"_s);
        return parameters;
    }

    bool deleteKeepFiles(const QString &torrentID, QString *error)
    {
        const quint64 requestID = m_connection.submit(Operation::Delete,
            deleteParameters(torrentID, false));
        if (!awaitCommand(requestID, error, u"delete keeping files"_s))
            return false;
        if (!syncUntil([&] { return currentTorrentIDs().isEmpty(); }, kSyncTimeoutMs))
        {
            *error = u"task list was not empty after delete-keep-files"_s;
            return false;
        }
        return true;
    }

    bool deleteFiles(const QString &torrentID, QString *error)
    {
        const quint64 requestID = m_connection.submit(Operation::DeleteFiles,
            deleteParameters(torrentID, true));
        if (!awaitCommand(requestID, error, u"delete files"_s))
            return false;
        if (!syncUntil([&] { return currentTorrentIDs().isEmpty(); }, kSyncTimeoutMs))
        {
            *error = u"task list was not empty after deleteFiles"_s;
            return false;
        }
        return true;
    }

    bool verifyNoDownloadedBytes(const QString &stepName, const QString &torrentID)
    {
        QJsonObject properties;
        QString error;
        if (!readProperties(torrentID, &properties, &error))
        {
            fail(stepName, error);
            return false;
        }
        const QJsonObject syncTorrent = torrentObject(torrentID);
        QStringList observed;
        bool found = false;
        bool nonzero = false;
        for (const QString &key : {u"total_downloaded"_s, u"total_downloaded_session"_s, u"dl_info_data"_s})
        {
            const QJsonValue value = properties.value(key);
            if (!value.isDouble())
                continue;
            found = true;
            const qint64 bytes = value.toInteger(-1);
            observed.append(u"%1=%2"_s.arg(key).arg(bytes));
            nonzero = nonzero || (bytes != 0);
        }
        for (const QString &key : {u"downloaded"_s, u"downloaded_session"_s})
        {
            const QJsonValue value = syncTorrent.value(key);
            if (!value.isDouble())
                continue;
            found = true;
            const qint64 bytes = value.toInteger(-1);
            observed.append(u"sync_%1=%2"_s.arg(key).arg(bytes));
            nonzero = nonzero || (bytes != 0);
        }
        if (!found)
        {
            fail(stepName, u"no downloaded-byte counter was present in properties or synchronization data"_s);
            return false;
        }
        if (nonzero)
        {
            fail(stepName, u"downloaded bytes were nonzero: %1"_s.arg(observed.join(u' ')));
            return false;
        }
        pass(stepName, u"all observed downloaded-byte counters are zero: %1"_s.arg(observed.join(u' ')));
        return true;
    }

    bool verifyNoPreallocation(const QString &stepName, const bool requireNoFiles)
    {
        if (!m_rootConfigured)
            return true;
        const RootScan scan = scanRoot();
        if (requireNoFiles)
        {
            if (scan.files != 0)
            {
                fail(stepName, u"content directory still contains %1 regular file(s)"_s.arg(scan.files));
                return false;
            }
            pass(stepName, u"content directory contains no regular files after deleteFiles"_s);
            return true;
        }
        if (scan.nonzeroFiles != 0)
        {
            fail(stepName, u"content preallocation observed: %1 file(s), largest=%2 bytes"_s
                .arg(scan.nonzeroFiles).arg(scan.maxSize));
            return false;
        }
        pass(stepName, u"no nonzero content file was created (regular_files=%1)"_s.arg(scan.files));
        return true;
    }

    RootScan scanRoot() const
    {
        RootScan scan;
        QDirIterator iterator(m_rootPath, QDir::Files | QDir::NoSymLinks | QDir::Hidden,
            QDirIterator::Subdirectories);
        while (iterator.hasNext())
        {
            iterator.next();
            const QFileInfo info = iterator.fileInfo();
            if (!info.isFile())
                continue;
            ++scan.files;
            if (info.size() > 0)
            {
                ++scan.nonzeroFiles;
                scan.maxSize = (std::max)(scan.maxSize, info.size());
            }
        }
        return scan;
    }

    bool waitForNextSync()
    {
        const int before = m_syncCount;
        if (m_connection.state() == Connection::State::Connected)
            m_connection.refresh();
        return waitFor([&] { return m_syncCount > before; }, kSyncTimeoutMs);
    }

    bool syncUntil(const std::function<bool()> &done, const int timeoutMs)
    {
        if (done())
            return true;
        return waitFor(done, timeoutMs, true);
    }

    bool waitFor(const std::function<bool()> &done, const int timeoutMs, const bool refresh = false)
    {
        if (done())
            return true;
        QEventLoop loop;
        QTimer deadline;
        deadline.setSingleShot(true);
        QTimer tick;
        tick.setInterval(refresh ? 300 : 25);
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(&tick, &QTimer::timeout, &loop, [&]
        {
            if (refresh && (m_connection.state() == Connection::State::Connected))
                m_connection.refresh();
            if (done())
                loop.quit();
        });
        deadline.start(timeoutMs);
        tick.start();
        loop.exec();
        tick.stop();
        deadline.stop();
        return done();
    }

    bool awaitCommand(const quint64 requestID, QString *error, const QString &label)
    {
        if (!waitFor([&]
        {
            const auto it = m_commands.constFind(requestID);
            return (it != m_commands.cend()) && (it->finished || it->failed);
        }, kCommandTimeoutMs))
        {
            *error = u"%1 did not finish within %2 ms; it was not retried"_s
                .arg(label).arg(kCommandTimeoutMs);
            return false;
        }
        const CommandOutcome outcome = m_commands.value(requestID);
        if (outcome.failed)
        {
            *error = u"%1 failed: %2"_s.arg(label).arg(shortened(outcome.message));
            return false;
        }
        return true;
    }

    bool torrentIsStopped(const QString &torrentID, QString *detail) const
    {
        const QJsonObject torrent = torrentObject(torrentID);
        if (torrent.isEmpty())
        {
            *detail = u"task missing"_s;
            return false;
        }
        const QString state = torrent.value(u"state"_s).toString();
        if (state.isEmpty())
        {
            *detail = u"state missing"_s;
            return false;
        }
        *detail = u"state=%1"_s.arg(state);
        const QString lower = state.toLower();
        return lower.contains(u"paus"_s) || lower.contains(u"stop"_s);
    }

    QJsonObject torrentObject(const QString &torrentID) const
    {
        return m_connection.store()->torrents().value(torrentID);
    }

    QSet<QString> torrentIDs() const
    {
        QSet<QString> ids;
        const auto &torrents = m_connection.store()->torrents();
        for (auto it = torrents.cbegin(); it != torrents.cend(); ++it)
            ids.insert(it.key());
        return ids;
    }

    QSet<QString> currentTorrentIDs() const
    {
        return torrentIDs();
    }

    QStringList newIDsSince(const QSet<QString> &before) const
    {
        QStringList result;
        for (const QString &id : torrentIDs())
        {
            if (!before.contains(id))
                result.append(id);
        }
        result.sort();
        return result;
    }

    void adoptOwned(const QStringList &ids)
    {
        for (const QString &id : ids)
        {
            if (!id.isEmpty())
                m_ownedIDs.insert(id);
        }
    }

    void cleanup()
    {
        if (m_cleanupDone)
            return;
        m_cleanupDone = true;

        if (m_ownedIDs.isEmpty())
        {
            pass("cleanup", u"no tasks were created by this probe"_s);
            return;
        }
        if (m_serverEmpty)
        {
            pass("cleanup", u"all probe-created tasks were already removed by the probe"_s);
            return;
        }
        if (m_connection.state() != Connection::State::Connected)
        {
            addStep("cleanup", u"failed"_s,
                u"connection is unavailable; %1 owned task(s) could not be removed"_s.arg(m_ownedIDs.size()));
            m_cleanupError = u"connection unavailable"_s;
            return;
        }

        // Reconcile before touching anything, but do not replay any earlier
        // add or command. A delete of an explicitly owned ID is cleanup.
        const int syncBefore = m_syncCount;
        m_connection.refresh();
        waitFor([&] { return m_syncCount > syncBefore; }, 5000);
        QStringList present;
        const QSet<QString> current = currentTorrentIDs();
        for (const QString &id : std::as_const(m_ownedIDs))
        {
            if (current.contains(id))
                present.append(id);
        }
        present.sort();
        if (present.isEmpty())
        {
            m_serverEmpty = currentTorrentIDs().isEmpty();
            pass("cleanup", u"owned task(s) were already absent; no delete was sent"_s);
            return;
        }

        m_cleanupAttempted = true;
        const quint64 requestID = m_connection.submit(Operation::DeleteFiles,
            deleteParameters(present.join(u'|'), true));
        QString error;
        const bool commandSucceeded = awaitCommand(requestID, &error, u"cleanup deleteFiles"_s);
        if (!commandSucceeded)
            m_cleanupError = error;
        syncUntil([&]
        {
            const QSet<QString> remaining = currentTorrentIDs();
            for (const QString &id : std::as_const(present))
            {
                if (remaining.contains(id))
                    return false;
            }
            return true;
        }, commandSucceeded ? kSyncTimeoutMs : 5000);

        const QSet<QString> remaining = currentTorrentIDs();
        for (const QString &id : std::as_const(present))
        {
            if (!remaining.contains(id))
                m_cleanupRemoved.append(id);
        }
        m_cleanupRemoved.sort();
        m_serverEmpty = remaining.isEmpty();

        QStringList stillOwned;
        for (const QString &id : std::as_const(present))
        {
            if (remaining.contains(id))
                stillOwned.append(id);
        }
        if (!stillOwned.isEmpty())
        {
            m_cleanupError = commandSucceeded ? u"owned task(s) remain after cleanup deleteFiles"_s
                : u"cleanup deleteFiles did not remove every owned task; not retried"_s;
            addStep("cleanup", u"failed"_s, u"%1 owned task(s) remain after one deleteFiles attempt; not retried"_s
                .arg(stillOwned.size()));
            return;
        }
        if (!commandSucceeded)
        {
            m_cleanupError.clear();
            pass("cleanup", u"deleteFiles reported an error but every owned ID is absent; not retried (%1)"_s
                .arg(shortened(error)));
            return;
        }
        pass("cleanup", u"owned task(s) removed with deleteFiles; cleanup used only probe-created IDs"_s);
    }

    void pass(const QString &name, const QString &detail) { addStep(name, u"passed"_s, detail); }
    void fail(const QString &name, const QString &detail) { addStep(name, u"failed"_s, detail); }
    void block(const QString &name, const QString &detail) { addStep(name, u"blocked"_s, detail); }
    void skip(const QString &name, const QString &detail) { addStep(name, u"skipped"_s, detail); }

    void addStep(const QString &name, const QString &status, const QString &detail)
    {
        m_steps.append({name, status, detail});
        if (status == u"failed"_s)
            m_failed = true;
        else if (status == u"blocked"_s)
            m_blocked = true;
    }

    QString overallStatus() const
    {
        return statusText(m_failed, m_blocked);
    }

    bool writeOutput(QString *error)
    {
        if (!QDir::isAbsolutePath(m_outputPath))
        {
            *error = u"--output must be an absolute path"_s;
            return false;
        }
        const QFileInfo info(m_outputPath);
        const QDir parent(info.absolutePath());
        if (!parent.exists() && !QDir().mkpath(parent.absolutePath()))
        {
            *error = u"cannot create the output directory"_s;
            return false;
        }

        QStringList owned = m_ownedIDs.values();
        owned.sort();
        QStringList remaining;
        bool serverEmptyNow = m_serverEmpty;
        if (m_connection.state() == Connection::State::Connected)
        {
            const QSet<QString> current = currentTorrentIDs();
            serverEmptyNow = current.isEmpty();
            for (const QString &id : std::as_const(owned))
            {
                if (current.contains(id))
                    remaining.append(id);
            }
        }
        else
        {
            remaining = owned;
        }

        QJsonArray steps;
        for (const Step &step : m_steps)
        {
            QJsonObject entry;
            entry.insert(u"name"_s, step.name);
            entry.insert(u"status"_s, step.status);
            entry.insert(u"detail"_s, step.detail);
            steps.append(entry);
        }

        QJsonObject cleanupObject;
        cleanupObject.insert(u"attempted"_s, m_cleanupAttempted);
        cleanupObject.insert(u"owned_ids"_s, QJsonArray::fromStringList(owned));
        cleanupObject.insert(u"removed_ids"_s, QJsonArray::fromStringList(m_cleanupRemoved));
        cleanupObject.insert(u"remaining_ids"_s, QJsonArray::fromStringList(remaining));
        cleanupObject.insert(u"server_empty"_s, serverEmptyNow);
        if (!m_cleanupError.isEmpty())
            cleanupObject.insert(u"error"_s, m_cleanupError);

        QJsonObject root;
        root.insert(u"status"_s, overallStatus());
        root.insert(u"qbitra_connection_verified"_s, overallStatus() == u"passed"_s);
        root.insert(u"server_version"_s, m_connection.applicationVersion());
        root.insert(u"api_version"_s, m_connection.apiVersion());
        root.insert(u"steps"_s, steps);
        root.insert(u"cleanup"_s, cleanupObject);

        QSaveFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::WriteOnly))
        {
            *error = u"cannot open the output file"_s;
            return false;
        }
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (!file.commit())
        {
            *error = u"cannot commit the output file"_s;
            return false;
        }
        return true;
    }

    QUrl m_url;
    QString m_torrentPath;
    QString m_outputPath;
    Connection m_connection;
    QVector<Step> m_steps;
    QHash<quint64, CommandOutcome> m_commands;
    QHash<quint64, AddOutcome> m_adds;
    QHash<quint64, DetailsOutcome> m_details;
    QHash<quint64, PreferencesOutcome> m_preferences;
    QSet<QString> m_ownedIDs;
    QStringList m_cleanupRemoved;
    QString m_cleanupError;
    QString m_lastError;
    QString m_rootPath;
    QString m_addPausedDefault;
    Connection::Failure m_lastFailure = Connection::Failure::InvalidResponse;
    int m_syncCount = 0;
    bool m_hasFailure = false;
    bool m_failed = false;
    bool m_blocked = false;
    bool m_cleanupDone = false;
    bool m_cleanupAttempted = false;
    bool m_serverEmpty = false;
    bool m_rootConfigured = false;
    bool m_supportsStopped = false;
};

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(u"qbitra-live-compatibility-probe"_s);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);

    QCommandLineParser parser;
    parser.setApplicationDescription(u"Live qBittorrent WebAPI compatibility probe using Remote::Connection"_s);
    parser.addHelpOption();
    const QCommandLineOption urlOption(QStringList {u"url"_s},
        u"Base HTTP URL of the isolated qBittorrent server."_s, u"URL"_s);
    const QCommandLineOption torrentOption(QStringList {u"torrent"_s},
        u"Absolute path to externally sanitized .torrent metadata."_s, u"PATH"_s);
    const QCommandLineOption outputOption(QStringList {u"output"_s},
        u"Absolute path for the JSON evidence record."_s, u"PATH"_s);
    parser.addOption(urlOption);
    parser.addOption(torrentOption);
    parser.addOption(outputOption);
    parser.process(application);

    if (!parser.isSet(urlOption) || !parser.isSet(torrentOption) || !parser.isSet(outputOption))
    {
        QTextStream(stderr) << "error: --url, --torrent and --output are required" << Qt::endl;
        return 2;
    }

    const QString urlText = parser.value(urlOption).trimmed();
    const QUrl url(urlText, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty()
        || ((url.scheme().compare(u"http"_s, Qt::CaseInsensitive) != 0)
            && (url.scheme().compare(u"https"_s, Qt::CaseInsensitive) != 0))
        || !url.userInfo().isEmpty() || !url.query().isEmpty() || !url.fragment().isEmpty()
        || (!url.path().isEmpty() && (url.path() != u"/"_s)))
    {
        QTextStream(stderr) << "error: --url must be an http(s) base URL without credentials, path, query or fragment" << Qt::endl;
        return 2;
    }

    const QString torrentPath = parser.value(torrentOption);
    if (!QFileInfo(torrentPath).isAbsolute())
    {
        QTextStream(stderr) << "error: --torrent must be absolute" << Qt::endl;
        return 2;
    }

    const QString outputPath = parser.value(outputOption);
    if (!QDir::isAbsolutePath(outputPath))
    {
        QTextStream(stderr) << "error: --output must be absolute" << Qt::endl;
        return 2;
    }

    CompatibilityProbe probe(url, torrentPath, outputPath);
    return probe.execute();
}
