// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "serverprofiles.h"

#include <algorithm>
#include <utility>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUuid>
#include <QUrl>

#include "credentialstore.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr auto settingsGroup = "Remote/ServerProfiles";

    void setError(QString *error, const QString &message)
    {
        if (error)
            *error = message;
    }

    bool syncProfileSettings(QSettings &settings, QString *error)
    {
        settings.sync();
        if (settings.status() == QSettings::NoError)
            return true;

        const QString path = QDir::toNativeSeparators(settings.fileName());
        if (settings.status() == QSettings::AccessError)
        {
            setError(error, QCoreApplication::translate("Remote::ServerProfile",
                "Cannot write to the settings file %1. Check that Qbitra can write to the file and its folder.").arg(path));
        }
        else
        {
            setError(error, QCoreApplication::translate("Remote::ServerProfile",
                "Cannot save settings to %1 because the file format is invalid.").arg(path));
        }
        return false;
    }

    QString authenticationKey(const Remote::Authentication authentication)
    {
        return (authentication == Remote::Authentication::ApiKey) ? u"apiKey"_s : u"usernamePassword"_s;
    }

    Remote::Authentication authenticationFromKey(const QString &key)
    {
        return (key == u"apiKey") ? Remote::Authentication::ApiKey : Remote::Authentication::UsernamePassword;
    }

    void setFileError(QString *error, const QString &path, const QString &detail)
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile", "Cannot save server profiles to %1: %2")
            .arg(QDir::toNativeSeparators(path), detail));
    }

    bool copySettingsFile(const QString &path, QFile &copy, QString *error)
    {
        if (!copy.open(QIODevice::WriteOnly))
        {
            setFileError(error, path, copy.errorString());
            return false;
        }
        if (QFile::exists(path))
        {
            QFile source(path);
            if (!source.open(QIODevice::ReadOnly))
            {
                setFileError(error, path, source.errorString());
                return false;
            }
            const QByteArray data = source.readAll();
            if ((source.error() != QFileDevice::NoError) || (copy.write(data) != data.size()))
            {
                setFileError(error, path, source.error() == QFileDevice::NoError ? copy.errorString() : source.errorString());
                return false;
            }
        }
        if (!copy.flush())
        {
            setFileError(error, path, copy.errorString());
            return false;
        }
        copy.close();
        return true;
    }

    class CredentialTransaction final
    {
    public:
        ~CredentialTransaction()
        {
            rollback(nullptr);
        }

        bool set(const QString &reference, const Remote::StoredCredential &credential, QString *error)
        {
            return backup(reference, error) && Remote::CredentialStore::set(reference, credential, error);
        }

        bool remove(const QString &reference, QString *error)
        {
            return (!Remote::CredentialStore::isAvailable() || backup(reference, error))
                && Remote::CredentialStore::remove(reference, error);
        }

        void commit()
        {
            m_backups.clear();
        }

        void rollback(QString *error)
        {
            for (auto it = m_backups.crbegin(); it != m_backups.crend(); ++it)
            {
                QString rollbackError;
                const bool restored = it->second ? Remote::CredentialStore::set(it->first, *it->second, &rollbackError)
                    : Remote::CredentialStore::remove(it->first, &rollbackError);
                if (!restored && error)
                {
                    *error += QChar::LineFeed + QCoreApplication::translate("Remote::ServerProfile",
                        "Cannot restore the previous saved credentials: %1").arg(rollbackError);
                }
            }
            m_backups.clear();
        }

    private:
        bool backup(const QString &reference, QString *error)
        {
            for (const auto &saved : m_backups)
            {
                if (saved.first == reference)
                    return true;
            }
            QString credentialError;
            const auto credential = Remote::CredentialStore::get(reference, &credentialError);
            if (!credentialError.isEmpty())
            {
                setError(error, credentialError);
                return false;
            }
            m_backups.append({reference, credential});
            return true;
        }

        QList<std::pair<QString, std::optional<Remote::StoredCredential>>> m_backups;
    };
}

