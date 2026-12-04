// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QJsonObject>

namespace Remote
{
    struct SlowTorrentPreferences
    {
        bool dontCountSlowTorrents = false;
        int downloadRateThreshold = 0;
        int uploadRateThreshold = 0;
        int inactiveTimer = 1;

        // Rates are KiB/s; the timer is seconds. Preserve readable values outside
        // the original UI range, but never silently clamp them into a patch.
        static std::optional<SlowTorrentPreferences> fromJson(const QJsonObject &preferences);
        bool isEditable() const;
        QJsonObject changedFields(const SlowTorrentPreferences &desired) const;
    };

    struct QueuePreferences
    {
        bool queueingEnabled = false;
        int maxActiveDownloads = -1;
        int maxActiveUploads = -1;
        int maxActiveTorrents = -1;
        std::optional<SlowTorrentPreferences> slowTorrents;

        // Unknown or malformed server values never become editable defaults.
        static std::optional<QueuePreferences> fromJson(const QJsonObject &preferences);
        static bool isValidPatch(const QJsonObject &patch);
        QJsonObject changedFields(const QueuePreferences &desired) const;
    };
}
