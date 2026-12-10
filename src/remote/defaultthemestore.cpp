// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "defaultthemestore.h"

#include <atomic>
#include <utility>

#include <QBuffer>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSvgRenderer>

#include "gui/uithemecommon.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    using Fault = Remote::DefaultThemeStore::Fault;
    std::atomic<Fault> nextFault {Fault::None};
    constexpr qint64 maxConfigSize = 1024 * 1024;
    constexpr qint64 maxIconSize = 4 * 1024 * 1024;

    bool fail(const QString &message, QString *error)
    {
        if (error)
            *error = message;
        return false;
    }

    bool injected(const Fault fault)
    {
        auto expected = fault;
        return nextFault.compare_exchange_strong(expected, Fault::None);
    }

    bool safePath(const QString &path, QString *error)
    {
        QFileInfo info(path);
        for (;;)
        {
            if (info.isSymLink() || info.isJunction())
                return fail(QObject::tr("Theme storage cannot contain symbolic links or junctions."), error);
            const QString parent = info.absolutePath();
            if (parent == info.absoluteFilePath())
                break;
            info.setFile(parent);
        }
        return true;
    }

    // Paths are fixed siblings of the default directory, never read from a journal.
    struct Paths
    {
        QString root;
        QString stage;
        QString backup;
        QString journal;
        QString lock;
        explicit Paths(const QString &directory)
            : root(QDir::cleanPath(QFileInfo(directory).absoluteFilePath()))
            , stage(root + u".stage"_s), backup(root + u".backup"_s)
            , journal(root + u".journal"_s), lock(root + u".lock"_s) {}

        bool safe(QString *error) const
        {
            for (const auto &path : {root, stage, backup, journal, lock})
            {
                if (!safePath(path, error))
                    return false;
            }
            return true;
        }
    };

    bool scanTree(const QString &root, QCryptographicHash *hash, const QString &copyTo, QString *error)
    {
        if (!safePath(root, error))
            return false;
        const QFileInfo rootInfo(root);
        if (!rootInfo.exists())
        {
            if (hash)
                hash->addData(QByteArrayView("absent"));
            return true;
        }
        if (!rootInfo.isDir())
            return fail(QObject::tr("The theme folder is not a directory."), error);
        if (hash)
            hash->addData(QByteArrayView("directory"));
        if (!copyTo.isEmpty() && !QDir().mkpath(copyTo))
            return fail(QObject::tr("Could not create theme staging folder."), error);
        const auto entries = QDir(root).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
        for (const QFileInfo &info : entries)
        {
            if (!safePath(info.absoluteFilePath(), error))
                return false;
            const QByteArray name = info.fileName().toUtf8();
            if (hash)
            {
                hash->addData(QByteArray::number(name.size()));
                hash->addData(QByteArrayView(":"));
                hash->addData(name);
            }
            const QString target = copyTo.isEmpty() ? QString() : copyTo + u'/' + info.fileName();
            if (info.isDir())
            {
                if (!scanTree(info.absoluteFilePath(), hash, target, error))
                    return false;
            }
            else if (info.isFile())
            {
                QFile file(info.absoluteFilePath());
                if (!file.open(QIODevice::ReadOnly))
                    return fail(file.errorString(), error);
                if (hash)
                {
                    hash->addData(QByteArrayView("file"));
                    hash->addData(QByteArray::number(info.size()));
                    hash->addData(QByteArrayView(":"));
                    if (!hash->addData(&file))
                        return fail(file.errorString(), error);
                }
                if (!target.isEmpty() && !QFile::copy(info.absoluteFilePath(), target))
                    return fail(QObject::tr("Could not stage theme file: %1").arg(info.fileName()), error);
            }
            else
                return fail(QObject::tr("Unsupported file in theme folder."), error);
        }
        if (hash)
            hash->addData(QByteArrayView("end"));
        return true;
    }

    bool removeTree(const QString &path, QString *error)
    {
        if (!QFileInfo::exists(path))
            return true;
        // Inspect the entire tree before recursive removal; do not follow links.
        if (!scanTree(path, nullptr, {}, error))
            return false;
        return QDir(path).removeRecursively() || fail(QObject::tr("Could not remove theme transaction folder."), error);
    }

    bool writeFile(const QString &path, const QByteArray &data, QString *error)
    {
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return fail(QObject::tr("Could not create theme folder."), error);
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            return fail(file.errorString(), error);
        return true;
    }

    bool readConfig(const QString &root, QJsonObject *object, QString *error)
    {
        const QString path = root + u"/config.json"_s;
        if (!QFileInfo::exists(path))
            return true;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return fail(file.errorString(), error);
        const QByteArray bytes = file.read(maxConfigSize + 1);
        if (file.error() != QFileDevice::NoError)
            return fail(file.errorString(), error);
        if (bytes.size() > maxConfigSize)
            return fail(QObject::tr("Theme configuration is larger than 1 MiB."), error);
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(bytes, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
            return fail(QObject::tr("Invalid default theme JSON configuration."), error);
        *object = document.object();
        for (const QString &key : {KEY_COLORS_LIGHT, KEY_COLORS_DARK})
        {
            if (object->contains(key) && !object->value(key).isObject())
                return fail(QObject::tr("Invalid default theme color configuration."), error);
        }
        return true;
    }

    QHash<QString, UIThemeColor> knownColors()
    {
        auto result = defaultUIThemeColors();
        result.insert(defaultPaletteColors());
        return result;
    }

    bool snapshot(const QString &root, Remote::DefaultThemeSnapshot *result, QString *error)
    {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!scanTree(root, &hash, {}, error))
            return false;
        result->fingerprint = hash.result();
        return true;
    }

    bool recoverLocked(const Paths &paths, QString *error)
    {
        if (!paths.safe(error))
            return false;
        if (!QFileInfo::exists(paths.journal))
        {
            // Unjournalled leftovers are not ours to delete automatically.
            if (QFileInfo::exists(paths.stage) || QFileInfo::exists(paths.backup))
                return fail(QObject::tr("Unrecognized theme transaction leftovers require attention."), error);
            return true;
        }
        QFile file(paths.journal);
        if (!file.open(QIODevice::ReadOnly))
            return fail(file.errorString(), error);
        const QByteArray state = file.read(64);
        file.close();
        if (state != "prepared:0" && state != "prepared:1" && state != "installing:0"
            && state != "installing:1" && state != "committed:0" && state != "committed:1")
            return fail(QObject::tr("Invalid theme recovery journal; no files were changed."), error);
        if (state.startsWith("installing:"))
        {
            if (QFileInfo::exists(paths.backup))
            {
                if (!removeTree(paths.root, error) || !QDir().rename(paths.backup, paths.root))
                    return fail(QObject::tr("Could not restore the previous theme; recovery data was retained."), error);
            }
            else if (state.endsWith('0') && !QFileInfo::exists(paths.stage))
            {
                if (!removeTree(paths.root, error))
                    return false;
            }
            else if (state.endsWith('1') && !QFileInfo::exists(paths.root))
                return fail(QObject::tr("The theme recovery backup is missing."), error);
        }
        if (!removeTree(paths.stage, error) || !removeTree(paths.backup, error))
            return false;
        return QFile::remove(paths.journal) || fail(QObject::tr("Could not remove theme recovery journal."), error);
    }

    std::unique_ptr<QLockFile> acquire(const Paths &paths, QString *error)
    {
        if (!paths.safe(error) || !QDir().mkpath(QFileInfo(paths.root).absolutePath()))
        {
            fail(QObject::tr("Could not access safe theme storage paths."), error);
            return {};
        }
        auto lock = std::make_unique<QLockFile>(paths.lock);
        if (!lock->tryLock(0))
        {
            fail(QObject::tr("Another theme transaction is in progress."), error);
            return {};
        }
        return lock;
    }
}

