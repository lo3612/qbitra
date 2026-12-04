// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <array>
#include <memory>

#include <QAbstractTableModel>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QWidget>

class QJsonArray;
class QLabel;
class QPushButton;
class QShowEvent;

namespace Ui
{
    class ExecutionLogWidget;
}

namespace Remote
{
    class Connection;

    class LogModel final : public QAbstractTableModel
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(LogModel)

    public:
        enum class Channel
        {
            General,
            Peers
        };

        explicit LogModel(Channel channel, QObject *parent = nullptr);
        int rowCount(const QModelIndex &parent = {}) const override;
        int columnCount(const QModelIndex &parent = {}) const override;
        QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
        QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
        bool setSnapshot(const QJsonArray &messages);
        void clear(bool reset = false);

        static constexpr int MaximumRows = 2000;

    private:
        Channel m_channel;
        QList<QJsonObject> m_messages;
        qint64 m_clearedThrough = -1;
    };

    // Displays server logs only; clearing or changing the view never clears remote logs.
    class ExecutionLogWidget final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ExecutionLogWidget)

    public:
        explicit ExecutionLogWidget(Connection *connection, QWidget *parent = nullptr);
        ~ExecutionLogWidget() override;

    public slots:
        void refresh();

    protected:
        void showEvent(QShowEvent *event) override;

    private:
        void reset();
        void updateStatus();

        Connection *m_connection;
        std::unique_ptr<Ui::ExecutionLogWidget> m_ui;
        std::array<LogModel *, 2> m_models;
        std::array<quint64, 2> m_requests {};
        std::array<QString, 2> m_errors;
        QLabel *m_status;
        QPushButton *m_refresh;
        QElapsedTimer m_lastRefresh;
    };
}
