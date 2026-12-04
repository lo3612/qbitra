// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include "preaddrenamejob.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool relativePath(const QString &path)
    {
        if (path.isEmpty() || path.contains(u'\\') || path.contains(QChar::Null))
            return false;
        for (const auto &part : path.split(u'/'))
            if (part.isEmpty() || (part == u".") || (part == u"..") || part.contains(u':'))
                return false;
        return true;
    }
}

bool Remote::PreAddRenameJob::validName(const QString &name)
{
    static const QRegularExpression reserved {u"\\A(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|\\z)"_s,
        QRegularExpression::CaseInsensitiveOption};
    if (name.isEmpty() || (name != name.trimmed()) || name.endsWith(u'.') || (name == u".")
        || (name == u"..") || reserved.match(name).hasMatch())
        return false;
    for (const QChar ch : name)
        if ((ch.unicode() < 32) || QStringView(u"/\\:*?\"<>|").contains(ch))
            return false;
    return true;
}

std::optional<QStringList> Remote::PreAddRenameJob::applyRename(const QStringList &paths, const ContentRename &rename)
{
    if (!relativePath(rename.oldPath) || !relativePath(rename.newPath) || (rename.oldPath == rename.newPath)
        || !validName(rename.newPath.sliced(rename.newPath.lastIndexOf(u'/') + 1))
        || (rename.oldPath.left(rename.oldPath.lastIndexOf(u'/') + 1)
            != rename.newPath.left(rename.newPath.lastIndexOf(u'/') + 1)))
        return std::nullopt;
    QStringList result;
    bool changed = false;
    for (const QString &path : paths)
    {
        if (!relativePath(path))
            return std::nullopt;
        const bool match = rename.folder ? path.startsWith(rename.oldPath + u'/') : (path == rename.oldPath);
        result.append(match ? rename.newPath + path.sliced(rename.oldPath.size()) : path);
        changed |= match;
    }
    if (!changed)
        return std::nullopt;
    QSet<QString> files;
    QSet<QString> folders;
    for (const auto &path : result)
    {
        const QString folded = path.toCaseFolded();
        if (files.contains(folded))
            return std::nullopt;
        files.insert(folded);
        for (qsizetype slash = folded.indexOf(u'/'); slash >= 0; slash = folded.indexOf(u'/', slash + 1))
            folders.insert(folded.left(slash));
    }
    for (const auto &file : files)
        if (folders.contains(file))
            return std::nullopt;
    // Do not merge an edited folder into an existing sibling folder.
    if (rename.folder)
        for (const auto &path : paths)
            if (!path.startsWith(rename.oldPath + u'/')
                && path.toCaseFolded().startsWith(rename.newPath.toCaseFolded() + u'/'))
                return std::nullopt;
    return result;
}

