// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDateTime>
#include <QHash>
#include <QUrl>
#include <QStringList>
#include <QVariantMap>
#include <QWidget>

class QLabel;
class QToolButton;
class QPushButton;
class QHBoxLayout;
class QSettings;
class QMenu;
class QResizeEvent;

namespace Remote
{
    class Connection;
    class ConnectionPanel;
    struct ServerProfile;

    class ConnectionBar final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ConnectionBar)

    public:
        ConnectionBar(Connection *connection, QSettings *settings, QWidget *parent = nullptr);
        void updatePresentation();
        bool shouldShow() const;
        bool detailedTitle() const;
        QString displayName() const;
        QUrl displayEndpoint() const;
        QString statusText() const;
        // Transient explanation for the retained target, empty when it is usable.
        QString targetConfigurationError() const;
        QString primaryActionText() const;
        QDateTime lastSynchronized() const;
        void showPanel();
        void showPanelAt(const QPoint &globalAnchor);
        QSize sizeHint() const override;
        QSize minimumSizeHint() const override;
        enum class Visibility { Always, WhenNotReady, Hidden };
        Visibility visibility() const;
        void setVisibility(Visibility visibility);

    signals:
        void settingsChanged();
        void settingsRequested();
        void manageRequested();
        void profileRequested(const QString &id);

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override;
        void resizeEvent(QResizeEvent *event) override;
        void changeEvent(QEvent *event) override;

    private:
        enum class PrimaryActionKind
        {
            None,
            ChooseProfile,
            RetryRead,
            Connect,
            Retry,
            Reauthenticate,
            ViewCertificate,
            ViewDetails,
            CancelAttempt,
            StopReconnecting,
            Disconnect,
            Switch
        };
        PrimaryActionKind primaryActionKind() const;
        QString failureReasonText() const;
        QList<ServerProfile> readProfiles();
        void populateQuickList();
        void refreshQuickList();
        void openQuickList();
        QString connectedProfileId() const;
        void triggerPrimaryAction();
        QString serverStatusText() const;
        bool showAddress() const;
        bool showLastSynchronization() const;
        void updateAdaptiveFields();
        void updateNameText();
        int coreStatusWidth() const;
        void saveSettings(const QVariantMap &values);
        bool requestedField(const QString &key) const;
        Connection *m_connection;
        QSettings *m_settings;
        ConnectionPanel *m_panel;
        QString m_iconName;
        QString m_lastName;
        QString m_lastAddress;
        // Presentation metadata only; connection submissions always re-read by ID.
        QHash<QString, QString> m_profileNames;
        QHash<QString, QUrl> m_profileEndpoints;
        QHash<QString, QString> m_profileErrors;
        QToolButton *m_server;
        QMenu *m_quickList;
        QPushButton *m_primary;
        QLabel *m_address;
        QLabel *m_status;
        QLabel *m_updated;
        QHBoxLayout *m_layout;
        bool m_quickListRebuilding = false;
        int m_namePreferredWidth = 0;
        int m_nameIconWidth = 0;
        int m_nameTextPadding = 0;
    };
}
