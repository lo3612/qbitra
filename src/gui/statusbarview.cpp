// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez.
// SPDX-License-Identifier: GPL-2.0-or-later
// Presentation extracted from StatusBar. Copyright (C) 2006 Christophe Dumez.

#include "statusbarview.h"

#include <QCoreApplication>
#include <QFrame>
#include <QLabel>
#include <QPushButton>

using namespace Qt::Literals::StringLiterals;

namespace
{
    QWidget *createSeparator(QWidget *parent)
    {
        auto *separator = new QFrame(parent);
        separator->setFrameStyle(QFrame::VLine);
#ifndef Q_OS_MACOS
        separator->setFrameShadow(QFrame::Raised);
#endif
        return separator;
    }

    QPushButton *createButton(QWidget *parent)
    {
        auto *button = new QPushButton(parent);
        button->setCursor(Qt::PointingHandCursor);
        button->setFlat(true);
        button->setFocusPolicy(Qt::NoFocus);
        return button;
    }

    QPushButton *createSpeedButton(QWidget *parent)
    {
        auto *button = createButton(parent);
        button->setMinimumWidth(200);
        button->setStyleSheet(u"text-align: left;"_s);
        return button;
    }
}

StatusBarView::StatusBarView(QWidget *parent)
    : QStatusBar(parent)
{
    QString styleSheet = u"QWidget { margin: 0; }"_s;
#ifndef Q_OS_MACOS
    styleSheet += u"QStatusBar::item { border-width: 0; }";
#endif
    setStyleSheet(styleSheet);
    m_dlSpeedLbl = createSpeedButton(this);
    m_dlSpeedLbl->setObjectName(u"serverDownloadSpeed"_s);
    m_upSpeedLbl = createSpeedButton(this);
    m_upSpeedLbl->setObjectName(u"serverUploadSpeed"_s);
    connect(m_dlSpeedLbl, &QAbstractButton::clicked, this, &StatusBarView::speedLimitsRequested);
    connect(m_upSpeedLbl, &QAbstractButton::clicked, this, &StatusBarView::speedLimitsRequested);

    m_freeDiskSpaceLbl = new QLabel(QCoreApplication::translate("StatusBar", "Free space: N/A"), this);
    m_freeDiskSpaceLbl->setObjectName(u"serverFreeSpace"_s);
    m_freeDiskSpaceLbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    m_freeDiskSpaceSeparator = createSeparator(this);
    m_lastExternalIPsLbl = new QLabel(QCoreApplication::translate("StatusBar", "External IP: N/A"), this);
    m_lastExternalIPsLbl->setObjectName(u"serverExternalIP"_s);
    m_lastExternalIPsLbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    m_lastExternalIPsSeparator = createSeparator(this);
    m_DHTLbl = new QLabel(QCoreApplication::translate("StatusBar", "DHT: %1 nodes").arg(0), this);
    m_DHTLbl->setObjectName(u"serverDHT"_s);
    m_DHTLbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    m_DHTSeparator = createSeparator(this);
    m_altSpeedsBtn = createButton(this);
    m_altSpeedsBtn->setObjectName(u"alternativeSpeedLimits"_s);
    connect(m_altSpeedsBtn, &QAbstractButton::clicked, this, &StatusBarView::alternativeSpeedsButtonClicked);
    setTransferIconSizes({16, 16}, {22, 16});

    // Preserve the remaining permanent-widget order, separators and speed-button widths.
    addPermanentWidget(m_freeDiskSpaceLbl);
    addPermanentWidget(m_freeDiskSpaceSeparator);
    addPermanentWidget(m_lastExternalIPsLbl);
    addPermanentWidget(m_lastExternalIPsSeparator);
    addPermanentWidget(m_DHTLbl);
    addPermanentWidget(m_DHTSeparator);
    addPermanentWidget(m_altSpeedsBtn);
    addPermanentWidget(createSeparator(this));
    addPermanentWidget(m_dlSpeedLbl);
    addPermanentWidget(createSeparator(this));
    addPermanentWidget(m_upSpeedLbl);
}

void StatusBarView::setTransferIconSizes(const QSize &small, const QSize &alternative)
{
    m_dlSpeedLbl->setIconSize(small);
    m_upSpeedLbl->setIconSize(small);
    m_altSpeedsBtn->setIconSize(alternative);
}
