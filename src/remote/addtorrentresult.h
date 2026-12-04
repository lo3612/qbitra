// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QMetaType>
#include <QStringList>

namespace Remote
{
    struct AddTorrentResult
    {
        enum class Disposition
        {
            Accepted,
            Unconfirmed
        };

        Disposition disposition = Disposition::Accepted;
        // Legacy responses only confirm at least one accepted source, not the entire batch.
        std::optional<int> successCount;
        std::optional<int> failureCount;
        std::optional<int> pendingCount;
        QStringList addedTorrentIDs;
    };
}

Q_DECLARE_METATYPE(Remote::AddTorrentResult)
