// SPDX-FileCopyrightText: Copyright (C) 2026 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2006-2012 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-2.0-or-later
// Column contract extracted from TorrentContentModelItem.
// Copyright (C) 2026 Vladimir Golovnev; 2006-2012 Christophe Dumez.
// The upstream OpenSSL linking exception is retained; see COPYING.

#pragma once

struct TorrentContentColumns
{
    enum TreeItemColumns
    {
        COL_NAME,
        COL_SIZE,
        COL_PROGRESS,
        COL_PRIO,
        COL_REMAINING,
        COL_AVAILABILITY,
        NB_COL
    };
};
