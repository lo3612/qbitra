// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QList>
#include <QString>

#include "apiprofile.h"

namespace Remote
{
    struct APICapabilityEntry
    {
        QString category;
        QString name;
        QString icon;
        QString requirement;
        QString description;
        std::optional<Operation> operation;
        std::optional<Feature> feature;
        // An additional gate for legacy profiles; requiredFamily can restrict the entire entry.
        std::optional<LegacyFeature> legacyFeature = std::nullopt;
        std::optional<APIFamily> requiredFamily = std::nullopt;
    };

    QList<APICapabilityEntry> serverCapabilityCatalog();

    enum class APIEndpointUsage
    {
        UserFacing,
        Internal,
        DeclaredOnly
    };

    struct APIEndpointEntry
    {
        Operation operation;
        QString category;
        QString name;
        QString requirement;
        QString description;
        APIEndpointUsage usage;
    };

    QList<APIEndpointEntry> apiEndpointCatalog();
    QList<APICapabilityEntry> apiParameterCatalog();
}
