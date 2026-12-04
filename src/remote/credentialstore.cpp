// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612

#include "credentialstore.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#ifdef _MSC_VER
#pragma comment(lib, "Advapi32.lib")
#endif
#endif

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString targetName(const QString &profileId)
    {
        return u"Qbitra/RemoteServer/"_s + profileId;
    }

    void setError(QString *error, const QString &message)
    {
        if (error)
            *error = message;
    }
}

bool Remote::CredentialStore::isAvailable()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

QString Remote::CredentialStore::unavailableReason()
{
#ifdef Q_OS_WIN
    return {};
#else
    return QCoreApplication::translate("Remote::CredentialStore", "Secure credential storage is not available on this platform.");
#endif
}

std::optional<Remote::StoredCredential> Remote::CredentialStore::get(const QString &profileId, QString *error)
{
    if (profileId.isEmpty())
    {
        setError(error, u"The credential reference is empty."_s);
        return std::nullopt;
    }
#ifdef Q_OS_WIN
    PCREDENTIALW nativeCredential = nullptr;
    if (!CredReadW(reinterpret_cast<LPCWSTR>(targetName(profileId).utf16()), CRED_TYPE_GENERIC, 0, &nativeCredential))
    {
        if (GetLastError() == ERROR_NOT_FOUND)
            return std::nullopt;
        setError(error, u"Windows Credential Manager could not read the saved credential."_s);
        return std::nullopt;
    }
    const QByteArray data(reinterpret_cast<const char *>(nativeCredential->CredentialBlob),
        static_cast<qsizetype>(nativeCredential->CredentialBlobSize));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    CredFree(nativeCredential);
    if ((parseError.error != QJsonParseError::NoError) || !document.isObject())
    {
        setError(error, u"The saved credential has an unsupported format."_s);
        return std::nullopt;
    }
    const QJsonObject payload = document.object();
    const QString type = payload.value(u"type"_s).toString();
    const QJsonValue username = payload.value(u"username"_s);
    const QJsonValue secret = payload.value(u"secret"_s);
    if (((type != u"userpass"_s) && (type != u"apikey"_s)) || !username.isString()
        || !secret.isString() || secret.toString().isEmpty())
    {
        setError(error, u"The saved credential has an unsupported format."_s);
        return std::nullopt;
    }
    return StoredCredential {
        .authentication = (type == u"apikey"_s) ? Authentication::ApiKey : Authentication::UsernamePassword,
        .username = username.toString(),
        .secret = secret.toString()
    };
#else
    setError(error, unavailableReason());
    return std::nullopt;
#endif
}

bool Remote::CredentialStore::set(const QString &profileId, const StoredCredential &credential, QString *error)
{
    if (profileId.isEmpty() || credential.secret.isEmpty() || credential.secret.contains(QChar::Null)
        || credential.username.contains(QChar::LineFeed) || credential.username.contains(QChar::CarriageReturn))
    {
        setError(error, u"A profile ID and non-empty credential are required."_s);
        return false;
    }
#ifdef Q_OS_WIN
    const QJsonObject object {
        {u"type"_s, (credential.authentication == Authentication::ApiKey) ? u"apikey"_s : u"userpass"_s},
        {u"username"_s, credential.username},
        {u"secret"_s, credential.secret}
    };
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (payload.size() > 2560)
    {
        setError(error, u"The credential is too large for Windows Credential Manager."_s);
        return false;
    }
    const QString target = targetName(profileId);
    CREDENTIALW nativeCredential {};
    nativeCredential.Type = CRED_TYPE_GENERIC;
    nativeCredential.TargetName = reinterpret_cast<LPWSTR>(const_cast<ushort *>(target.utf16()));
    nativeCredential.CredentialBlobSize = static_cast<DWORD>(payload.size());
    nativeCredential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(payload.constData()));
    nativeCredential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    nativeCredential.UserName = const_cast<LPWSTR>(L"Qbittorrent WebAPI");
    if (!CredWriteW(&nativeCredential, 0))
    {
        const DWORD code = GetLastError();
        setError(error, QCoreApplication::translate("Remote::CredentialStore",
            "Windows Credential Manager could not save the credential (error %1).").arg(code));
        return false;
    }
    return true;
#else
    Q_UNUSED(credential)
    setError(error, unavailableReason());
    return false;
#endif
}

bool Remote::CredentialStore::remove(const QString &profileId, QString *error)
{
    if (profileId.isEmpty())
        return true;
#ifdef Q_OS_WIN
    if (!CredDeleteW(reinterpret_cast<LPCWSTR>(targetName(profileId).utf16()), CRED_TYPE_GENERIC, 0)
        && (GetLastError() != ERROR_NOT_FOUND))
    {
        setError(error, u"Windows Credential Manager could not remove the saved credential."_s);
        return false;
    }
    return true;
#else
    Q_UNUSED(profileId)
    Q_UNUSED(error)
    return true;
#endif
}