bool Remote::DefaultThemeDraft::operator==(const DefaultThemeDraft &other) const
{
    return lightColors == other.lightColors && darkColors == other.darkColors
        && lightIcons == other.lightIcons && darkIcons == other.darkIcons;
}

class Remote::DefaultThemeTransaction::Impl
{
public:
    explicit Impl(const Paths &value) : paths(value) {}
    Paths paths;
    std::unique_ptr<QLockFile> lock;
    DefaultThemeDraft draft;
    DefaultThemeSnapshot baseline;
    bool finished = false;
};

Remote::DefaultThemeTransaction::DefaultThemeTransaction(std::unique_ptr<Impl> impl)
    : m_impl(std::move(impl)) {}

Remote::DefaultThemeTransaction::~DefaultThemeTransaction()
{
    if (!m_impl->finished)
    {
        QString error;
        // Retain the journal if recovery fails; the next load retries it.
        recoverLocked(m_impl->paths, &error);
    }
}

const Remote::DefaultThemeDraft &Remote::DefaultThemeTransaction::draft() const
{
    return m_impl->draft;
}

bool Remote::DefaultThemeTransaction::commit(QString *error)
{
    if (error)
        error->clear();
    if (m_impl->finished)
        return fail(QObject::tr("The theme transaction has already finished."), error);
    const auto &paths = m_impl->paths;
    DefaultThemeSnapshot current;
    if (!paths.safe(error) || !snapshot(paths.root, &current, error))
        return false;
    if (current != m_impl->baseline)
        return fail(QObject::tr("The default theme changed outside this dialog. Reload it before applying."), error);
    const bool hadRoot = QFileInfo::exists(paths.root);
    const QByteArray suffix = hadRoot ? ":1" : ":0";
    if (!writeFile(paths.journal, "installing" + suffix, error))
        return false;
    const auto rollback = [&]()
    {
        // Failed recovery is retried by the next load, not silently by destruction.
        m_impl->finished = true;
        if (injected(Fault::Rollback))
            return fail(QObject::tr("Injected rollback failure; recovery data was retained."), error);
        QString recoveryError;
        if (!recoverLocked(paths, &recoveryError))
            return fail(QObject::tr("Theme commit failed. Recovery required: %1").arg(recoveryError), error);
        m_impl->finished = true;
        return false;
    };
    if (hadRoot && (injected(Fault::BackupRename) || !QDir().rename(paths.root, paths.backup)))
    {
        fail(QObject::tr("Could not back up the default theme."), error);
        return rollback();
    }
    // Rollback fault deliberately fails installation too, leaving a realistic crash state.
    if (nextFault.load() == Fault::Rollback || injected(Fault::InstallRename) || !QDir().rename(paths.stage, paths.root))
    {
        fail(QObject::tr("Could not install the staged default theme."), error);
        return rollback();
    }
    if (injected(Fault::CommitMarker) || !writeFile(paths.journal, "committed" + suffix, error))
    {
        fail(QObject::tr("Could not finalize the default theme transaction."), error);
        return rollback();
    }
    m_impl->finished = true;
    // A committed journal makes cleanup retryable, never an excuse to undo success.
    QString cleanupError;
    if (!injected(Fault::Cleanup))
        recoverLocked(paths, &cleanupError);
    return true;
}

