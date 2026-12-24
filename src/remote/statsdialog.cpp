// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "statsdialog.h"

#include <cmath>
#include <optional>

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHostAddress>
#include <QLabel>
#include <QLocale>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>

#include "ui_statsdialog.h"

#include "branding.h"
#include "connection.h"
#include "localization.h"

using namespace Qt::Literals::StringLiterals;

Remote::StatsDialog::StatsDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_ui {std::make_unique<Ui::StatsDialog>()}
    , m_status {new QLabel(this)}
{
    m_ui->setupUi(this);
    setObjectName(u"remoteStatsDialog"_s);
    setWindowIcon(applicationIcon());
    m_status->setObjectName(u"remoteStatsStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    qobject_cast<QVBoxLayout *>(layout())->insertWidget(0, m_status);
    // Remote-only facts extend the existing statistics window, not the shared
    // local-client form. Session traffic uses the same counters as bottom rates.
    auto *contents = qobject_cast<QVBoxLayout *>(m_ui->scrollAreaWidgetContents->layout());
    const auto addGroup = [contents, this](const QString &title, const int index)
    {
        auto *group = new QGroupBox(title, this);
        auto *form = new QFormLayout(group);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        contents->insertWidget(index, group);
        return form;
    };
    const auto addMetric = [](QFormLayout *form, const QString &name)
    {
        auto *caption = new QLabel(name + u':');
        caption->setWordWrap(true);
        auto *value = new QLabel;
        value->setTextFormat(Qt::PlainText);
        value->setWordWrap(true);
        value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        value->setAccessibleName(name);
        caption->setBuddy(value);
        form->addRow(caption, value);
        return value;
    };
    auto *server = addGroup(tr("Server statistics"), 0);
    m_externalIPv4 = addMetric(server, tr("External IP (IPv4)"));
    m_externalIPv6 = addMetric(server, tr("External IP (IPv6)"));
    m_freeDiskSpace = addMetric(server, tr("Remote free disk space"));
    m_dhtNodes = addMetric(server, tr("DHT nodes"));
    auto *session = addGroup(tr("Session traffic"), 1);
    m_sessionDownload = addMetric(session, tr("Session download"));
    m_sessionUpload = addMetric(session, tr("Session upload"));
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(connection, &Connection::synchronized, this, &StatsDialog::updateValues);
    connect(connection, &Connection::sessionReset, this, &StatsDialog::updateValues);
    connect(connection, &Connection::dataReadyChanged, this, &StatsDialog::updateValues);
    updateValues();
}

Remote::StatsDialog::~StatsDialog() = default;

void Remote::StatsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    // The existing scrolling body keeps all metrics reachable even when high
    // DPI leaves less room than the shared form's initial dialog size.
    const QRect available = screen()->availableGeometry();
    const QSize decoration = frameGeometry().size() - size();
    const QSize maximum = available.size() - decoration;
    setMaximumSize(maximum);
    resize(size().boundedTo(maximum));
    const QRect frame = frameGeometry();
    const QPoint topLeft(qBound(available.left(), frame.left(), available.right() - frame.width() + 1),
        qBound(available.top(), frame.top(), available.bottom() - frame.height() + 1));
    move(pos() + topLeft - frame.topLeft());
}