bool Remote::isValidServerProfile(const ServerProfile &profile, QString *error, ServerProfileField *invalidField)
{
    if (invalidField)
        *invalidField = ServerProfileField::None;
    const auto invalid = [error, invalidField](const ServerProfileField field, const QString &message)
    {
        if (invalidField)
            *invalidField = field;
        setError(error, message);
        return false;
    };
    if (profile.name.trimmed().isEmpty() || (profile.name != profile.name.trimmed())
        || profile.name.contains(QChar::LineFeed) || profile.name.contains(QChar::CarriageReturn) || profile.name.contains(QChar::Null))
    {
        return invalid(ServerProfileField::Name, QCoreApplication::translate("Remote::ServerProfile", "Enter a server name without leading or trailing spaces or line breaks."));
    }
    if (profile.host.trimmed().isEmpty() || (profile.host != profile.host.trimmed())
        || profile.host.contains(u'/') || profile.host.contains(u'@') || profile.host.contains(u'?')
        || profile.host.contains(u'#') || profile.host.contains(QChar::Null) || (profile.port == 0))
    {
        return invalid(ServerProfileField::Host, QCoreApplication::translate("Remote::ServerProfile", "Enter a valid IP address or host name and a port from 1 to 65535."));
    }

    QUrl address;
    address.setScheme(profile.https ? u"https"_s : u"http"_s);
    address.setHost(profile.host);
    address.setPort(profile.port);
    if (!address.isValid() || address.host().isEmpty())
    {
        return invalid(ServerProfileField::Host, QCoreApplication::translate("Remote::ServerProfile", "Enter a valid IP address or host name."));
    }

    const QString path = profile.webUiPath.trimmed();
    if (path.contains(u'?') || path.contains(u'#') || path.contains(QChar::Null) || path.startsWith(u"//"))
    {
        return invalid(ServerProfileField::WebUiPath, QCoreApplication::translate("Remote::ServerProfile", "The WebUI path must be a path only; query strings and fragments are not allowed."));
    }
    if ((profile.authentication == Authentication::UsernamePassword) && profile.username.trimmed().isEmpty())
    {
        return invalid(ServerProfileField::Username, QCoreApplication::translate("Remote::ServerProfile", "Enter the WebUI user name."));
    }
    if (profile.username.contains(QChar::LineFeed) || profile.username.contains(QChar::CarriageReturn)
        || profile.username.contains(QChar::Null))
    {
        return invalid(ServerProfileField::Username, QCoreApplication::translate("Remote::ServerProfile", "The WebUI user name cannot contain line breaks or null characters."));
    }
    return true;
}

bool Remote::hasSameCredentialIdentity(const ServerProfile &first, const ServerProfile &second)
{
    return (first.host == second.host) && (first.port == second.port) && (first.https == second.https)
        && (first.webUiPath == second.webUiPath) && (first.authentication == second.authentication)
        && (first.username == second.username);
}

QString Remote::serverProfileEndpoint(const ServerProfile &profile)
{
    QUrl address;
    address.setScheme(profile.https ? u"https"_s : u"http"_s);
    address.setHost(profile.host);
    if (profile.port != (profile.https ? 443 : 80))
        address.setPort(profile.port);
    QString path = profile.webUiPath.trimmed();
    if (!path.isEmpty() && !path.startsWith(u'/'))
        path.prepend(u'/');
    address.setPath(path);
    return address.toDisplayString(QUrl::PrettyDecoded);
}

Remote::ServerProfileModel::ServerProfileModel(QObject *parent)
    : QAbstractListModel {parent}
{
}

int Remote::ServerProfileModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_profiles.size();
}

