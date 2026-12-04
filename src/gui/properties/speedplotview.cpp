// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-FileCopyrightText: Copyright (C) 2015 Anton Lashkov <lenton_91@mail.ru>
// SPDX-FileCopyrightText: Copyright (C) 2021 Prince Gupta <guptaprince8832@gmail.com>
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2026 lo3612
 * Copyright (C) 2021 Prince Gupta <guptaprince8832@gmail.com>
 * Copyright (C) 2015 Anton Lashkov <lenton_91@mail.ru>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * In addition, as a special exception, the copyright holders give permission to
 * link this program with the OpenSSL project's "OpenSSL" library (or with
 * modified versions of it that use the same license as the "OpenSSL" library),
 * and distribute the linked executables. You must obey the GNU General Public
 * License in all respects for all of the code used other than "OpenSSL".  If you
 * modify file(s), you may extend this exception to your version of the file(s),
 * but you are not obligated to do so. If you do not wish to do so, delete this
 * exception statement from your version.
 */

#include "speedplotview.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QCoreApplication>
#include <QLocale>
#include <QPainter>
#include <QPen>

#include "base/global.h"

namespace
{
    // Keep the official binary units without linking the local engine's utility module.
    enum class SizeUnit
    {
        Byte, KibiByte, MebiByte, GibiByte, TebiByte, PebiByte, ExbiByte
    };

    int friendlyUnitPrecision(const SizeUnit unit)
    {
        switch (unit)
        {
        case SizeUnit::Byte: return 0;
        case SizeUnit::KibiByte:
        case SizeUnit::MebiByte: return 1;
        case SizeUnit::GibiByte: return 2;
        default: return 3;
        }
    }

    QString unitString(const SizeUnit unit, const bool)
    {
        const struct { const char *source; const char *comment; } units[] =
        {
            QT_TRANSLATE_NOOP3("misc", "B", "bytes"),
            QT_TRANSLATE_NOOP3("misc", "KiB", "kibibytes (1024 bytes)"),
            QT_TRANSLATE_NOOP3("misc", "MiB", "mebibytes (1024 kibibytes)"),
            QT_TRANSLATE_NOOP3("misc", "GiB", "gibibytes (1024 mibibytes)"),
            QT_TRANSLATE_NOOP3("misc", "TiB", "tebibytes (1024 gibibytes)"),
            QT_TRANSLATE_NOOP3("misc", "PiB", "pebibytes (1024 tebibytes)"),
            QT_TRANSLATE_NOOP3("misc", "EiB", "exbibytes (1024 pebibytes)")
        };
        const auto &label = units[static_cast<int>(unit)];
        return QCoreApplication::translate("misc", label.source, label.comment)
            + QCoreApplication::translate("misc", "/s", "per second");
    }

    // table of supposed nice steps for grid marks to get nice looking quarters of scale
    const qreal roundingTable[] = {1.2, 1.6, 2, 2.4, 2.8, 3.2, 4, 6, 8};

    struct SplitValue
    {
        qreal arg = 0;
        SizeUnit unit {};
        qreal sizeInBytes() const
        {
            return arg * std::pow(1024.0, static_cast<int>(unit));
        }
    };

    SplitValue getRoundedYScale(qreal value)
    {
        if (value == 0.0) return {0, SizeUnit::Byte};
        if (value <= 12.0) return {12, SizeUnit::Byte};

        SizeUnit calculatedUnit = SizeUnit::Byte;
        while (value > 1024)
        {
            value /= 1024;
            calculatedUnit = static_cast<SizeUnit>(static_cast<int>(calculatedUnit) + 1);
        }

        if (value > 100)
        {
            const qreal roundedValue {std::ceil(value / 40) * 40};
            return {roundedValue, calculatedUnit};
        }

        if (value > 10)
        {
            const qreal roundedValue {std::ceil(value / 4) * 4};
            return {roundedValue, calculatedUnit};
        }

        for (const auto &roundedValue : roundingTable)
        {
            if (value <= roundedValue)
                return {roundedValue, calculatedUnit};
        }
        return {10.0, calculatedUnit};
    }

