// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "sharingpreferences.h"

#include <cmath>
#include <limits>

#include <QSet>

using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr int maxEditableSeedingMinutes = 9999999;

    bool readableInteger(const QJsonValue &value)
    {
        return value.isDouble() && (value.toDouble() >= (std::numeric_limits<int>::min)())
            && (value.toDouble() <= (std::numeric_limits<int>::max)())
            && (std::floor(value.toDouble()) == value.toDouble());
    }

    bool consistentLimit(const QJsonValue &enabled, const QJsonValue &value)
    {
        if (!enabled.isBool() || !value.isDouble() || !std::isfinite(value.toDouble()))
            return false;
        return enabled.toBool() ? (value.toDouble() >= 0) : (value.toDouble() == -1);
    }

    std::optional<Remote::SharingPreferences::TimeLimit> timeLimit(const QJsonObject &preferences,
        const QString &enabledKey, const QString &valueKey)
    {
        const QJsonValue enabled = preferences.value(enabledKey);
        const QJsonValue value = preferences.value(valueKey);
        if (!readableInteger(value) || !consistentLimit(enabled, value))
            return std::nullopt;
        return Remote::SharingPreferences::TimeLimit {enabled.toBool(), value.toInt()};
    }
}

bool Remote::SharingPreferences::RatioLimit::isEditable() const
{
    if (!enabled)
        return value == -1;
    if (!std::isfinite(value) || (value < 0) || (value > (std::numeric_limits<int>::max)()))
        return false;
    bool parsed = false;
    const double rounded = QString::number(value, 'f', 2).toDouble(&parsed);
    return parsed && (rounded == value);
}

bool Remote::SharingPreferences::TimeLimit::isEditable() const
{
    return enabled ? ((minutes >= 0) && (minutes <= maxEditableSeedingMinutes)) : (minutes == -1);
}

Remote::SharingPreferences Remote::SharingPreferences::fromJson(const QJsonObject &preferences)
{
    SharingPreferences result;
    for (const QString &key : {u"max_ratio_enabled"_s, u"max_ratio"_s,
        u"max_seeding_time_enabled"_s, u"max_seeding_time"_s,
        u"max_inactive_seeding_time_enabled"_s, u"max_inactive_seeding_time"_s,
        u"max_ratio_act"_s, u"share_limits_mode"_s})
    {
        if (preferences.contains(key))
            result.raw.insert(key, preferences.value(key));
    }

    const QJsonValue ratioEnabled = preferences.value(u"max_ratio_enabled"_s);
    const QJsonValue ratio = preferences.value(u"max_ratio"_s);
    if (consistentLimit(ratioEnabled, ratio))
        result.ratio = RatioLimit {ratioEnabled.toBool(), ratio.toDouble()};
    result.seedingTime = timeLimit(preferences, u"max_seeding_time_enabled"_s, u"max_seeding_time"_s);
    result.inactiveSeedingTime = timeLimit(preferences, u"max_inactive_seeding_time_enabled"_s, u"max_inactive_seeding_time"_s);

    const QJsonValue action = preferences.value(u"max_ratio_act"_s);
    if (readableInteger(action) && (action.toInt() >= 0) && (action.toInt() <= 3))
        result.action = static_cast<Action>(action.toInt());
    const QJsonValue mode = preferences.value(u"share_limits_mode"_s);
    if (mode.isString() && (mode.toString() == u"MatchAny"))
        result.mode = Mode::MatchAny;
    else if (mode.isString() && (mode.toString() == u"MatchAll"))
        result.mode = Mode::MatchAll;
    return result;
}

bool Remote::SharingPreferences::isValidPatch(const QJsonObject &patch)
{
    if (patch.isEmpty())
        return false;

    const QSet<QString> supported {u"max_ratio_enabled"_s, u"max_ratio"_s,
        u"max_seeding_time_enabled"_s, u"max_seeding_time"_s,
        u"max_inactive_seeding_time_enabled"_s, u"max_inactive_seeding_time"_s,
        u"max_ratio_act"_s, u"share_limits_mode"_s};
    for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
    {
        if (!supported.contains(it.key()))
            return false;
    }

    const auto validPair = [&patch](const QString &enabledKey, const QString &valueKey, const bool ratio)
    {
        const QJsonValue enabled = patch.value(enabledKey);
        const QJsonValue value = patch.value(valueKey);
        if (!enabled.isBool() || !value.isDouble())
            return false;
        const bool on = enabled.toBool();
        if (!on && (value.toDouble() != -1))
            return false;
        if (on && ratio)
            return SharingPreferences::RatioLimit {true, value.toDouble()}.isEditable();
        if (on && !ratio)
            return std::isfinite(value.toDouble()) && (value.toDouble() >= 0)
                && (value.toDouble() <= maxEditableSeedingMinutes)
                && (std::floor(value.toDouble()) == value.toDouble());
        return !ratio || (value.toDouble() == -1);
    };

    const bool hasRatio = patch.contains(u"max_ratio_enabled"_s) || patch.contains(u"max_ratio"_s);
    const bool hasTime = patch.contains(u"max_seeding_time_enabled"_s) || patch.contains(u"max_seeding_time"_s);
    const bool hasInactiveTime = patch.contains(u"max_inactive_seeding_time_enabled"_s)
        || patch.contains(u"max_inactive_seeding_time"_s);
    if (hasRatio && (!patch.contains(u"max_ratio_enabled"_s) || !patch.contains(u"max_ratio"_s)
        || !validPair(u"max_ratio_enabled"_s, u"max_ratio"_s, true)))
    {
        return false;
    }
    if (hasTime && (!patch.contains(u"max_seeding_time_enabled"_s) || !patch.contains(u"max_seeding_time"_s)
        || !validPair(u"max_seeding_time_enabled"_s, u"max_seeding_time"_s, false)))
    {
        return false;
    }
    if (hasInactiveTime && (!patch.contains(u"max_inactive_seeding_time_enabled"_s)
        || !patch.contains(u"max_inactive_seeding_time"_s)
        || !validPair(u"max_inactive_seeding_time_enabled"_s, u"max_inactive_seeding_time"_s, false)))
    {
        return false;
    }
    const bool hasAction = patch.contains(u"max_ratio_act"_s);
    const QJsonValue action = patch.value(u"max_ratio_act"_s);
    if (hasAction && (!readableInteger(action) || (action.toInt() < 0) || (action.toInt() > 3)))
        return false;
    const bool hasMode = patch.contains(u"share_limits_mode"_s);
    const QJsonValue mode = patch.value(u"share_limits_mode"_s);
    if (hasMode && (!mode.isString() || ((mode.toString() != u"MatchAny") && (mode.toString() != u"MatchAll"))))
        return false;
    return hasRatio || hasTime || hasInactiveTime || hasAction || hasMode;
}