QVariant Remote::ServerProfileModel::data(const QModelIndex &index, const int role) const
{
    if (!index.isValid() || (index.row() < 0) || (index.row() >= m_profiles.size()))
        return {};
    const ServerProfile &profile = m_profiles.at(index.row());
    if (!profile.configurationError.isEmpty())
    {
        switch (role)
        {
        case Qt::DisplayRole:
        case Qt::AccessibleTextRole:
        case Qt::ToolTipRole:
        case Qt::AccessibleDescriptionRole:
            return QString(tr("Configuration abnormal") + u" — "_s + profile.configurationError);
        case NameRole: return tr("Configuration abnormal");
        case EndpointRole: return profile.configurationError;
        case IdentityHintRole: return QString();
        }
    }
    // Full IDs are needed only for conflicting visible name/endpoint pairs.
    // Arbitrary fixed-length prefixes can collide even for distinct profiles.
    const bool conflict = std::count_if(m_profiles.cbegin(), m_profiles.cend(), [&profile](const ServerProfile &other)
        { return other.configurationError.isEmpty() && other.name == profile.name
            && serverProfileEndpoint(other) == serverProfileEndpoint(profile); }) > 1;
    const QString identityHint = conflict ? u"  ["_s + profile.id + u']' : QString();
    switch (role)
    {
    case Qt::DisplayRole:
    case Qt::AccessibleTextRole:
        return QString(profile.name + identityHint + (profile.isDefault ? u"  "_s + tr("[Default]") : QString())
            + u" — "_s + serverProfileEndpoint(profile));
    case NameRole:
        return profile.name;
    case IdRole:
        return profile.id;
    case IdentityHintRole:
        return identityHint;
    case EndpointRole:
        return serverProfileEndpoint(profile);
    case DefaultRole:
        return profile.isDefault;
    case Qt::ToolTipRole:
        {
            QString text = profile.name + (profile.isDefault ? u"  "_s + tr("[Default]") : QString())
                + QChar::LineFeed + serverProfileEndpoint(profile);
            if (!profile.note.isEmpty())
                text += QChar::LineFeed + profile.note;
            return u"<qt>%1</qt>"_s.arg(text.toHtmlEscaped().replace(QChar::LineFeed, u"<br/>"_s));
        }
    case Qt::AccessibleDescriptionRole:
        return profile.note.isEmpty() ? serverProfileEndpoint(profile)
            : serverProfileEndpoint(profile) + QChar::LineFeed + profile.note;
    }
    return {};
}

QHash<int, QByteArray> Remote::ServerProfileModel::roleNames() const
{
    static const QHash<int, QByteArray> names {{IdRole, "id"}, {NameRole, "name"},
        {EndpointRole, "endpoint"}, {IdentityHintRole, "identityHint"}, {DefaultRole, "isDefault"}};
    return names;
}

void Remote::ServerProfileModel::setProfiles(QList<ServerProfile> profiles)
{
    beginResetModel();
    m_profiles = std::move(profiles);
    endResetModel();
}

const Remote::ServerProfile *Remote::ServerProfileModel::profileAt(const int row) const
{
    return ((row >= 0) && (row < m_profiles.size())) ? &m_profiles.at(row) : nullptr;
}

void Remote::ServerProfileModel::upsert(const ServerProfile &profile)
{
    const auto it = std::find_if(m_profiles.begin(), m_profiles.end(), [&profile](const ServerProfile &candidate)
    {
        return candidate.id == profile.id;
    });
    if (it != m_profiles.end())
    {
        const int row = static_cast<int>(std::distance(m_profiles.begin(), it));
        *it = profile;
        const QModelIndex changed = index(row, 0);
        emit dataChanged(changed, changed);
        return;
    }
    const int row = m_profiles.size();
    beginInsertRows({}, row, row);
    m_profiles.append(profile);
    endInsertRows();
}

Remote::ServerProfileRepository::ServerProfileRepository(QSettings *settings)
    : m_ownedSettings {settings ? nullptr : std::make_unique<QSettings>(QSettings::IniFormat, QSettings::UserScope,
        u"qbitra"_s, u"RemoteGUI"_s)}
    , m_settings {settings ? settings : m_ownedSettings.get()}
{
    reload();
}

QList<Remote::ServerProfile> Remote::ServerProfileRepository::profiles() const
{
    QList<ServerProfile> result = m_profiles;
    for (ServerProfile &profile : result)
    {
        profile.isDefault = !profile.id.isEmpty() && (profile.id == m_defaultId);
        profile.repositoryBaseline.reset();
        profile.repositoryBaseline = std::make_shared<ServerProfile>(profile);
    }
    return result;
}

std::optional<Remote::ServerProfile> Remote::ServerProfileRepository::profile(const QString &id) const
{
    const auto it = std::find_if(m_profiles.cbegin(), m_profiles.cend(), [&id](const ServerProfile &profile)
    {
        return profile.id == id;
    });
    if (it == m_profiles.cend())
        return std::nullopt;
    ServerProfile result = *it;
    result.isDefault = !result.id.isEmpty() && (result.id == m_defaultId);
    result.repositoryBaseline.reset();
    result.repositoryBaseline = std::make_shared<ServerProfile>(result);
    return result;
}

