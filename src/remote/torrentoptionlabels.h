// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QString>
#include <QStringView>

namespace Remote
{
    QString contentLayoutText(QStringView key);
    QString stopConditionText(QStringView key);
} // namespace Remote