Remote::PreAddRenameJob::PreAddRenameJob(Connection *connection, QObject *parent)
    : QObject(parent), m_connection(connection)
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(30000);
    m_poll.setSingleShot(true);
    m_poll.setInterval(200);
    connect(&m_timeout, &QTimer::timeout, this, [this]
    { finish(false, tr("The rename workflow timed out. No further rename or start request was sent.")); });
    connect(&m_poll, &QTimer::timeout, this, &PreAddRenameJob::inspect);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            finish(false, tr("The connection changed. No further rename or start request was sent."));
    });
    connect(connection, &Connection::sessionReset, this, [this]
    { finish(false, tr("The server session changed. No further rename or start request was sent.")); });
    connect(connection, &Connection::resourceReceived, this,
        [this](const quint64 id, const QJsonValue &value, int)
    {
        if (id != m_request || (m_phase != Phase::BeforeAdd && m_phase != Phase::Inspecting))
            return;
        if (!value.isArray())
        { finish(false, tr("The server returned an invalid task identity response.")); return; }
        const auto tasks = value.toArray();
        if (m_phase == Phase::BeforeAdd)
        {
            if (!tasks.isEmpty())
            { finish(false, tr("This torrent already exists on the server. Existing tasks were not renamed.")); return; }
            m_phase = Phase::Adding;
            m_request = m_connection->addTorrents({m_source}, {}, m_savePath, m_options);
            return;
        }
        if (tasks.isEmpty())
        { m_poll.start(); return; }
        if (tasks.size() != 1 || !tasks.first().isObject()
            || tasks.first().toObject().value(u"hash"_s).toString().compare(m_id, Qt::CaseInsensitive))
        { finish(false, tr("The new task identity could not be verified.")); return; }
        const QString state = tasks.first().toObject().value(u"state"_s).toString();
        if ((state == u"checkingDL") || (state == u"checkingUP") || (state == u"checkingResumeData"))
        { m_poll.start(); return; }
        if (state != u"stoppedDL" && state != u"stoppedUP" && state != u"pausedDL" && state != u"pausedUP")
        { finish(false, tr("The new task is no longer stopped. Renaming and automatic starting were cancelled.")); return; }
        readFiles();
    }, Qt::QueuedConnection);
    connect(connection, &Connection::torrentAddFinished, this,
        [this](const quint64 id, const AddTorrentResult &result)
    {
        if (m_phase != Phase::Adding || id != m_request)
            return;
        m_result = result;
        if (result.disposition != AddTorrentResult::Disposition::Accepted || result.successCount != 1
            || result.failureCount != 0 || result.pendingCount != 0 || result.addedTorrentIDs.size() != 1
            || !m_ids.contains(result.addedTorrentIDs.first().toLower()))
        { finish(false, tr("The server did not confirm exactly one new task. No rename or start request was sent.")); return; }
        m_id = result.addedTorrentIDs.first().toLower();
        m_timeout.start();
        inspect();
    }, Qt::QueuedConnection);
    connect(connection, &Connection::torrentDetailsReceived, this,
        [this](const quint64 id, const QJsonValue &value)
    {
        if (m_phase != Phase::Files || id != m_request)
            return;
        if (!value.isArray() || value.toArray().size() != m_paths.size())
        { finish(false, tr("The server content does not match the preview. No further action was sent.")); return; }
        QStringList actual;
        actual.fill(QString(), m_paths.size());
        QSet<int> indexes;
        for (const auto &entry : value.toArray())
        {
            const auto file = entry.toObject();
            const int index = file.value(u"index"_s).toInt(-1);
            if (index < 0 || index >= m_paths.size() || indexes.contains(index)
                || !file.value(u"name"_s).isString() || file.value(u"size"_s).toInteger(-1) != m_sizes.at(index))
            { finish(false, tr("The server file indexes or sizes do not match the preview.")); return; }
            indexes.insert(index);
            actual[index] = file.value(u"name"_s).toString();
        }
        if (actual != m_paths)
        {
            if (m_verifying)
            { m_poll.start(); return; }
            finish(false, tr("The server paths do not match the preview. No rename request was sent."));
            return;
        }
        m_verifying = false;
        advance();
    }, Qt::QueuedConnection);
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (id != m_request)
            return;
        if (m_phase == Phase::Renaming)
        {
            m_paths = *applyRename(m_paths, m_renames.at(m_next++));
            m_verifying = true;
            m_timeout.start();
            inspect();
        }
        else if (m_phase == Phase::Forcing)
        {
            m_phase = Phase::Starting;
            m_request = m_connection->submit(Operation::Start, {{u"hashes"_s, m_id}});
        }
        else if (m_phase == Phase::Starting)
            finish(true, tr("All requested names were verified and the start request was accepted."));
    }, Qt::QueuedConnection);
    const auto failed = [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (id == m_request)
            finish(false, tr("Rename workflow stopped: %1").arg(message));
    };
    connect(connection, &Connection::resourceFailed, this, failed, Qt::QueuedConnection);
    connect(connection, &Connection::torrentAddFailed, this, failed, Qt::QueuedConnection);
    connect(connection, &Connection::torrentDetailsFailed, this, failed, Qt::QueuedConnection);
    connect(connection, &Connection::commandFailed, this, failed, Qt::QueuedConnection);
}

