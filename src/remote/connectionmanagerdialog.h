// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>
#include <QHash>

#include "connection.h"
#include "credentialstore.h"
#include "serverprofiles.h"

class QAction;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QComboBox;
class QListView;
class QPlainTextEdit;
class QPushButton;
class QProgressBar;
class QProgressDialog;
class QSettings;
class QShowEvent;

namespace Remote
{
    class ConnectionManagerDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(ConnectionManagerDialog)

    public:
        explicit ConnectionManagerDialog(Connection *connection, QSettings *settings, QWidget *parent = nullptr);
        void selectProfile(const QString &id);
        int execProfile(const QString &id, QWidget *parent);

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override;
        void keyPressEvent(QKeyEvent *event) override;
        void showEvent(QShowEvent *event) override;

    private:
        bool reloadProfiles(QString preferredId = {});
        void showProfileLoadError();
        void filterProfiles();
        void addProfile();
        void editProfile();
        void removeProfile();
        void setDefaultProfile();
        void connectProfile(bool reauthenticate = false);
        void disconnectProfile();
        void updateSelection();
        void updateConnectionState(Connection::State state);
        void refreshStatus();
        void clearCertificateError();
        void onSynchronized();
        bool rememberCredential(const ServerProfile &profile, const StoredCredential &credential, QString &error);
        bool discardAuthenticationCredential(const ServerProfile &profile, QString &error);
        QModelIndex selectedProfileIndex() const;
        const ServerProfile *selectedProfile() const;
        bool connectionOptions(const ServerProfile &profile, ConnectionOptions &options, QString &error,
            std::optional<StoredCredential> &enteredCredential, bool reauthenticate, bool &usedSavedCredential);
        void showError(const QString &message);

        Connection *m_connection;
        ServerProfileRepository m_repository;
        ServerProfileModel *m_model = nullptr;
        QListView *m_servers = nullptr;
        QLineEdit *m_filter = nullptr;
        QComboBox *m_sort = nullptr;
        QLabel *m_emptyState = nullptr;
        QLabel *m_summary = nullptr;
        QLabel *m_status = nullptr;
        QPushButton *m_certificateDetailsButton = nullptr;
        QPlainTextEdit *m_certificateDetails = nullptr;
        QProgressBar *m_connectionProgressBar = nullptr;
        QPushButton *m_connect = nullptr;
        QAction *m_edit = nullptr;
        QAction *m_remove = nullptr;
        QAction *m_default = nullptr;
        QPushButton *m_add = nullptr;
        QPushButton *m_more = nullptr;
        QPushButton *m_retryRead = nullptr;
        QProgressDialog *m_connectionProgress = nullptr;
        QHash<QString, StoredCredential> m_sessionCredentials;
        QHash<QString, QString> m_reauthenticationErrors;
        std::optional<StoredCredential> m_enteredCredential = std::nullopt;
        std::optional<ServerProfile> m_connectingProfile = std::nullopt;
        std::optional<ServerProfile> m_activeProfile = std::nullopt;
        QString m_connectingProfileId;
        QString m_activeProfileId;
        QString m_profileRequiringReconnect;
        QString m_certificateErrorProfileId;
        QString m_connectionStatus;
        QString m_operationStatus;
        bool m_noFilterMatches = false;
        bool m_startupAutoConnectPending = false;
        bool m_waitingForSync = false;
        bool m_switchingProfile = false;
        bool m_reauthenticateOnCredentialRejection = false;
    };
}