    QString formatLabel(const qreal argValue, const SizeUnit unit)
    {
        // check is there need for digits after decimal separator
        const int precision = (argValue < 10) ? friendlyUnitPrecision(unit) : 0;
        return QLocale::system().toString(argValue, 'f', precision)
               + QChar::Nbsp + unitString(unit, true);
    }
}


SpeedPlotView::SpeedPlotView(QWidget *parent)
    : QGraphicsView {parent}
{
    QPen greenPen;
    greenPen.setWidthF(1.5);
    greenPen.setColor(QColor(134, 196, 63));
    QPen bluePen;
    bluePen.setWidthF(1.5);
    bluePen.setColor(QColor(50, 153, 255));

    m_properties[UP] = GraphProperties(tr("Total Upload"), bluePen);
    m_properties[DOWN] = GraphProperties(tr("Total Download"), greenPen);

    bluePen.setStyle(Qt::DashLine);
    greenPen.setStyle(Qt::DashLine);
    m_properties[PAYLOAD_UP] = GraphProperties(tr("Payload Upload"), bluePen);
    m_properties[PAYLOAD_DOWN] = GraphProperties(tr("Payload Download"), greenPen);

    bluePen.setStyle(Qt::DashDotLine);
    greenPen.setStyle(Qt::DashDotLine);
    m_properties[OVERHEAD_UP] = GraphProperties(tr("Overhead Upload"), bluePen);
    m_properties[OVERHEAD_DOWN] = GraphProperties(tr("Overhead Download"), greenPen);

    bluePen.setStyle(Qt::DashDotDotLine);
    greenPen.setStyle(Qt::DashDotDotLine);
    m_properties[DHT_UP] = GraphProperties(tr("DHT Upload"), bluePen);
    m_properties[DHT_DOWN] = GraphProperties(tr("DHT Download"), greenPen);

    bluePen.setStyle(Qt::DotLine);
    greenPen.setStyle(Qt::DotLine);
    m_properties[TRACKER_UP] = GraphProperties(tr("Tracker Upload"), bluePen);
    m_properties[TRACKER_DOWN] = GraphProperties(tr("Tracker Download"), greenPen);
}

void SpeedPlotView::setGraphEnable(GraphID id, bool enable)
{
    m_properties[id].enable = enable;
    viewport()->update();
}

void SpeedPlotView::setSamples(const QList<TimestampedSample> &samples, const qint64 nowMs)
{
    m_samples.assign(samples.cbegin(), samples.cend());
    setCurrentTime(nowMs);
}

void SpeedPlotView::appendSample(const TimestampedSample &sample, const qint64 oldestTimestamp, const qint64 nowMs)
{
    if (!m_samples.empty() && (m_samples.back().timestamp == sample.timestamp))
        m_samples.back() = sample;
    else
        m_samples.push_back(sample);
    while (!m_samples.empty() && (m_samples.front().timestamp < oldestTimestamp))
        m_samples.pop_front();
    setCurrentTime(nowMs);
}

void SpeedPlotView::setCurrentTime(const qint64 nowMs)
{
    m_nowMs = nowMs;
    viewport()->update();
}

void SpeedPlotView::setPeriod(const TimePeriod period)
{
    switch (period)
    {
    case SpeedPlotView::MIN1:
        m_currentMaxDuration = 1min;
        break;
    case SpeedPlotView::MIN5:
        m_currentMaxDuration = 5min;
        break;
    case SpeedPlotView::MIN30:
        m_currentMaxDuration = 30min;
        break;
    case SpeedPlotView::HOUR3:
        m_currentMaxDuration = 3h;
        break;
    case SpeedPlotView::HOUR6:
        m_currentMaxDuration = 6h;
        break;
    case SpeedPlotView::HOUR12:
        m_currentMaxDuration = 12h;
        break;
    case SpeedPlotView::HOUR24:
        m_currentMaxDuration = 24h;
        break;
    }

    viewport()->update();
}