Remote::DefaultThemeStore::DefaultThemeStore(QString directory)
    : m_directory(std::move(directory)) {}

void Remote::DefaultThemeStore::failNextForTesting(const Fault fault)
{
    nextFault.store(fault);
}

bool Remote::DefaultThemeStore::validateIcon(const DefaultThemeIcon &icon, QString *error)
{
    if (icon.bytes.isEmpty() || icon.bytes.size() > maxIconSize)
        return fail(QObject::tr("Theme icons must contain between 1 byte and 4 MiB."), error);
    if (icon.format == "svg")
    {
        QSvgRenderer renderer(icon.bytes);
        if (renderer.isValid())
            return true;
    }
    else if (icon.format == "png")
    {
        QBuffer buffer;
        buffer.setData(icon.bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "png");
        const QSize size = reader.size();
        if (size.isValid() && size.width() <= 4096 && size.height() <= 4096 && !reader.read().isNull())
            return true;
    }
    return fail(QObject::tr("UI theme icons must be valid SVG or PNG images."), error);
}

bool Remote::DefaultThemeStore::readIcon(const QString &path, DefaultThemeIcon *icon, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(file.errorString(), error);
    DefaultThemeIcon candidate {file.read(maxIconSize + 1), QFileInfo(path).suffix().toLower().toLatin1()};
    if (file.error() != QFileDevice::NoError)
        return fail(file.errorString(), error);
    if (!validateIcon(candidate, error))
        return false;
    *icon = std::move(candidate);
    return true;
}

bool Remote::DefaultThemeStore::recover(QString *error) const
{
    if (error)
        error->clear();
    const Paths paths(m_directory);
    auto lock = acquire(paths, error);
    return lock && recoverLocked(paths, error);
}

bool Remote::DefaultThemeStore::load(DefaultThemeDraft *draft, QString *error) const
{
    if (error)
        error->clear();
    const Paths paths(m_directory);
    auto lock = acquire(paths, error);
    if (!lock || !recoverLocked(paths, error))
        return false;
    DefaultThemeDraft candidate;
    if (!snapshot(paths.root, &candidate.baselineSnapshot, error))
        return false;
    QJsonObject config;
    if (!readConfig(paths.root, &config, error))
        return false;
    const auto defaults = knownColors();
    for (const bool dark : {false, true})
    {
        auto &colors = dark ? candidate.darkColors : candidate.lightColors;
        auto &icons = dark ? candidate.darkIcons : candidate.lightIcons;
        const auto object = config.value(dark ? KEY_COLORS_DARK : KEY_COLORS_LIGHT).toObject();
        for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
        {
            if (!object.contains(it.key()))
                continue;
            const QColor color(object.value(it.key()).toString());
            if (!color.isValid())
                return fail(QObject::tr("Invalid default theme color: %1").arg(it.key()), error);
            const QColor builtin = dark ? it.value().dark : it.value().light;
            if (color != builtin)
                colors.insert(it.key(), color);
        }
        for (const QString &id : defaultUIThemeIcons())
        {
            for (const QString &extension : {u"svg"_s, u"png"_s})
            {
                const QString path = paths.root + (dark ? u"/icons/dark/"_s : u"/icons/light/"_s) + id + u'.' + extension;
                if (!QFileInfo::exists(path))
                    continue;
                DefaultThemeIcon icon;
                if (!readIcon(path, &icon, error))
                    return false;
                icons.insert(id, std::move(icon));
                break;
            }
        }
    }
    *draft = std::move(candidate);
    return true;
}

