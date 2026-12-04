// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QMap>
#include <QString>

#include "apiprofile.h"

namespace Remote
{
    enum class ResourceKind
    {
        JSONRead,
        JSONPost,
        BinaryRead,
        Command
    };

    std::optional<ResourceKind> resourceKind(Operation operation);
    bool validResourceParameters(Operation operation, const QMap<QString, QString> &parameters, const APIProfile &profile);
}