bool Remote::ServerProfileRepository::saveProfile(ServerProfile &profile, const QString &secret, QString *error)
{
    if (!isValidServerProfile(profile, error))
        return false;
    if (profile.id.isEmpty())
        profile.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (profile.credentialReference.isEmpty())
        profile.credentialReference = profile.id;

    const auto repositoryLock = lock(error);
    if (!repositoryLock)
        return false;
    QList<ServerProfile> updatedProfiles;
    QString newDefaultId;
    QString newRecentId;
    m_loadError.clear();
    if (!readProfiles(updatedProfiles, newDefaultId, newRecentId, &m_loadError))
    {
        setError(error, m_loadError);
        return false;
    }

    const auto original = profile.repositoryBaseline ? std::optional<ServerProfile>(*profile.repositoryBaseline) : this->profile(profile.id);
    const auto it = std::find_if(updatedProfiles.begin(), updatedProfiles.end(), [&profile](const ServerProfile &candidate)
    {
        return candidate.id == profile.id;
    });
    if (original && (it == updatedProfiles.end()))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile", "The selected server no longer exists."));
        return false;
    }
    if (!original && (it != updatedProfiles.end()))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "The selected server changed in another Qbitra instance. Reload the server list and try again."));
        return false;
    }
    const std::optional<ServerProfile> existing = (it == updatedProfiles.end()) ? std::nullopt : std::optional<ServerProfile>(*it);
    ServerProfile merged = profile;
    if (original)
    {
        merged = *existing;
        // Only apply the caller's edits; unchanged fields may have newer values on disk.
        const auto merge = []<typename T>(T &destination, const T &submitted, const T &baseline) -> void
        {
            if (submitted != baseline)
                destination = submitted;
        };
        merge(merged.name, profile.name, original->name);
        merge(merged.host, profile.host, original->host);
        merge(merged.port, profile.port, original->port);
        merge(merged.https, profile.https, original->https);
        merge(merged.username, profile.username, original->username);
        merge(merged.authentication, profile.authentication, original->authentication);
        merge(merged.credentialReference, profile.credentialReference, original->credentialReference);
        merge(merged.webUiPath, profile.webUiPath, original->webUiPath);
        merge(merged.note, profile.note, original->note);
        merge(merged.rememberCredentials, profile.rememberCredentials, original->rememberCredentials);
        merge(merged.autoReconnect, profile.autoReconnect, original->autoReconnect);
        merge(merged.autoConnectOnStartup, profile.autoConnectOnStartup, original->autoConnectOnStartup);
    }
    if (!isValidServerProfile(merged, error))
        return false;
    merged.configurationError.clear();
    merged.repositoryValues.clear();
    if (!secret.isEmpty() && !hasSameCredentialIdentity(merged, profile))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "The selected server changed in another Qbitra instance. Reload the server list and try again."));
        return false;
    }
    const bool updateCredential = merged.rememberCredentials && !secret.isEmpty();
    const bool clearCredential = existing && existing->rememberCredentials
        && ((!merged.rememberCredentials) || (existing->credentialReference != merged.credentialReference)
            || (!updateCredential && !hasSameCredentialIdentity(*existing, merged)));
    if (original && existing && (updateCredential || clearCredential)
        && (original->credentialRevision != existing->credentialRevision))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "The selected server changed in another Qbitra instance. Reload the server list and try again."));
        return false;
    }
    if (updateCredential || clearCredential)
        merged.credentialRevision = QUuid::createUuid().toString(QUuid::WithoutBraces);
    merged.repositoryBaseline.reset();
    if (!original || (profile.isDefault != original->isDefault))
    {
        if (profile.isDefault)
            newDefaultId = profile.id;
        else if (newDefaultId == profile.id)
            newDefaultId.clear();
    }
    if (it == updatedProfiles.end())
        updatedProfiles.append(merged);
    else
        *it = merged;

    // Lock order: repository, credential store, then the short settings-file commit.
    // Rollback is complete before releasing the repository lock.
    CredentialTransaction credentials;
    if (updateCredential && !credentials.set(merged.credentialReference,
        {.authentication = merged.authentication, .username = merged.username, .secret = secret}, error))
    {
        credentials.rollback(error);
        return false;
    }
    if (clearCredential && !credentials.remove(existing->credentialReference, error))
    {
        credentials.rollback(error);
        return false;
    }
    if (!writeProfiles(updatedProfiles, newDefaultId, newRecentId, error))
    {
        credentials.rollback(error);
        return false;
    }
    credentials.commit();
    m_profiles = std::move(updatedProfiles);
    m_defaultId = newDefaultId;
    m_recentId = newRecentId;
    profile = *this->profile(merged.id);
    return true;
}