std::unique_ptr<Remote::DefaultThemeTransaction> Remote::DefaultThemeStore::prepare(
    const DefaultThemeDraft &draft, const DefaultThemeSnapshot &baseline, QString *error) const
{
    if (error)
        error->clear();
    const Paths paths(m_directory);
    auto impl = std::make_unique<DefaultThemeTransaction::Impl>(paths);
    impl->lock = acquire(paths, error);
    if (!impl->lock || !recoverLocked(paths, error))
        return {};
    if (!snapshot(paths.root, &impl->baseline, error))
        return {};
    if (baseline.fingerprint.isEmpty() || impl->baseline != baseline)
    {
        fail(QObject::tr("The default theme changed outside this dialog. Reload it before applying."), error);
        return {};
    }
    const auto defaults = knownColors();
    const auto iconIds = defaultUIThemeIcons();
    for (const auto *colors : {&draft.lightColors, &draft.darkColors})
    {
        for (auto it = colors->cbegin(); it != colors->cend(); ++it)
        {
            if (!defaults.contains(it.key()) || !it.value().isValid())
            {
                fail(QObject::tr("Invalid default theme color ID or value."), error);
                return {};
            }
        }
    }
    for (const auto *icons : {&draft.lightIcons, &draft.darkIcons})
    {
        for (auto it = icons->cbegin(); it != icons->cend(); ++it)
        {
            if (!iconIds.contains(it.key()) || !validateIcon(it.value(), error))
            {
                if (error && error->isEmpty())
                    *error = QObject::tr("Invalid default theme icon ID.");
                return {};
            }
        }
    }
    QJsonObject config;
    if (!readConfig(paths.root, &config, error))
        return {};
    const bool hadRoot = QFileInfo::exists(paths.root);
    if (injected(Fault::JournalWrite) || !writeFile(paths.journal, hadRoot ? "prepared:1" : "prepared:0", error))
    {
        fail(QObject::tr("Could not create theme recovery journal."), error);
        return {};
    }
    auto transaction = std::unique_ptr<DefaultThemeTransaction>(new DefaultThemeTransaction(std::move(impl)));
    if (!QDir().mkpath(paths.stage) || !scanTree(paths.root, nullptr, paths.stage, error))
        return {};
    for (const bool dark : {false, true})
    {
        const auto &colors = dark ? draft.darkColors : draft.lightColors;
        const auto &icons = dark ? draft.darkIcons : draft.lightIcons;
        const QString key = dark ? KEY_COLORS_DARK : KEY_COLORS_LIGHT;
        auto object = config.value(key).toObject();
        // Preserve unknown IDs/values verbatim; only known editor-owned keys are replaced.
        for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
            object.remove(it.key());
        for (auto it = colors.cbegin(); it != colors.cend(); ++it)
            object.insert(it.key(), it.value().name(QColor::HexArgb));
        if (object.isEmpty())
            config.remove(key);
        else
            config.insert(key, object);
        const QString directory = paths.stage + (dark ? u"/icons/dark/"_s : u"/icons/light/"_s);
        for (const QString &id : iconIds)
        {
            for (const QString &extension : {u"svg"_s, u"png"_s})
            {
                const QString path = directory + id + u'.' + extension;
                if (QFileInfo::exists(path) && !QFile::remove(path))
                {
                    fail(QObject::tr("Could not replace a staged theme icon."), error);
                    return {};
                }
            }
        }
        for (auto it = icons.cbegin(); it != icons.cend(); ++it)
        {
            if (injected(Fault::StageWrite) || !writeFile(directory + it.key() + u'.' + QString::fromLatin1(it.value().format), it.value().bytes, error))
            {
                fail(QObject::tr("Could not stage theme icon."), error);
                return {};
            }
        }
    }
    config.insert(u"version"_s, 2);
    const QByteArray content = QJsonDocument(config).toJson();
    if (content.size() > maxConfigSize || injected(Fault::StageWrite) || !writeFile(paths.stage + u"/config.json"_s, content, error))
    {
        fail(QObject::tr("Could not stage theme configuration."), error);
        return {};
    }
    // Detect non-cooperating writers during cloning as well as at commit time.
    DefaultThemeSnapshot current;
    if (!snapshot(paths.root, &current, error) || current != baseline)
    {
        fail(QObject::tr("The default theme changed while preparing the transaction."), error);
        return {};
    }
    transaction->m_impl->draft = draft;
    if (!snapshot(paths.stage, &transaction->m_impl->draft.baselineSnapshot, error))
        return {};
    return transaction;
}
