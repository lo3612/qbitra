// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-FileCopyrightText: Copyright (C) 2023-2024 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-License-Identifier: GPL-2.0-or-later
// Upstream authorship retained from src/gui/trackerlist/trackerlistmodel.h:
// Copyright (C) 2023-2024  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>

#pragma once

// Shared official column contract; independent of torrent execution and storage.
struct TrackerListColumns
{
    enum TrackerListColumn
    {
        COL_URL,
        COL_TIER,
        COL_PROTOCOL,
        COL_STATUS,
        COL_PEERS,
        COL_SEEDS,
        COL_LEECHES,
        COL_TIMES_DOWNLOADED,
        COL_MSG,
        COL_NEXT_ANNOUNCE,
        COL_MIN_ANNOUNCE,
        COL_COUNT
    };
};
