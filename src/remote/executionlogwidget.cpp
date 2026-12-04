// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "executionlogwidget.h"
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QShortcut>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <QDateTime>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QTreeView>
#include <QVBoxLayout>

#include "ui_executionlogwidget.h"

#include "connection.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool isNonnegativeInteger(const QJsonValue &value)
    {
        return value.isDouble() && std::isfinite(value.toDouble()) && (value.toDouble() >= 0)
            && (std::floor(value.toDouble()) == value.toDouble())
            && (value.toDouble() < static_cast<double>((std::numeric_limits<qint64>::max)()));
    }
}

Remote::LogModel::LogModel(const Channel channel, QObject *parent)
    : QAbstractTableModel(parent)
    , m_channel {channel}
{
}

int Remote::LogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_messages.size());
}

int Remote::LogModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ((m_channel == Channel::General) ? 3 : 4);
}

QVariant Remote::LogModel::data(const QModelIndex &index, const int role) const
{
    if (!index.isValid() || (index.parent().isValid()) || (index.row() < 0) || (index.row() >= m_messages.size())
        || (index.column() < 0) || (index.column() >= columnCount())
        || ((role != Qt::DisplayRole) && (role != Qt::ToolTipRole)))
        return {};
    const QJsonObject &message = m_messages[index.row()];
    QString text;
    if (index.column() == 0)
        text = QDateTime::fromSecsSinceEpoch(message.value(u"timestamp"_s).toInteger()).toLocalTime().toString(Qt::ISODate);
    else if (m_channel == Channel::Peers)
    {
        switch (index.column())
        {
        case 1: text = message.value(u"ip"_s).toString(); break;
        case 2: text = message.value(u"blocked"_s).toBool() ? tr("Blocked") : tr("Allowed"); break;
        case 3: text = message.value(u"reason"_s).toString(); break;
        }
    }
    else if (index.column() == 2)
    {
        text = message.value(u"message"_s).toString();
    }
    else
    {
        switch (message.value(u"type"_s).toInt())
        {
        case 1: text = tr("Normal"); break;
        case 2: text = tr("Information"); break;
        case 4: text = tr("Warning"); break;
        case 8: text = tr("Critical"); break;
        }
    }
    return (role == Qt::ToolTipRole)
        ? u"<qt>%1</qt>"_s.arg(text.toHtmlEscaped().replace(u'\n', u"<br/>"_s)) : text;
}

QVariant Remote::LogModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole) || (section < 0) || (section >= columnCount()))
        return {};
    if (section == 0)
        return tr("Time");
    if (m_channel == Channel::Peers)
    {
        switch (section)
        {
        case 1: return tr("IP address");
        case 2: return tr("Status");
        case 3: return tr("Reason");
        }
    }
    return (section == 1) ? tr("Type") : tr("Message");
}

bool Remote::LogModel::setSnapshot(const QJsonArray &messages)
{
    QList<QJsonObject> snapshot;
    snapshot.reserve((std::min)(static_cast<qsizetype>(MaximumRows), messages.size()));
    QSet<qint64> ids;
    for (const QJsonValue &value : messages)
    {
        if (!value.isObject())
            return false;
        const QJsonObject message = value.toObject();
        const QJsonValue id = message.value(u"id"_s);
        if (!isNonnegativeInteger(id) || !isNonnegativeInteger(message.value(u"timestamp"_s))
            || !QDateTime::fromSecsSinceEpoch(message.value(u"timestamp"_s).toInteger()).isValid()
            || ids.contains(id.toInteger()))
            return false;
        if (m_channel == Channel::General)
        {
            const QJsonValue type = message.value(u"type"_s);
            if (!isNonnegativeInteger(type) || !QList<int> {1, 2, 4, 8}.contains(type.toInt())
                || !message.value(u"message"_s).isString())
                return false;
        }
        else if (!message.value(u"ip"_s).isString() || !message.value(u"blocked"_s).isBool()
            || !message.value(u"reason"_s).isString())
            return false;
        ids.insert(id.toInteger());
        if (id.toInteger() > m_clearedThrough) snapshot.append(message);
    }
    std::sort(snapshot.begin(), snapshot.end(), [](const QJsonObject &left, const QJsonObject &right)
    {
        return left.value(u"id"_s).toInteger() < right.value(u"id"_s).toInteger();
    });
    if (snapshot.size() > MaximumRows)
        snapshot.remove(0, snapshot.size() - MaximumRows);
    beginResetModel();
    m_messages = std::move(snapshot);
    endResetModel();
    return true;
}

void Remote::LogModel::clear(const bool reset)
{
    if (reset) m_clearedThrough = -1;
    else for (const auto &message : m_messages) m_clearedThrough = (std::max)(m_clearedThrough, message.value(u"id"_s).toInteger());
    beginResetModel();
    m_messages.clear();
    endResetModel();
}

