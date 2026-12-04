// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QJsonObject>

namespace Remote
{
    struct ConnectionPreferences
    {
        int maxConnections = -1;
        int maxConnectionsPerTorrent = -1;
        int maxUploads = -1;
        int maxUploadsPerTorrent = -1;

        // Preserve noncanonical server integers for read-only display. Upstream
        // setters normalize zero and every negative value to -1 (unlimited).
        static std::optional<ConnectionPreferences> fromJson(const QJsonObject &preferences);
        bool isEditable() const;
        static bool isValidPatch(const QJsonObject &patch);
        QJsonObject changedFields(const ConnectionPreferences &desired) const;
    };
}
