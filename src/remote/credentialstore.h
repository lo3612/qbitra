// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
#pragma once

#include <optional>

#include <QString>

#include "serverprofiles.h"

namespace Remote
{
    struct StoredCredential
    {
        Authentication authentication = Authentication::UsernamePassword;
        QString username;
        QString secret;
    };

    class CredentialStore final
    {
    public:
        static bool isAvailable();
        static QString unavailableReason();
        static std::optional<StoredCredential> get(const QString &credentialReference, QString *error = nullptr);
        static bool set(const QString &credentialReference, const StoredCredential &credential, QString *error = nullptr);
        static bool remove(const QString &profileId, QString *error = nullptr);
    };
}