bool Remote::ServerProfileRepository::removeProfile(const QString &id, QString *error)
{
    const auto repositoryLock = lock(error);
    if (!repositoryLock)
        return false;
    QList<ServerProfile> updatedProfiles;
    QString newDefaultId;
    QString newRecentId;
    if (!readProfiles(updatedProfiles, newDefaultId, newRecentId, error))
        return false;
    const auto it = std::find_if(updatedProfiles.cbegin(), updatedProfiles.cend(), [&id](const ServerProfile &profile)
    {
        return profile.id == id;
    });
    const std::optional<ServerProfile> existing = (it == updatedProfiles.cend()) ? std::nullopt : std::optional<ServerProfile>(*it);
    updatedProfiles.erase(std::remove_if(updatedProfiles.begin(), updatedProfiles.end(), [&id](const ServerProfile &profile)
    {
        return profile.id == id;
    }), updatedProfiles.end());
    if (newDefaultId == id)
        newDefaultId = updatedProfiles.isEmpty() ? QString() : updatedProfiles.first().id;
    if (newRecentId == id)
        newRecentId.clear();
    CredentialTransaction credentials;
    if ((existing && existing->rememberCredentials && !credentials.remove(existing->credentialReference, error))
        || (existing && !writeProfiles(updatedProfiles, newDefaultId, newRecentId, error)))
    {
        credentials.rollback(error);
        return false;
    }
    credentials.commit();
    m_profiles = std::move(updatedProfiles);
    m_defaultId = newDefaultId;
    m_recentId = newRecentId;
    return true;
}

bool Remote::ServerProfileRepository::setDefaultProfile(const QString &id, QString *error)
{
    return writeProfileId(u"DefaultProfileId"_s, id, error);
}

QString Remote::ServerProfileRepository::defaultProfileId() const
{
    return m_defaultId;
}

QString Remote::ServerProfileRepository::recentProfileId() const
{
    return m_recentId;
}

bool Remote::ServerProfileRepository::setRecentProfileId(const QString &id, QString *error)
{
    return writeProfileId(u"RecentProfileId"_s, id, error);
}

bool Remote::ServerProfileRepository::hasStoredCredential(const QString &id) const
{
    const auto value = profile(id);
    if (!value || !value->rememberCredentials)
        return false;
    QString error;
    return CredentialStore::get(value->credentialReference, &error).has_value();
}

bool Remote::ServerProfileRepository::rememberCredential(const ServerProfile &expectedProfile,
    const StoredCredential &credential, QString *error)
{
    return updateCredential(expectedProfile, &credential, error);
}

bool Remote::ServerProfileRepository::discardCredential(const ServerProfile &expectedProfile, QString *error)
{
    return updateCredential(expectedProfile, nullptr, error);
}

bool Remote::ServerProfileRepository::updateCredential(const ServerProfile &expectedProfile,
    const StoredCredential *credential, QString *error)
{
    const auto repositoryLock = lock(error);
    if (!repositoryLock)
        return false;
    QList<ServerProfile> profiles;
    QString defaultId;
    QString recentId;
    if (!readProfiles(profiles, defaultId, recentId, error))
        return false;
    const auto it = std::find_if(profiles.begin(), profiles.end(), [&expectedProfile](const ServerProfile &profile)
    {
        return profile.id == expectedProfile.id;
    });
    if ((it == profiles.end()) || !hasSameCredentialIdentity(*it, expectedProfile)
        || (it->credentialReference != expectedProfile.credentialReference)
        || (it->rememberCredentials != expectedProfile.rememberCredentials)
        || (it->credentialRevision != expectedProfile.credentialRevision))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "The selected server changed in another Qbitra instance. Reload the server list and try again."));
        return false;
    }
    if (credential && ((credential->authentication != it->authentication)
        || ((it->authentication == Authentication::UsernamePassword) && (credential->username != it->username))))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "The credential does not match the selected server."));
        return false;
    }
    if (it->rememberCredentials && CredentialStore::isAvailable())
    {
        CredentialTransaction credentials;
        if (!(credential ? credentials.set(it->credentialReference, *credential, error)
            : credentials.remove(it->credentialReference, error)))
        {
            credentials.rollback(error);
            return false;
        }
        it->credentialRevision = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!writeProfiles(profiles, defaultId, recentId, error))
        {
            credentials.rollback(error);
            return false;
        }
        credentials.commit();
    }
    m_profiles = std::move(profiles);
    m_defaultId = defaultId;
    m_recentId = recentId;
    return true;
}