Remote::ExecutionLogWidget::ExecutionLogWidget(Connection *connection, QWidget *parent)
    : QWidget(parent)
    , m_connection {connection}
    , m_ui {std::make_unique<Ui::ExecutionLogWidget>()}
    , m_models {new LogModel(LogModel::Channel::General, this), new LogModel(LogModel::Channel::Peers, this)}
    , m_status {new QLabel(this)}
    , m_refresh {new QPushButton(tr("Refresh"), this)}
{
    m_ui->setupUi(this);
    setObjectName(u"remoteExecutionLogWidget"_s);
    m_status->setObjectName(u"remoteLogStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_refresh->setObjectName(u"refreshRemoteLogButton"_s);
    m_ui->verticalLayout->insertWidget(0, m_status);
    m_ui->verticalLayout->insertWidget(1, m_refresh);
    for (int channel = 0; channel < 2; ++channel)
    {
        auto *view = new QTreeView(this);
        view->setObjectName((channel == 0) ? u"remoteGeneralLogView"_s : u"remotePeerLogView"_s);
        view->setRootIsDecorated(false);
        view->setUniformRowHeights(true);
        view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        view->setSelectionMode(QAbstractItemView::ExtendedSelection);
        view->setModel(m_models[channel]);
        view->header()->setStretchLastSection(true);
        view->header()->resizeSection(0, 180);
        const auto copy = [view]
        {
            QStringList lines;
            auto rows = view->selectionModel()->selectedRows();
            std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.row() < b.row(); });
            for (const auto &row : rows)
            {
                QStringList fields;
                for (int column = 0; column < view->model()->columnCount(); ++column)
                    fields.append(view->model()->index(row.row(), column).data().toString());
                lines.append(fields.join(u'\t'));
            }
            if (!lines.isEmpty()) QApplication::clipboard()->setText(lines.join(u'\n'));
        };
        auto *shortcut = new QShortcut(QKeySequence::Copy, view);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, copy);
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(view, &QWidget::customContextMenuRequested, this, [this, view, channel, copy](const QPoint &point)
        {
            QMenu menu(this);
            auto *copyAction = menu.addAction(tr("Copy"), this, copy);
            copyAction->setEnabled(!view->selectionModel()->selectedRows().isEmpty());
            menu.addAction(tr("Select all"), view, &QTreeView::selectAll);
            menu.addAction(tr("Clear"), this, [this, channel] { m_models[channel]->clear(); });
            menu.exec(view->viewport()->mapToGlobal(point));
        });
        ((channel == 0) ? m_ui->tabGeneralLayout : m_ui->tabBanLayout)->addWidget(view);
    }
    connect(m_refresh, &QPushButton::clicked, this, &ExecutionLogWidget::refresh);
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            if ((id == 0) || (m_requests[channel] != id))
                continue;
            m_requests[channel] = 0;
            if (!value.isArray() || !m_models[channel]->setSnapshot(value.toArray()))
                m_errors[channel] = tr("The server returned an invalid log response.");
            updateStatus();
            return;
        }
    });
    connect(connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            if ((id == 0) || (m_requests[channel] != id))
                continue;
            m_requests[channel] = 0;
            m_errors[channel] = message;
            updateStatus();
            return;
        }
    });
    connect(connection, &Connection::sessionReset, this, &ExecutionLogWidget::reset);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
        {
            m_requests = {};
            m_lastRefresh.invalidate();
        }
        updateStatus();
    });
    connect(connection, &Connection::synchronized, this, [this]
    {
        if (isVisible() && (!m_lastRefresh.isValid() || (m_lastRefresh.elapsed() >= 2000)))
            refresh();
    });
    updateStatus();
}

Remote::ExecutionLogWidget::~ExecutionLogWidget() = default;

void Remote::ExecutionLogWidget::refresh()
{
    const auto &profile = m_connection->profile();
    if ((m_connection->state() != Connection::State::Connected) || !profile
        || !profile->endpoint(Operation::LogMain) || !profile->endpoint(Operation::LogPeers)
        || m_requests[0] || m_requests[1])
    {
        updateStatus();
        return;
    }
    m_errors = {};
    m_lastRefresh.start();
    m_requests[0] = m_connection->readResource(Operation::LogMain, {{u"last_known_id"_s, u"-1"_s}});
    m_requests[1] = m_connection->readResource(Operation::LogPeers, {{u"last_known_id"_s, u"-1"_s}});
    updateStatus();
}

void Remote::ExecutionLogWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void Remote::ExecutionLogWidget::reset()
{
    m_requests = {};
    m_errors = {};
    m_lastRefresh.invalidate();
    for (LogModel *model : m_models)
        model->clear(true);
    updateStatus();
}

void Remote::ExecutionLogWidget::updateStatus()
{
    const auto &profile = m_connection->profile();
    const bool connected = (m_connection->state() == Connection::State::Connected);
    const bool supported = profile && profile->endpoint(Operation::LogMain) && profile->endpoint(Operation::LogPeers);
    const bool pending = m_requests[0] || m_requests[1];
    m_refresh->setEnabled(connected && supported && !pending);
    if (!connected)
        m_status->setText(tr("Disconnected. Displayed logs are from the last successful read."));
    else if (!supported)
        m_status->setText(tr("Server logs are unavailable with this WebAPI version."));
    else if (pending)
        m_status->setText(tr("Reading logs from the remote server…"));
    else if (!m_errors[0].isEmpty() || !m_errors[1].isEmpty())
        m_status->setText(tr("Unable to refresh all server logs. Last successful data is retained. %1 %2")
            .arg(m_errors[0], m_errors[1]).trimmed());
    else if (m_lastRefresh.isValid())
        m_status->setText(tr("Remote server logs. Each tab shows up to %1 latest entries.").arg(LogModel::MaximumRows));
    else
        m_status->setText(tr("Refresh to read logs from the remote server."));
}
