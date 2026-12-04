// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QJsonObject>

namespace Remote
{
    struct SharingPreferences
    {
        struct RatioLimit
        {
            bool enabled;
            double value;

            bool isEditable() const;
        };

        struct TimeLimit
        {
            bool enabled;
            int minutes;

            bool isEditable() const;
        };

        enum class Action
        {
            Stop = 0,
            Remove = 1,
            EnableSuperSeeding = 2,
            RemoveWithContent = 3
        };

        enum class Mode
        {
            MatchAny,
            MatchAll
        };

        // Each field is independent; raw values preserve missing, malformed and
        // future values without substituting defaults or replaying preferences.
        QJsonObject raw;
        std::optional<RatioLimit> ratio = std::nullopt;
        std::optional<TimeLimit> seedingTime = std::nullopt;
        std::optional<TimeLimit> inactiveSeedingTime = std::nullopt;
        std::optional<Action> action = std::nullopt;
        std::optional<Mode> mode = std::nullopt;

        static SharingPreferences fromJson(const QJsonObject &preferences);
        static bool isValidPatch(const QJsonObject &patch);
    };
}
