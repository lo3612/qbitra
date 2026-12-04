// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-2.0-or-later
// Upstream authorship retained from src/gui/properties/peerlistwidget.h:
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>

#pragma once

// Shared column contract for the native and remote peer views.
struct PeerListColumnDefinitions
{
    enum PeerListColumns
    {
        COUNTRY,
        IP,
        PORT,
        CONNECTION,
        FLAGS,
        CLIENT,
        PEERID_CLIENT,
        PROGRESS,
        DOWN_SPEED,
        UP_SPEED,
        TOT_DOWN,
        TOT_UP,
        RELEVANCE,
        DOWNLOADING_PIECE,
        CONTRIBUTION,
        IP_HIDDEN,

        COL_COUNT
    };
};