void Remote::PreAddRenameJob::start(const QString &source, const QString &savePath, AddTorrentOptions options,
    const TorrentMetadata &metadata, const QList<ContentRename> &renames)
{
    if (m_phase != Phase::Idle)
        return;
    m_phase = Phase::BeforeAdd;
    if (m_connection->state() != Connection::State::Connected || !m_connection->profile()
        || !m_connection->profile()->supports(Feature::PreAddContentRename) || renames.isEmpty()
        || options.filePriorities.size() != metadata.files.size() || !options.stopped.has_value())
    { finish(false, tr("Preview one torrent and choose its final start state on WebAPI 2.14.0 or later.")); return; }
    for (const auto &file : metadata.files)
    { m_paths.append(file.path); m_sizes.append(file.size); }
    auto paths = m_paths;
    for (const auto &rename : renames)
    {
        const auto changed = applyRename(paths, rename);
        if (!changed)
        { finish(false, tr("A renamed path is invalid or conflicts with another file or folder.")); return; }
        paths = *changed;
    }
    if (!metadata.infoHashV1.isEmpty()) m_ids.append(metadata.infoHashV1.toLower());
    if (!metadata.infoHashV2.isEmpty()) m_ids.append(metadata.infoHashV2.left(40).toLower());
    m_ids.removeDuplicates();
    const QString fullHash = metadata.infoHashV2.isEmpty() ? metadata.infoHashV1 : metadata.infoHashV2;
    if (m_ids.isEmpty() || source != fullHash)
    { finish(false, tr("Preview identity does not match the submitted metadata source.")); return; }
    m_source = source;
    m_savePath = savePath;
    m_renames = renames;
    m_resume = !*options.stopped;
    m_force = options.forced;
    options.stopped = true;
    options.forced = false;
    options.seedMode = false;
    options.contentLayout = u"Original"_s;
    options.stopCondition = m_connection->profile()->supports(Feature::AdvancedAddOptions) ? u"None"_s : QString();
    m_options = options;
    m_timeout.start();
    m_request = m_connection->readResource(Operation::TorrentInfo, {{u"hashes"_s, m_ids.join(u'|')}});
}

const std::optional<Remote::AddTorrentResult> &Remote::PreAddRenameJob::result() const { return m_result; }

void Remote::PreAddRenameJob::inspect()
{
    if (m_phase == Phase::Done)
        return;
    m_phase = Phase::Inspecting;
    m_request = m_connection->readResource(Operation::TorrentInfo, {{u"hashes"_s, m_id}});
}

void Remote::PreAddRenameJob::readFiles()
{
    m_phase = Phase::Files;
    m_request = m_connection->readTorrentDetails(Operation::TorrentFiles, m_id);
}

void Remote::PreAddRenameJob::advance()
{
    if (m_next < m_renames.size())
    {
        const auto &rename = m_renames.at(m_next);
        m_phase = Phase::Renaming;
        m_request = m_connection->submit(rename.folder ? Operation::RenameFolder : Operation::RenameFile,
            {{u"hash"_s, m_id}, {u"oldPath"_s, rename.oldPath}, {u"newPath"_s, rename.newPath}});
    }
    else if (!m_resume)
        finish(true, tr("All requested names were verified. The torrent remains stopped."));
    else
    {
        m_phase = m_force ? Phase::Forcing : Phase::Starting;
        m_request = m_connection->submit(m_force ? Operation::ForceStart : Operation::Start,
            m_force ? QMap<QString, QString> {{u"hashes"_s, m_id}, {u"value"_s, u"true"_s}}
                : QMap<QString, QString> {{u"hashes"_s, m_id}});
    }
}

void Remote::PreAddRenameJob::finish(const bool success, const QString &message)
{
    if (m_phase == Phase::Idle || m_phase == Phase::Done)
        return;
    const bool submitted = m_phase != Phase::BeforeAdd;
    m_phase = Phase::Done;
    m_request = 0;
    m_timeout.stop();
    m_poll.stop();
    emit finished(success, message + ((!success && submitted)
        ? tr(" Check the server task and its paths before retrying. No write was automatically retried or rolled back.") : QString()));
}
