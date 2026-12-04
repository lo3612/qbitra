// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QNetworkRequest>
#include <QUrl>

namespace Remote
{
    // Preserves reverse-proxy path prefixes and sets matching Origin/Referer.
    // Authentication and request submission belong to the connection service.
    std::optional<QNetworkRequest> buildRequest(const QUrl &baseUrl, const QString &endpoint);
}
