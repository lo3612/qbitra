// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>
namespace Remote
{
    struct ServerPreferenceSpec { QString key; QString label; QJsonValue::Type type; };
    const QList<ServerPreferenceSpec> &serverPreferenceSpecs();
    bool validServerPreference(const QString &key, const QJsonValue &value);
}