void Remote::StatsDialog::updateValues()
{
    const bool connected = (m_connection->dataReady());
    const QJsonObject values = connected ? m_connection->store()->serverState() : QJsonObject();
    const QString unavailable = tr("Not reported");
    const auto number = [&values](const QString &key) -> std::optional<qint64>
    {
        const QJsonValue value = values.value(key);
        if (!value.isDouble() || (value.toInteger(-1) < 0) || !std::isfinite(value.toDouble())
            || (std::floor(value.toDouble()) != value.toDouble()))
            return std::nullopt;
        return value.toInteger();
    };
    const auto displayBytes = [&number, &unavailable](QLabel *label, const QString &key)
    {
        const auto value = number(key);
        label->setText(value ? Remote::numberDateLocale().formattedDataSize(*value) : unavailable);
    };
    const auto displayNumber = [&number, &unavailable](QLabel *label, const QString &key)
    {
        const auto value = number(key);
        label->setText(value ? Remote::numberDateLocale().toString(*value) : unavailable);
    };
    const auto displayMicroseconds = [&number, &unavailable](QLabel *label, const QString &key)
    {
        const auto value = number(key);
        label->setText(value ? tr("%1 μs").arg(Remote::numberDateLocale().toString(*value)) : unavailable);
    };
    const auto displayPercent = [&values, &unavailable](QLabel *label, const QString &key)
    {
        const QJsonValue value = values.value(key);
        bool ok = value.isDouble();
        const double percentage = value.isString() ? value.toString().toDouble(&ok) : value.toDouble();
        label->setText((ok && std::isfinite(percentage) && (percentage >= 0))
            ? Remote::numberDateLocale().toString(percentage, 'f', 2) + u'%' : unavailable);
    };
    const auto displayAddress = [&values, &unavailable](QLabel *label, const QString &key,
        const QAbstractSocket::NetworkLayerProtocol protocol)
    {
        const QString address = values.value(key).toString().trimmed();
        const QHostAddress parsed(address);
        label->setText((!parsed.isNull() && (parsed != QHostAddress::AnyIPv4)
            && (parsed != QHostAddress::AnyIPv6) && (parsed.protocol() == protocol))
            ? address : unavailable);
    };
    displayAddress(m_externalIPv4, u"last_external_address_v4"_s, QAbstractSocket::IPv4Protocol);
    displayAddress(m_externalIPv6, u"last_external_address_v6"_s, QAbstractSocket::IPv6Protocol);
    displayBytes(m_freeDiskSpace, u"free_space_on_disk"_s);
    displayNumber(m_dhtNodes, u"dht_nodes"_s);
    displayBytes(m_sessionDownload, u"dl_info_data"_s);
    displayBytes(m_sessionUpload, u"up_info_data"_s);
    displayBytes(m_ui->labelAlltimeDL, u"alltime_dl"_s);
    displayBytes(m_ui->labelAlltimeUL, u"alltime_ul"_s);
    displayBytes(m_ui->labelWaste, u"total_wasted_session"_s);
    displayBytes(m_ui->labelTotalBuf, u"total_buffers_size"_s);
    displayBytes(m_ui->labelQueuedBytes, u"total_queued_size"_s);
    displayNumber(m_ui->labelPeers, u"total_peer_connections"_s);
    displayNumber(m_ui->labelQueuedJobs, u"queued_io_jobs"_s);
    displayNumber(m_ui->labelQueuedTrackerAnnounces, u"queued_tracker_announces"_s);
    displayMicroseconds(m_ui->labelJobsTime, u"average_time_queue"_s);
    displayMicroseconds(m_ui->labelRequestLatency, u"request_latency"_s);
    displayPercent(m_ui->labelCacheHits, u"read_cache_hits"_s);
    displayPercent(m_ui->labelWriteStarve, u"write_cache_overload"_s);
    displayPercent(m_ui->labelReadStarve, u"read_cache_overload"_s);
    const QJsonValue ratio = values.value(u"global_ratio"_s);
    bool ratioValid = ratio.isDouble();
    const double ratioValue = ratio.isString() ? ratio.toString().toDouble(&ratioValid) : ratio.toDouble();
    m_ui->labelGlobalRatio->setText((ratio.isString() && (ratio.toString() == u"-")) ? u"-"_s
        : ((ratioValid && std::isfinite(ratioValue) && (ratioValue >= 0))
            ? Remote::numberDateLocale().toString(ratioValue, 'f', 2) : unavailable));
    m_status->setText(connected
        ? tr("Statistics reported by the remote server. Missing fields are not reported by this server.")
        : tr("Disconnected. Connect to a server to view its statistics."));
}
