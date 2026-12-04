// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "speedhistory.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <QJsonObject>

#include "connection.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr qint64 MAX_AGE_MS = 24 * 60 * 60 * 1000;

    std::optional<quint64> rate(const QJsonValue &value)
    {
        if (!value.isDouble())
            return std::nullopt;
        const double number = value.toDouble();
        if (!std::isfinite(number) || (number < 0)
            || (number >= static_cast<double>(std::numeric_limits<quint64>::max())))
        {
            return std::nullopt;
        }
        return static_cast<quint64>(number);
    }
}

Remote::SpeedHistory::SpeedHistory(Connection *connection, QObject *parent, const qsizetype capacity, Clock clock)
    : QObject {parent}
    , m_connection {connection}
    , m_capacity {std::max<qsizetype>(1, capacity)}
    , m_clock {std::move(clock)}
{
    m_timer.start();
    connect(connection, &Connection::synchronized, this, &SpeedHistory::record);
    connect(connection, &Connection::sessionReset, this, &SpeedHistory::clear);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            m_breakBefore = true;
    });
}

const std::deque<Remote::SpeedHistory::Sample> &Remote::SpeedHistory::samples() const
{
    return m_samples;
}

qint64 Remote::SpeedHistory::nowMs() const
{
    return m_clock ? m_clock() : m_timer.elapsed();
}

void Remote::SpeedHistory::record()
{
    const qint64 timestamp = nowMs();
    // Allow normal long polling, but never join observations across a prolonged absence of synchronization.
    const qint64 maximumGap = std::max<qint64>(10000, 3LL * m_connection->synchronizationIntervalMs());
    const bool gap = !m_samples.empty() && ((timestamp - m_samples.back().timestamp) > maximumGap);
    const QJsonObject &state = m_connection->store()->serverState();
    Sample sample {timestamp, rate(state.value(u"up_info_speed"_s)), rate(state.value(u"dl_info_speed"_s)),
        m_breakBefore || gap};
    if (!m_samples.empty() && (m_samples.back().timestamp == timestamp))
    {
        sample.breakBefore = sample.breakBefore || m_samples.back().breakBefore;
        m_samples.back() = sample;
    }
    else
    {
        while (!m_samples.empty() && ((m_samples.size() >= static_cast<size_t>(m_capacity))
            || ((timestamp - m_samples.front().timestamp) > MAX_AGE_MS)))
        {
            m_samples.pop_front();
        }
        m_samples.push_back(sample);
    }
    m_breakBefore = false;
    emit sampleAdded(sample);
}

void Remote::SpeedHistory::clear()
{
    m_samples.clear();
    m_breakBefore = true;
    emit cleared();
}
