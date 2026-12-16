// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "statusbar.h"

#include <QFrame>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QResizeEvent>

#include "connection.h"
#include "transferlistmodel.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    int minimumWidgetWidth(const QWidget *widget)
    {
        const auto policy = widget->sizePolicy().horizontalPolicy();
        int width = (policy & QSizePolicy::ShrinkFlag) ? widget->minimumSizeHint().width()
            : (std::max)(widget->sizeHint().width(), widget->minimumSizeHint().width());
        if (policy == QSizePolicy::Ignored) width = 0;
        width = (std::min)(width, widget->maximumWidth());
        return widget->minimumWidth() > 0 ? widget->minimumWidth() : (std::max)(0, width);
    }
}

Remote::StatusBar::StatusBar(Connection *connection, QWidget *parent)
    : StatusBarView(parent)
    , m_connection {connection}
{
    setThemedIcon(m_dlSpeedLbl, u"downloading"_s);
    setThemedIcon(m_upSpeedLbl, u"upload"_s);
    connect(connection->store(), &SyncStore::changed, this, &StatusBar::refresh);
    connect(connection, &Connection::dataReadyChanged, this, [this](const bool ready)
    {
        m_dhtEnabled = true;
        m_preferencesRequest = (ready) ? m_connection->readPreferences() : 0;
        refresh();
    });
    connect(connection, &Connection::preferencesReceived, this, [this](const quint64 id, const QJsonObject &preferences)
    {
        const QJsonValue dht = preferences.value(u"dht"_s);
        if ((!m_connection->dataReady()) || !m_preferencesRequest
            || (id < m_preferencesRequest) || !dht.isBool())
            return;
        m_preferencesRequest = id;
        m_dhtEnabled = dht.toBool();
        refresh();
    });
    for (auto *button : {m_dlSpeedLbl, m_upSpeedLbl, m_altSpeedsBtn})
        button->setFocusPolicy(Qt::StrongFocus);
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
    m_showFreeSpace = freeSpace;
    m_showExternalIP = externalIP;
    updateAdaptiveLayout();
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
    const auto speedText = [this, &state, &unit](const QString &prefix) -> QString
    {
        // A retained task snapshot is not a current rate. Leave the store and
        // command-readiness policy alone; only the presentation becomes unknown.
        if (!m_connection->dataReady())
            return u"—"_s;
        QString text = unit(prefix + u"_info_speed", true);
        if (state.value(prefix + u"_rate_limit").toDouble() > 0)
            text += u" [%1]"_s.arg(unit(prefix + u"_rate_limit", true));
        return text + u" (%1)"_s.arg(unit(prefix + u"_info_data"));
    };
    m_fullDownload = speedText(u"dl"_s);
    m_fullUpload = speedText(u"up"_s);
    m_currentDownload = m_connection->dataReady() ? unit(u"dl_info_speed"_s, true) : u"—"_s;
    m_currentUpload = m_connection->dataReady() ? unit(u"up_info_speed"_s, true) : u"—"_s;
    // Ask the actual styled buttons to measure both presentations. This follows
    // their current font, language, theme and device scale, not a pixel floor.
    for (auto *button : {m_dlSpeedLbl, m_upSpeedLbl})
    {
        // Clear the previous allocation before asking the stylesheet-aware
        // style for a new hint; otherwise a fixed allocation becomes its floor.
        button->setMinimumWidth(0);
        button->setMaximumWidth(QWIDGETSIZE_MAX);
    }
    m_dlSpeedLbl->setText(m_currentDownload);
    m_upSpeedLbl->setText(m_currentUpload);
    m_downloadMinimum = m_dlSpeedLbl->sizeHint().width();
    m_uploadMinimum = m_upSpeedLbl->sizeHint().width();
    m_dlSpeedLbl->setText(m_fullDownload);
    m_upSpeedLbl->setText(m_fullUpload);
    m_downloadPreferred = m_dlSpeedLbl->sizeHint().width();
    m_uploadPreferred = m_upSpeedLbl->sizeHint().width();
    const bool alternative = state.value(u"use_alt_speed_limits"_s).toBool();
    setThemedIcon(m_altSpeedsBtn, alternative ? u"slow"_s : u"slow_off"_s);
    m_altSpeedsBtn->setDown(alternative);
    m_altSpeedsBtn->setToolTip(alternative ? tr("Click to switch to regular speed limits") : tr("Click to switch to alternative speed limits"));
    m_dlSpeedLbl->setToolTip(tr("Set the remote server's global speed limits."));
    m_upSpeedLbl->setToolTip(m_dlSpeedLbl->toolTip());
    updateAdaptiveLayout();
    updateGeometry();
}