std::deque<SpeedPlotView::TimestampedSample>::const_iterator SpeedPlotView::firstVisibleSample() const
{
    const qint64 firstTimestamp = m_nowMs - m_currentMaxDuration.count();
    auto first = std::lower_bound(m_samples.cbegin(), m_samples.cend(), firstTimestamp,
        [](const TimestampedSample &sample, const qint64 timestamp) { return sample.timestamp < timestamp; });
    // Keep the segment crossing the left edge; the painter clips it to the current period.
    if ((first != m_samples.cbegin()) && (first != m_samples.cend()) && !first->breakBefore)
        --first;
    return first;
}

quint64 SpeedPlotView::maxYValue() const
{
    quint64 maxYValue = 0;
    const auto first = firstVisibleSample();
    for (int id = UP; id < NB_GRAPHS; ++id)
    {
        if (!m_properties[static_cast<GraphID>(id)].enable)
            continue;
        for (auto sample = first; sample != m_samples.cend(); ++sample)
        {
            if (sample->timestamp > m_nowMs)
                break;
            if (sample->valid[id])
                maxYValue = std::max(maxYValue, sample->data[id]);
        }
    }
    return maxYValue;
}

void SpeedPlotView::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    // QPainter starts with a black pen; the remote graph follows the effective widget palette.
    painter.fillRect(viewport()->rect(), palette().brush(QPalette::Base));
    painter.setPen(palette().color(QPalette::Text));

    QRect fullRect = viewport()->rect();
    QRect rect = viewport()->rect();
    QFontMetrics fontMetrics = painter.fontMetrics();

    rect.adjust(4, 4, 0, -4); // Add padding
    const SplitValue niceScale = getRoundedYScale(maxYValue());
    rect.adjust(0, fontMetrics.height(), 0, 0); // Add top padding for top speed text

    // draw Y axis speed labels
    const QList<QString> speedLabels =
    {
        formatLabel(niceScale.arg, niceScale.unit),
        formatLabel((0.75 * niceScale.arg), niceScale.unit),
        formatLabel((0.50 * niceScale.arg), niceScale.unit),
        formatLabel((0.25 * niceScale.arg), niceScale.unit),
        formatLabel(0.0, niceScale.unit),
    };

    int yAxisWidth = 0;
    for (const QString &label : speedLabels)
    {
        if (fontMetrics.horizontalAdvance(label) > yAxisWidth)
            yAxisWidth = fontMetrics.horizontalAdvance(label);
    }

    int i = 0;
    for (const QString &label : speedLabels)
    {
        QRectF labelRect(rect.topLeft() + QPointF(-yAxisWidth, (i++) * 0.25 * rect.height() - fontMetrics.height()),
                         QSizeF(2 * yAxisWidth, fontMetrics.height()));
        painter.drawText(labelRect, label, Qt::AlignRight | Qt::AlignTop);
    }

    // draw grid lines
    rect.adjust(yAxisWidth + 4, 0, 0, 0);

    QPen gridPen;
    gridPen.setStyle(Qt::DashLine);
    gridPen.setWidthF(1);
    QColor gridColor = palette().color(QPalette::Text);
    gridColor.setAlpha(64);
    gridPen.setColor(gridColor);
    painter.setPen(gridPen);

    painter.drawLine(fullRect.left(), rect.top(), rect.right(), rect.top());
    painter.drawLine(fullRect.left(), rect.top() + 0.25 * rect.height(), rect.right(), rect.top() + 0.25 * rect.height());
    painter.drawLine(fullRect.left(), rect.top() + 0.50 * rect.height(), rect.right(), rect.top() + 0.50 * rect.height());
    painter.drawLine(fullRect.left(), rect.top() + 0.75 * rect.height(), rect.right(), rect.top() + 0.75 * rect.height());
    painter.drawLine(fullRect.left(), rect.bottom(), rect.right(), rect.bottom());

    const int TIME_AXIS_DIVISIONS = 6;
    for (int i = 0; i < TIME_AXIS_DIVISIONS; ++i)
    {
        const int x = rect.left() + (i * rect.width()) / TIME_AXIS_DIVISIONS;
        painter.drawLine(x, fullRect.top(), x, fullRect.bottom());
    }

    // Set antialiasing for graphs
    painter.setRenderHints(QPainter::Antialiasing);

    // draw graphs
    painter.setClipping(true);
    painter.setClipRect(rect);

    const qreal xTickSize = static_cast<qreal>(rect.right() - rect.left()) / m_currentMaxDuration.count();
    // QRect includes both edge pixels; using height() puts the maximum above the clipping rectangle.
    const qreal yMultiplier = (niceScale.arg == 0) ? 0
        : (static_cast<qreal>(rect.bottom() - rect.top()) / niceScale.sizeInBytes());
    const auto first = firstVisibleSample();
    for (int id = UP; id < NB_GRAPHS; ++id)
    {
        if (!m_properties[static_cast<GraphID>(id)].enable)
            continue;

        painter.setPen(m_properties[static_cast<GraphID>(id)].pen);
        QList<QPointF> points;
        const auto drawSegment = [&painter, &points]
        {
            if (points.size() == 1)
                painter.drawPoint(points.first());
            else if (points.size() > 1)
                painter.drawPolyline(points.constData(), points.size());
            points.clear();
        };
        for (auto sample = first; sample != m_samples.cend(); ++sample)
        {
            if (sample->timestamp > m_nowMs)
                break;
            if (sample->breakBefore || !sample->valid[id])
                drawSegment();
            if (!sample->valid[id])
                continue;
            const qreal newX = rect.right() - ((m_nowMs - sample->timestamp) * xTickSize);
            const qreal newY = rect.bottom() - (sample->data[id] * yMultiplier);
            points.append(QPointF(newX, newY));
        }
        drawSegment();
    }
    painter.setClipping(false);

    // draw legend
    QPoint legendTopLeft(rect.left() + 4, fullRect.top() + 4);

    qreal legendHeight = 0;
    int legendWidth = 0;
    for (const auto &property : std::as_const(m_properties))
    {
        if (!property.enable)
            continue;

        if (fontMetrics.horizontalAdvance(property.name) > legendWidth)
            legendWidth = fontMetrics.horizontalAdvance(property.name);
        legendHeight += 1.5 * fontMetrics.height();
    }

    QRectF legendBackgroundRect(QPoint(legendTopLeft.x() - 4, legendTopLeft.y() - 4), QSizeF(legendWidth + 8, legendHeight + 8));
    QColor legendBackgroundColor = palette().color(QPalette::Base);
    legendBackgroundColor.setAlpha(128);  // 50% transparent
    painter.fillRect(legendBackgroundRect, legendBackgroundColor);

    i = 0;
    for (const auto &property : std::as_const(m_properties))
    {
        if (!property.enable)
            continue;

        const int nameSize = fontMetrics.horizontalAdvance(property.name);
        const qreal indent = 1.5 * (i++) * fontMetrics.height();

        painter.setPen(property.pen);
        painter.drawLine(legendTopLeft + QPointF(0, indent + fontMetrics.height()),
                         legendTopLeft + QPointF(nameSize, indent + fontMetrics.height()));
        painter.drawText(QRectF(legendTopLeft + QPointF(0, indent), QSizeF(2 * nameSize, fontMetrics.height())),
                         property.name, QTextOption(Qt::AlignVCenter));
    }
}

SpeedPlotView::GraphProperties::GraphProperties()
    : enable(false)
{
}

SpeedPlotView::GraphProperties::GraphProperties(const QString &name, const QPen &pen, bool enable)
    : name(name)
    , pen(pen)
    , enable(enable)
{
}
