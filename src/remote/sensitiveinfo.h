// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QString>

class QUrl;

namespace Remote
{
    // Removes endpoint credentials and credential-like values from user-facing text.
    QString redactSensitiveInfo(const QString &text);
    // Returns a displayable endpoint without user info, fragment or credential query values.
    QString filteredEndpoint(const QUrl &url);
}