bool Remote::ServerProfileRepository::reload(QString *error)
{
    m_loadError.clear();
    const auto repositoryLock = lock(&m_loadError);
    if (!repositoryLock)
    {
        setError(error, m_loadError);
        return false;
    }
    QList<ServerProfile> profiles;
    QString defaultId;
    QString recentId;
    if (readProfiles(profiles, defaultId, recentId, &m_loadError))
    {
        m_profiles = std::move(profiles);
        m_defaultId = defaultId;
        m_recentId = recentId;
        return true;
    }
    setError(error, m_loadError);
    return false;
}

QString Remote::ServerProfileRepository::loadError() const
{
    return m_loadError;
}

QString Remote::ServerProfileRepository::configurationError() const
{
    for (const auto &profile : m_profiles)
        if (!profile.configurationError.isEmpty())
            return profile.configurationError;
    return {};
}

std::unique_ptr<QLockFile> Remote::ServerProfileRepository::lock(QString *error) const
{
    if (m_settings->format() != QSettings::IniFormat)
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "Server profiles require file-based INI settings."));
        return nullptr;
    }
    const QFileInfo fileInfo(m_settings->fileName());
    if (!QDir().mkpath(fileInfo.absolutePath()))
    {
        setFileError(error, fileInfo.absoluteFilePath(), QCoreApplication::translate("Remote::ServerProfile",
            "Cannot create the settings folder."));
        return nullptr;
    }
    QString path = fileInfo.canonicalFilePath();
    if (path.isEmpty())
        path = fileInfo.absoluteFilePath();
    auto repositoryLock = std::make_unique<QLockFile>(path + u".qbitra-profiles.lock"_s);
    // A live writer must not be declared stale during a slow credential-store call.
    repositoryLock->setStaleLockTime(0);
    if (!repositoryLock->tryLock(5000))
    {
        setFileError(error, path, QCoreApplication::translate("Remote::ServerProfile",
            "Cannot lock the server profiles. Try again after the other Qbitra instance has finished saving."));
        return nullptr;
    }
    return repositoryLock;
}

