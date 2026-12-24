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
        void setConnectionArea(QWidget *area);
        QSize minimumSizeHint() const override;

    protected:
        void resizeEvent(QResizeEvent *event) override;
        void changeEvent(QEvent *event) override;

    private:
        void refresh();
        void updateAdaptiveLayout();
        int layoutOverhead() const;
        QWidget *m_connectionArea = nullptr;
        QString m_currentDownload;
        QString m_currentUpload;
        QString m_fullDownload;
        QString m_fullUpload;
        int m_downloadMinimum = 0;
        int m_uploadMinimum = 0;
        int m_downloadPreferred = 0;
        int m_uploadPreferred = 0;
        bool m_showFreeSpace = false;
        bool m_showExternalIP = false;
        Connection *m_connection;
        // Advance the current connection's request floor with every valid snapshot.
        quint64 m_preferencesRequest = 0;
        bool m_dhtEnabled = true;
    };
}
