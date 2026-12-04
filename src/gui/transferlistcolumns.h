// SPDX-FileCopyrightText: Copyright (C) 2015-2025 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2010 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-2.0-or-later
// Upstream authorship retained from src/gui/transferlistmodel.h:
// Copyright (C) 2015-2025  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2010  Christophe Dumez <chris@qbittorrent.org>

#pragma once

#include <Qt>

// Shared presentation contract for local and remote task models.
struct TransferListColumns
{
    enum Column
    {
        TR_QUEUE_POSITION,
        TR_NAME,
        TR_SIZE,
        TR_TOTAL_SIZE,
        TR_PROGRESS,
        TR_STATUS,
        TR_SEEDS,
        TR_PEERS,
        TR_DLSPEED,
        TR_UPSPEED,
        TR_ETA,
        TR_RATIO,
        TR_POPULARITY,
        TR_CATEGORY,
        TR_TAGS,
        TR_ADD_DATE,
        TR_SEED_DATE,
        TR_TRACKER,
        TR_DLLIMIT,
        TR_UPLIMIT,
        TR_AMOUNT_DOWNLOADED,
        TR_AMOUNT_UPLOADED,
        TR_AMOUNT_DOWNLOADED_SESSION,
        TR_AMOUNT_UPLOADED_SESSION,
        TR_AMOUNT_LEFT,
        TR_TIME_ELAPSED,
        TR_SAVE_PATH,
        TR_COMPLETED,
        TR_RATIO_LIMIT,
        TR_SEEN_COMPLETE_DATE,
        TR_LAST_ACTIVITY,
        TR_AVAILABILITY,
        TR_DOWNLOAD_PATH,
        TR_INFOHASH_V1,
        TR_INFOHASH_V2,
        TR_REANNOUNCE,
        TR_PRIVATE,
        TR_CREATE_DATE,

        NB_COLUMNS
    };

    enum DataRole
    {
        UnderlyingDataRole = Qt::UserRole,
        AdditionalUnderlyingDataRole
    };
};
