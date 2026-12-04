// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-FileCopyrightText: Copyright (C) 2015 Anton Lashkov <lenton_91@mail.ru>
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2026 lo3612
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

#include "speedwidget.h"

#include <algorithm>

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSettings>
#include <QVBoxLayout>

#include "base/global.h"
#include "speedplotview.h"

ComboBoxMenuButton::ComboBoxMenuButton(QWidget *parent, QMenu *menu)
    : QComboBox(parent)
    , m_menu(menu)
{
}

void ComboBoxMenuButton::showPopup()
{
    const QPoint p = mapToGlobal(QPoint(0, height()));
    m_menu->popup(p);

    QComboBox::hidePopup();
}

SpeedWidget::SpeedWidget(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);

    auto *horizontalLayout = new QHBoxLayout();
    horizontalLayout->setContentsMargins(0, 0, 0, 0);

    auto *periodLabel = new QLabel(u"<b>" + tr("Period:") + u"</b>");

    m_periodCombobox = new QComboBox();
    m_periodCombobox->setObjectName(u"speedPeriod"_s);
    m_periodCombobox->addItem(tr("1 Minute"));
    m_periodCombobox->addItem(tr("5 Minutes"));
    m_periodCombobox->addItem(tr("30 Minutes"));
    m_periodCombobox->addItem(tr("3 Hours"));
    m_periodCombobox->addItem(tr("6 Hours"));
    m_periodCombobox->addItem(tr("12 Hours"));
    m_periodCombobox->addItem(tr("24 Hours"));

    connect(m_periodCombobox, qOverload<int>(&QComboBox::currentIndexChanged)
        , this, &SpeedWidget::onPeriodChange);

    auto *graphsMenu = new QMenu(this);
    graphsMenu->setObjectName(u"speedGraphs"_s);
    graphsMenu->addAction(tr("Total Upload"));
    graphsMenu->addAction(tr("Total Download"));
    graphsMenu->addAction(tr("Payload Upload"));
    graphsMenu->addAction(tr("Payload Download"));
    graphsMenu->addAction(tr("Overhead Upload"));
    graphsMenu->addAction(tr("Overhead Download"));
    graphsMenu->addAction(tr("DHT Upload"));
    graphsMenu->addAction(tr("DHT Download"));
    graphsMenu->addAction(tr("Tracker Upload"));
    graphsMenu->addAction(tr("Tracker Download"));

    m_graphsMenuActions = graphsMenu->actions();

    for (int id = SpeedPlotView::UP; id < SpeedPlotView::NB_GRAPHS; ++id)
    {
        QAction *action = m_graphsMenuActions.at(id);
        action->setCheckable(true);
        action->setChecked(true);
        connect(action, &QAction::changed, this, [this, id]() { onGraphChange(id); });
    }

    auto *graphsButton = new ComboBoxMenuButton(this, graphsMenu);
    graphsButton->addItem(tr("Select Graphs"));

    horizontalLayout->addWidget(periodLabel);
    horizontalLayout->addWidget(m_periodCombobox);
    horizontalLayout->addStretch();
    horizontalLayout->addWidget(graphsButton);

    m_plot = new SpeedPlotView(this);

    layout->addLayout(horizontalLayout);
    layout->addWidget(m_plot);

    for (int id = SpeedPlotView::UP; id < SpeedPlotView::NB_GRAPHS; ++id)
    {
        const bool available = (id == SpeedPlotView::PAYLOAD_UP) || (id == SpeedPlotView::PAYLOAD_DOWN);
        QAction *action = m_graphsMenuActions.at(id);
        action->setEnabled(available);
        action->setChecked(available);
        if (!available)
            action->setToolTip(tr("The server does not provide this speed metric."));
        onGraphChange(id);
    }
    graphsMenu->setToolTipsVisible(true);
    m_plot->setObjectName(u"remoteSpeedPlot"_s);
    m_periodCombobox->setCurrentIndex(SpeedPlotView::MIN5);

    m_plot->show();
}

void SpeedWidget::onPeriodChange(int period)
{
    m_plot->setPeriod(static_cast<SpeedPlotView::TimePeriod>(period));
}

void SpeedWidget::onGraphChange(int id)
{
    QAction *action = m_graphsMenuActions.at(id);
    m_plot->setGraphEnable(static_cast<SpeedPlotView::GraphID>(id), action->isEnabled() && action->isChecked());
}

SpeedPlotView *SpeedWidget::plot() const
{
    return m_plot;
}

void SpeedWidget::restoreSettings(const QSettings &settings)
{
    const int period = std::clamp(settings.value(u"GUI/SpeedPeriod"_s, SpeedPlotView::MIN5).toInt(),
        static_cast<int>(SpeedPlotView::MIN1), static_cast<int>(SpeedPlotView::HOUR24));
    m_periodCombobox->setCurrentIndex(period);
    onPeriodChange(period);
    for (const int id : {SpeedPlotView::PAYLOAD_UP, SpeedPlotView::PAYLOAD_DOWN})
    {
        m_graphsMenuActions.at(id)->setChecked(settings.value(u"GUI/SpeedGraph%1"_s.arg(id), true).toBool());
        onGraphChange(id);
    }
}

void SpeedWidget::saveSettings(QSettings &settings) const
{
    settings.setValue(u"GUI/SpeedPeriod"_s, m_periodCombobox->currentIndex());
    for (const int id : {SpeedPlotView::PAYLOAD_UP, SpeedPlotView::PAYLOAD_DOWN})
        settings.setValue(u"GUI/SpeedGraph%1"_s.arg(id), m_graphsMenuActions.at(id)->isChecked());
}