bool Remote::ServerProfileRepository::readProfiles(QList<ServerProfile> &profiles, QString &defaultId,
    QString &recentId, QString *error) const
{
    // A directory in place of the store is not an empty configuration. Check
    // before QSettings can flush a cached snapshot over the inaccessible path.
    const QFileInfo source(m_settings->fileName());
    if (source.exists() && !source.isFile())
    {
        setFileError(error, source.filePath(), QCoreApplication::translate("Remote::ServerProfile",
            "The settings path is not a regular file."));
        return false;
    }
    // Flush unrelated pending keys without inheriting the caller's sticky error.
    QSettings current(m_settings->fileName(), m_settings->format());
    if (!syncProfileSettings(current, error))
        return false;
    // Parse a unique snapshot so QSettings' process-wide cache cannot hide a
    // same-size update committed by another process within one timestamp tick.
    QTemporaryFile copy;
    if (!copySettingsFile(m_settings->fileName(), copy, error))
        return false;
    QSettings settings(copy.fileName(), QSettings::IniFormat);
    if (!syncProfileSettings(settings, error))
        return false;
    settings.beginGroup(m_settings->group());
    settings.beginGroup(QLatin1String(settingsGroup));
    // QSettings treats a missing or non-numeric array size as zero. That
    // cannot establish that no profiles exist when entry keys remain on disk.
    settings.beginGroup(u"Profiles"_s);
    const QStringList entries = settings.childGroups();
    bool validSize = true;
    const qlonglong declaredSize = settings.contains(u"size"_s)
        ? settings.value(u"size"_s).toLongLong(&validSize) : 0;
    const bool invalidArray = !validSize || declaredSize < 0 || declaredSize != entries.size()
        || (!settings.contains(u"size"_s) && !settings.allKeys().isEmpty());
    settings.endGroup();
    if (invalidArray)
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile",
            "The saved connection list is invalid. Check the profile storage before retrying."));
        return false;
    }
    const int size = settings.beginReadArray(u"Profiles"_s);
    profiles.clear();
    profiles.reserve(size);
    for (int index = 0; index < size; ++index)
    {
        settings.setArrayIndex(index);
        ServerProfile profile;
        profile.id = settings.value(u"Id"_s).toString();
        profile.name = settings.value(u"Name"_s).toString();
        profile.host = settings.value(u"Host"_s).toString();
        bool validPort = false;
        const qlonglong port = settings.value(u"Port"_s, 8080).toLongLong(&validPort);
        if (!validPort || (port < 1) || (port > 65535))
        {
            // One corrupted entry must not fail the whole store or hide the
            // healthy profiles beside it.
            profile.configurationError = QCoreApplication::translate("Remote::ServerProfile",
                "The saved connection port must be a number from 1 to 65535.");
            profile.port = 0;
        }
        else
        {
            profile.port = static_cast<quint16>(port);
        }
        profile.https = settings.value(u"Https"_s, false).toBool();
        profile.username = settings.value(u"Username"_s).toString();
        const QString authentication = settings.value(u"Authentication"_s).toString();
        profile.authentication = authenticationFromKey(authentication);
        if (settings.contains(u"Authentication"_s) && authentication != u"apiKey" && authentication != u"usernamePassword")
            profile.configurationError = QCoreApplication::translate("Remote::ServerProfile",
                "The saved authentication method is invalid. Check the saved connection before connecting.");
        profile.credentialReference = settings.value(u"CredentialReference"_s).toString();
        if (profile.credentialReference.isEmpty())
            profile.credentialReference = profile.id;
        profile.webUiPath = settings.value(u"WebUiPath"_s).toString();
        profile.note = settings.value(u"Note"_s).toString();
        profile.rememberCredentials = settings.value(u"RememberCredentials"_s, true).toBool();
        profile.autoReconnect = settings.value(u"AutoReconnect"_s, true).toBool();
        profile.autoConnectOnStartup = settings.value(u"AutoConnectOnStartup"_s, false).toBool();
        profile.credentialRevision = settings.value(u"CredentialRevision"_s).toString();
        if (profile.id.trimmed().isEmpty() || profile.id != profile.id.trimmed()
            || profile.id.contains(QChar::LineFeed) || profile.id.contains(QChar::CarriageReturn)
            || profile.id.contains(QChar::Null))
            profile.configurationError = QCoreApplication::translate("Remote::ServerProfile",
                "The saved connection has no valid identity and cannot be used until it is repaired.");
        QString validationError;
        if (!isValidServerProfile(profile, &validationError) && profile.configurationError.isEmpty())
            profile.configurationError = validationError;
        for (const auto &key : settings.allKeys())
            profile.repositoryValues.insert(key, settings.value(key));
        profiles.append(profile);
    }
    // 重复身份的所有条目都不可连接，不能由读取顺序替用户选择端点。
    for (auto &profile : profiles)
    {
        if (!profile.id.isEmpty() && std::count_if(profiles.cbegin(), profiles.cend(),
            [&profile](const ServerProfile &other) { return other.id == profile.id; }) > 1)
            profile.configurationError = QCoreApplication::translate("Remote::ServerProfile",
                "The saved connection identity is duplicated. Check the saved profiles before connecting.");
        if (profile.configurationError.isEmpty())
            profile.repositoryValues.clear();
    }
    settings.endArray();
    defaultId = settings.value(u"DefaultProfileId"_s).toString();
    recentId = settings.value(u"RecentProfileId"_s).toString();
    const auto contains = [&profiles](const QString &id) -> bool
    {
        return std::any_of(profiles.cbegin(), profiles.cend(), [&id](const ServerProfile &profile)
        {
            return profile.id == id;
        });
    };
    if (!contains(defaultId))
        defaultId.clear();
    if (!contains(recentId))
        recentId.clear();
    return true;
}

