// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include "gui/statusbarview.h"

class QJsonObject;

namespace Remote
{
    class Connection;

    class StatusBar final : public StatusBarView
    {
        Q_OBJECT

    public:
        explicit StatusBar(Connection *connection, QWidget *parent = nullptr);
        void setCommandReady(bool ready);
        void setInformationVisible(bool freeSpace, bool externalIP);
        void refreshFormattedValues();

    private:
        void refresh();
        Connection *m_connection;
        // Advance the current connection's request floor with every valid snapshot.
        quint64 m_preferencesRequest = 0;
        bool m_dhtEnabled = true;
    };
}