void Remote::StatusBar::setConnectionArea(QWidget *area)
{
    m_connectionArea = area;
    updateAdaptiveLayout();
    updateGeometry();
}

int Remote::StatusBar::layoutOverhead() const
{
    // Measure QStatusBar's own margins, grip and spacing from its live layout.
    // Remove optional-widget spacing so the supported minimum is stable when
    // those widgets disappear, rather than reflecting the last window width.
    int widgets = 0;
    int optionalWidgets = 0;
    for (const auto *widget : {m_connectionArea, static_cast<QWidget *>(m_altSpeedsBtn),
        static_cast<QWidget *>(m_dlSpeedLbl), static_cast<QWidget *>(m_upSpeedLbl)})
        if (widget && !widget->isHidden()) widgets += minimumWidgetWidth(widget);
    for (const auto *widget : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (widget == m_connectionArea || widget == m_altSpeedsBtn || widget == m_dlSpeedLbl || widget == m_upSpeedLbl
            || widget->isHidden()) continue;
        // Only the permanent metric labels and their separator frames belong
        // here; the status bar's private size grip is part of the overhead.
        if (widget == m_freeDiskSpaceLbl || widget == m_lastExternalIPsLbl || widget == m_DHTLbl
            || qobject_cast<const QFrame *>(widget))
        {
            widgets += minimumWidgetWidth(widget);
            if (widget == m_freeDiskSpaceLbl || widget == m_lastExternalIPsLbl || widget == m_DHTLbl
                || widget == m_freeDiskSpaceSeparator || widget == m_lastExternalIPsSeparator || widget == m_DHTSeparator)
                ++optionalWidgets;
        }
    }
    return (std::max)(0, QStatusBar::minimumSizeHint().width() - widgets - optionalWidgets * layout()->spacing());
}

QSize Remote::StatusBar::minimumSizeHint() const
{
    int separators = 0;
    for (const auto *widget : findChildren<QFrame *>(QString(), Qt::FindDirectChildrenOnly))
        if (widget->frameShape() == QFrame::VLine && widget != m_freeDiskSpaceSeparator
            && widget != m_lastExternalIPsSeparator && widget != m_DHTSeparator)
            separators += minimumWidgetWidth(widget);
    const int connection = m_connectionArea && !m_connectionArea->isHidden() ? m_connectionArea->minimumSizeHint().width() : 0;
    return {connection + m_downloadMinimum + m_uploadMinimum + m_altSpeedsBtn->sizeHint().width()
        + separators + layoutOverhead(), QStatusBar::minimumSizeHint().height()};
}

void Remote::StatusBar::updateAdaptiveLayout()
{
    const int spacing = layout() ? layout()->spacing() : 0;
    int required = minimumSizeHint().width() + m_downloadPreferred - m_downloadMinimum
        + m_uploadPreferred - m_uploadMinimum;
    struct Metric { QLabel *label; QWidget *separator; bool shown; };
    // Re-evaluate saved choices on every resize. Adaptive hiding is never saved.
    QList<Metric> metrics {{m_lastExternalIPsLbl, m_lastExternalIPsSeparator, m_showExternalIP},
        {m_freeDiskSpaceLbl, m_freeDiskSpaceSeparator, m_showFreeSpace}, {m_DHTLbl, m_DHTSeparator, m_dhtEnabled}};
    const auto metricWidth = [spacing](const Metric &metric)
    {
        return metric.label->sizeHint().width() + minimumWidgetWidth(metric.separator) + 2 * spacing;
    };
    for (const auto &metric : metrics)
        if (metric.shown) required += metricWidth(metric);
    for (auto &metric : metrics)
    {
        if (required <= width()) break;
        if (metric.shown)
        {
            metric.shown = false;
            required -= metricWidth(metric);
        }
    }
    for (const auto &metric : metrics)
    {
        metric.label->setVisible(metric.shown);
        metric.separator->setVisible(metric.shown);
    }
    const bool compact = required > width();
    m_dlSpeedLbl->setText(compact ? m_currentDownload : m_fullDownload);
    m_upSpeedLbl->setText(compact ? m_currentUpload : m_fullUpload);
    m_dlSpeedLbl->setFixedWidth(compact ? m_downloadMinimum : m_downloadPreferred);
    m_upSpeedLbl->setFixedWidth(compact ? m_uploadMinimum : m_uploadPreferred);
}

void Remote::StatusBar::resizeEvent(QResizeEvent *event)
{
    QStatusBar::resizeEvent(event);
    updateAdaptiveLayout();
}

void Remote::StatusBar::changeEvent(QEvent *event)
{
    QStatusBar::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange || event->type() == QEvent::LanguageChange)
        refresh();
}
