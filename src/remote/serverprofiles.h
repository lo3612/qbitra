// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>
#include <optional>

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QSettings>
#include <QString>
#include <QVariant>

class QLockFile;

namespace Remote
{
    enum class Authentication
    {
        UsernamePassword,
        ApiKey
    };

    struct ServerProfile
    {
        QString id;
        QString name;
        QString host;
        quint16 port = 8080;
        bool https = false;
        QString username;
        Authentication authentication = Authentication::UsernamePassword;
        QString credentialReference;
        QString webUiPath;
        QString note;
        bool rememberCredentials = true;
        bool autoReconnect = true;
        bool autoConnectOnStartup = false;
        // This is a view-level convenience. The repository persists the default ID.
        bool isDefault = false;
        // Repository metadata: detect stale credential callbacks and preserve edit baselines.
        QString credentialRevision;
        // Transient read validation; never persisted or used to repair user data.
        QString configurationError;
        // Keep damaged entries verbatim when a healthy profile records recent use.
        QVariantMap repositoryValues;
        std::shared_ptr<const ServerProfile> repositoryBaseline;
    };

    struct StoredCredential;

    enum class ServerProfileField
    {
        None,
        Name,
        Host,
        WebUiPath,
        Username
    };

    bool isValidServerProfile(const ServerProfile &profile, QString *error = nullptr,
                              ServerProfileField *invalidField = nullptr);
    bool hasSameCredentialIdentity(const ServerProfile &first, const ServerProfile &second);
    QString serverProfileEndpoint(const ServerProfile &profile);

    class ServerProfileModel final : public QAbstractListModel
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ServerProfileModel)

    public:
        enum Role
        {
            IdRole = Qt::UserRole + 1,
            NameRole,
            EndpointRole,
            IdentityHintRole,
            DefaultRole = Qt::UserRole + 5
        };
        Q_ENUM(Role)

        explicit ServerProfileModel(QObject *parent = nullptr);

        int rowCount(const QModelIndex &parent = {}) const override;
        QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
        QHash<int, QByteArray> roleNames() const override;

        void setProfiles(QList<ServerProfile> profiles);
        const ServerProfile *profileAt(int row) const;
        void upsert(const ServerProfile &profile);

    private:
        QList<ServerProfile> m_profiles;
    };

    class ServerProfileRepository final
    {
    public:
        explicit ServerProfileRepository(QSettings *settings = nullptr);

        QList<ServerProfile> profiles() const;
        std::optional<ServerProfile> profile(const QString &id) const;
        bool saveProfile(ServerProfile &profile, const QString &secret = {}, QString *error = nullptr);
        bool removeProfile(const QString &id, QString *error = nullptr);
        bool setDefaultProfile(const QString &id, QString *error = nullptr);
        QString defaultProfileId() const;
        QString recentProfileId() const;
        bool setRecentProfileId(const QString &id, QString *error = nullptr);
        bool hasStoredCredential(const QString &id) const;
        bool rememberCredential(const ServerProfile &expectedProfile, const StoredCredential &credential, QString *error = nullptr);
        bool discardCredential(const ServerProfile &expectedProfile, QString *error = nullptr);
        bool reload(QString *error = nullptr);
        QString loadError() const;
        QString configurationError() const;

    private:
        std::unique_ptr<QLockFile> lock(QString *error) const;
        bool readProfiles(QList<ServerProfile> &profiles, QString &defaultId, QString &recentId, QString *error) const;
        bool writeProfileId(const QString &key, const QString &id, QString *error);
        bool updateCredential(const ServerProfile &expectedProfile, const StoredCredential *credential, QString *error);
        bool writeProfiles(const QList<ServerProfile> &profiles, const QString &defaultId, const QString &recentId,
            QString *error = nullptr);
        std::unique_ptr<QSettings> m_ownedSettings;
        QSettings *m_settings = nullptr;
        QList<ServerProfile> m_profiles;
        QString m_defaultId;
        QString m_recentId;
        QString m_loadError;
    };
}
