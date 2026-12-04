// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez.
// SPDX-License-Identifier: GPL-2.0-or-later
// Presentation extracted from StatusBar. Copyright (C) 2006 Christophe Dumez.

#pragma once

#include <QStatusBar>

class QLabel;
class QPushButton;

class StatusBarView : public QStatusBar
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(StatusBarView)

public:
    explicit StatusBarView(QWidget *parent = nullptr);
    void setTransferIconSizes(const QSize &small, const QSize &alternative);

signals:
    void alternativeSpeedsButtonClicked();
    void speedLimitsRequested();

protected:
    QPushButton *m_dlSpeedLbl = nullptr;
    QPushButton *m_upSpeedLbl = nullptr;
    QLabel *m_freeDiskSpaceLbl = nullptr;
    QWidget *m_freeDiskSpaceSeparator = nullptr;
    QLabel *m_lastExternalIPsLbl = nullptr;
    QWidget *m_lastExternalIPsSeparator = nullptr;
    QLabel *m_DHTLbl = nullptr;
    QWidget *m_DHTSeparator = nullptr;
    QPushButton *m_altSpeedsBtn = nullptr;
};