bool Remote::ServerProfileRepository::writeProfiles(const QList<ServerProfile> &profiles, const QString &defaultId,
    const QString &recentId, QString *error)
{
    const QString path = m_settings->fileName();
    // Cooperate with unrelated QSettings writers while preserving their latest keys.
    QLockFile settingsLock(path + u".lock"_s);
    settingsLock.setStaleLockTime(0);
    if (!settingsLock.tryLock(5000))
    {
        setFileError(error, path, QCoreApplication::translate("Remote::ServerProfile",
            "Cannot lock the settings file."));
        return false;
    }
    const QDateTime previousModified = QFileInfo(path).lastModified();
    const QTemporaryDir staging;
    if (!staging.isValid())
    {
        setFileError(error, path, staging.errorString());
        return false;
    }
    QFile copy(staging.filePath(u"profiles.ini"_s));
    if (!copySettingsFile(path, copy, error))
        return false;
    // Failed writes stay in this disposable cache, never in the caller's QSettings.
    QSettings settings(copy.fileName(), QSettings::IniFormat);
    settings.beginGroup(m_settings->group());
    settings.beginGroup(QLatin1String(settingsGroup));
    settings.remove(u"Profiles"_s);
    settings.beginWriteArray(u"Profiles"_s, profiles.size());
    for (qsizetype index = 0; index < profiles.size(); ++index)
    {
        const ServerProfile &profile = profiles.at(index);
        settings.setArrayIndex(static_cast<int>(index));
        if (!profile.configurationError.isEmpty())
        {
            // Reading never repairs a damaged entry, including an invalid raw
            // port or absent ID. Unrelated successful connections may save the
            // recent ID but must keep these original keys and values intact.
            for (auto it = profile.repositoryValues.cbegin(); it != profile.repositoryValues.cend(); ++it)
                settings.setValue(it.key(), it.value());
            continue;
        }
        settings.setValue(u"Id"_s, profile.id);
        settings.setValue(u"Name"_s, profile.name);
        settings.setValue(u"Host"_s, profile.host);
        settings.setValue(u"Port"_s, profile.port);
        settings.setValue(u"Https"_s, profile.https);
        settings.setValue(u"Username"_s, profile.username);
        settings.setValue(u"Authentication"_s, authenticationKey(profile.authentication));
        settings.setValue(u"CredentialReference"_s, profile.credentialReference);
        settings.setValue(u"WebUiPath"_s, profile.webUiPath);
        settings.setValue(u"Note"_s, profile.note);
        settings.setValue(u"RememberCredentials"_s, profile.rememberCredentials);
        settings.setValue(u"AutoReconnect"_s, profile.autoReconnect);
        settings.setValue(u"AutoConnectOnStartup"_s, profile.autoConnectOnStartup);
        settings.setValue(u"CredentialRevision"_s, profile.credentialRevision);
    }
    settings.endArray();
    settings.setValue(u"DefaultProfileId"_s, defaultId);
    settings.setValue(u"RecentProfileId"_s, recentId);
    if (!syncProfileSettings(settings, error))
        return false;
    QFile input(copy.fileName());
    if (!input.open(QIODevice::ReadOnly))
    {
        setFileError(error, path, input.errorString());
        return false;
    }
    const QByteArray data = input.readAll();
    QSaveFile output(path);
    if ((input.error() != QFileDevice::NoError) || !output.open(QIODevice::WriteOnly)
        || (output.write(data) != data.size()))
    {
        setFileError(error, path, input.error() == QFileDevice::NoError ? output.errorString() : input.errorString());
        return false;
    }
    // Keep the shared QSettings cache invalidated even for same-size rapid updates.
    QDateTime modified = QDateTime::currentDateTimeUtc();
    if (modified == previousModified)
        modified = modified.addMSecs(1);
    if (!output.setFileTime(modified, QFileDevice::FileModificationTime) || !output.commit())
    {
        setFileError(error, path, output.errorString());
        return false;
    }
    return true;
}

bool Remote::ServerProfileRepository::writeProfileId(const QString &key, const QString &id, QString *error)
{
    const auto repositoryLock = lock(error);
    if (!repositoryLock)
        return false;
    QList<ServerProfile> profiles;
    QString defaultId;
    QString recentId;
    if (!readProfiles(profiles, defaultId, recentId, error))
        return false;
    if (!id.isEmpty() && std::none_of(profiles.cbegin(), profiles.cend(), [&id](const ServerProfile &profile)
        {
            return profile.id == id;
        }))
    {
        setError(error, QCoreApplication::translate("Remote::ServerProfile", "The selected server no longer exists."));
        return false;
    }
    QString &value = (key == u"DefaultProfileId") ? defaultId : recentId;
    if (value != id)
    {
        value = id;
        if (!writeProfiles(profiles, defaultId, recentId, error))
            return false;
    }
    m_profiles = std::move(profiles);
    m_defaultId = defaultId;
    m_recentId = recentId;
    return true;
}
