// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "statusbar.h"

#include <QJsonObject>
#include <QLabel>
#include <QPushButton>

#include "connection.h"
#include "transferlistmodel.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

Remote::StatusBar::StatusBar(Connection *connection, QWidget *parent)
    : StatusBarView(parent)
    , m_connection {connection}
{
    setThemedIcon(m_dlSpeedLbl, u"downloading"_s);
    setThemedIcon(m_upSpeedLbl, u"upload"_s);
    connect(connection->store(), &SyncStore::changed, this, &StatusBar::refresh);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        m_dhtEnabled = true;
        m_preferencesRequest = (state == Connection::State::Connected) ? m_connection->readPreferences() : 0;
        refresh();
    });
    connect(connection, &Connection::preferencesReceived, this, [this](const quint64 id, const QJsonObject &preferences)
    {
        const QJsonValue dht = preferences.value(u"dht"_s);
        if ((m_connection->state() != Connection::State::Connected) || !m_preferencesRequest
            || (id < m_preferencesRequest) || !dht.isBool())
            return;
        m_preferencesRequest = id;
        m_dhtEnabled = dht.toBool();
        refresh();
    });
    m_freeDiskSpaceLbl->setToolTip(tr("Free disk space on the remote server."));
    setInformationVisible(false, false); // Official default preferences.
    refresh();
}

void Remote::StatusBar::setCommandReady(const bool ready)
{
    m_altSpeedsBtn->setEnabled(ready);
    m_dlSpeedLbl->setEnabled(ready);
    m_upSpeedLbl->setEnabled(ready);
}

void Remote::StatusBar::refreshFormattedValues()
{
    refresh();
}

void Remote::StatusBar::setInformationVisible(const bool freeSpace, const bool externalIP)
{
    m_freeDiskSpaceLbl->setVisible(freeSpace);
    m_freeDiskSpaceSeparator->setVisible(freeSpace);
    m_lastExternalIPsLbl->setVisible(externalIP);
    m_lastExternalIPsSeparator->setVisible(externalIP);
}

void Remote::StatusBar::refresh()
{
    const QJsonObject &state = m_connection->store()->serverState();
    const auto unit = [&state](const QString &field, const bool speed = false)
    {
        const QJsonValue value = state.value(field);
        return value.isDouble() ? TransferListModel::friendlyUnit(value.toDouble(), speed) : StatusBar::tr("N/A");
    };
    m_freeDiskSpaceLbl->setText(tr("Free space: %1").arg(unit(u"free_space_on_disk"_s)));
    const QString v4 = state.value(u"last_external_address_v4"_s).toString();
    const QString v6 = state.value(u"last_external_address_v6"_s).toString();
    m_lastExternalIPsLbl->setText(!v4.isEmpty() && !v6.isEmpty() ? tr("External IPs: %1, %2").arg(v4, v6)
        : !v4.isEmpty() || !v6.isEmpty() ? tr("External IP: %1%2").arg(v4, v6) : tr("External IP: N/A"));
    m_DHTLbl->setText(state.contains(u"dht_nodes"_s) ? tr("DHT: %1 nodes").arg(state.value(u"dht_nodes"_s).toInt()) : tr("DHT: N/A"));
    m_DHTLbl->setVisible(m_dhtEnabled);
    m_DHTSeparator->setVisible(m_dhtEnabled);
    const auto speedText = [&state, &unit](const QString &prefix) -> QString
    {
        QString text = unit(prefix + u"_info_speed", true);
        if (state.value(prefix + u"_rate_limit").toDouble() > 0)
            text += u" [%1]"_s.arg(unit(prefix + u"_rate_limit", true));
        return text + u" (%1)"_s.arg(unit(prefix + u"_info_data"));
    };
    m_dlSpeedLbl->setText(speedText(u"dl"_s));
    m_upSpeedLbl->setText(speedText(u"up"_s));
    const bool alternative = state.value(u"use_alt_speed_limits"_s).toBool();
    setThemedIcon(m_altSpeedsBtn, alternative ? u"slow"_s : u"slow_off"_s);
    m_altSpeedsBtn->setDown(alternative);
    m_altSpeedsBtn->setToolTip(alternative ? tr("Click to switch to regular speed limits") : tr("Click to switch to alternative speed limits"));
    m_dlSpeedLbl->setToolTip(tr("Set the remote server's global speed limits."));
    m_upSpeedLbl->setToolTip(m_dlSpeedLbl->toolTip());
}
