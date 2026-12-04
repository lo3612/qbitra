// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612

#include "branding.h"

// Keep the resource linked when used from the static widgets library.
static void initializeBrandingResources()
{
    Q_INIT_RESOURCE(qbitra_branding);
}

QIcon Remote::applicationIcon()
{
    static const bool initialized = []
    {
        initializeBrandingResources();
        return true;
    }();
    Q_UNUSED(initialized);
    return QIcon(QStringLiteral(":/qbitra/branding/qbitra.svg"));
}
