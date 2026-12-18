// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDateTime>
#include <QFrame>

class QEvent;
class QGridLayout;
class QHideEvent;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class QWidget;

namespace Remote
{
    class Connection;
    class ConnectionBar;

    // A non-modal panel shared by the summary and the fixed menu entry.
    class ConnectionPanel final : public QFrame
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ConnectionPanel)

    public:
        ConnectionPanel(ConnectionBar *bar, Connection *connection, QWidget *parent = nullptr);

        void refresh();
        void showNear(const QRect &anchorGlobal, QWidget *anchorWidget = nullptr);
        void dismiss();
        void expandDetails();
        bool detailsExpanded() const;

    signals:
        void primaryRequested();
        void retryReadRequested();
        void manageRequested();
        void settingsRequested();
        void disconnectRequested();

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override;
        void hideEvent(QHideEvent *event) override;

    private:
        void setDetailsExpanded(bool expanded);
        bool reposition();
        void layoutSecondary(int availableWidth);
        int preferredContentWidth() const;
        void focusInitialAction();
        void copyToClipboard(const QString &payload, int attempt = 0);
        void copyAddress();
        void copyDiagnostics();
        QString connectionStatusText() const;
        QString processText() const;
        QString endpointText() const;
        QString dataStatusText() const;
        QString lastSyncText() const;
        QString incomingStatusText() const;
        QString technicalErrorText() const;
        QString adviceText() const;
        void updateAccessibleText(const QString &name, const QString &status, const QString &advice);

        ConnectionBar *m_bar;
        Connection *m_connection;
        // Windows clipboard viewers can hold the clipboard open briefly; the
        // retry budget is short and stops as soon as the write is verified.
        static constexpr int clipboardWriteAttempts = 4;
        static constexpr int clipboardWriteRetryMs = 50;
        quint64 m_copyGeneration = 0;
        QRect m_anchor;
        QWidget *m_anchorWidget = nullptr;
        QScrollArea *m_scroller;
        QGridLayout *m_secondary;
        QWidget *m_secondaryContainer;
        QList<QPushButton *> m_secondaryWidgets;
        int m_unconfirmedRowSpacing = 6;
        QLabel *m_name;
        QLabel *m_endpoint;
        QLabel *m_status;
        QLabel *m_dataStatus;
        QLabel *m_lastSync;
        QLabel *m_error;
        QLabel *m_advice;
        QLabel *m_unconfirmed;
        QLabel *m_copyFeedback;
        QToolButton *m_details;
        QWidget *m_detailsBody;
        QLabel *m_transport;
        QLabel *m_applicationVersion;
        QLabel *m_apiVersion;
        QLabel *m_incoming;
        QLabel *m_interval;
        QPushButton *m_retryRead;
        QPushButton *m_primary;
        QPushButton *m_dismissUnconfirmed;
        QPushButton *m_manage;
        QPushButton *m_copyAddress;
        QPushButton *m_copyDiagnostics;
        QPushButton *m_disconnect;
        QPushButton *m_close;
    };
}
