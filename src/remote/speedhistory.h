// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <deque>
#include <functional>
#include <optional>

#include <QElapsedTimer>
#include <QObject>

namespace Remote
{
    class Connection;

    // Global payload rates observed at successful synchronizations, in bytes per second.
    class SpeedHistory final : public QObject
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(SpeedHistory)

    public:
        struct Sample
        {
            qint64 timestamp;
            std::optional<quint64> payloadUpload;
            std::optional<quint64> payloadDownload;
            bool breakBefore;
        };

        using Clock = std::function<qint64()>;

        explicit SpeedHistory(Connection *connection, QObject *parent = nullptr,
            qsizetype capacity = 86400, Clock clock = {});

        const std::deque<Sample> &samples() const;
        qint64 nowMs() const;

    signals:
        // A second synchronization in the same millisecond replaces that millisecond's observation.
        void sampleAdded(const Remote::SpeedHistory::Sample &sample);
        void cleared();

    private:
        void record();
        void clear();

        Connection *m_connection;
        const qsizetype m_capacity;
        Clock m_clock;
        QElapsedTimer m_timer;
        std::deque<Sample> m_samples;
        bool m_breakBefore = true;
    };
}

Q_DECLARE_METATYPE(Remote::SpeedHistory::Sample)
