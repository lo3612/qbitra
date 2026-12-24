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
        void startInlineProfile(const QString &id, QWidget *parent);

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override;
        void keyPressEvent(QKeyEvent *event) override;
        void showEvent(QShowEvent *event) override;

    private:
        struct ConnectionAttempt
        {
            ServerProfile profile;
            std::optional<StoredCredential> pendingCredential;
            QString status;
            bool inlineAttempt;
            bool switching;
            bool reauthenticateIfRejected;
        };

        struct ConnectionFeedback
        {
            ServerProfile profile;
            QString message;
            QString certificateDetails;
        };

        struct CredentialRejection
        {
            ServerProfile profile;
            QString message;
        };

        bool reloadProfiles(QString preferredId = {}, bool revealPreferred = false);
        void showProfileLoadError();
        bool saveEditedProfile(ServerProfile &profile);
        void filterProfiles();
        void addProfile();
        void editProfile();
        void removeProfile();
        void setDefaultProfile();
        void connectProfile(bool reauthenticate = false, QWidget *inlineParent = nullptr);
        void disconnectProfile();
        void updateSelection();
        void updateConnectionState(Connection::State state);
        void onConnectionError(Connection::Failure failure, const QString &message);
        void refreshStatus();
        void onSynchronized();
        bool rememberCredential(const ServerProfile &profile, const StoredCredential &credential, QString &error);
        bool discardAuthenticationCredential(const ServerProfile &profile, QString &error);
        QModelIndex selectedProfileIndex() const;
        const ServerProfile *selectedProfile() const;
        bool connectionOptions(ServerProfile &profile, ConnectionOptions &options, QString &error,
            std::optional<StoredCredential> &enteredCredential, bool reauthenticate, bool &usedSavedCredential, QWidget *promptParent);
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
        QHash<QString, StoredCredential> m_sessionCredentials;
        QHash<QString, CredentialRejection> m_reauthenticationErrors;
        std::optional<ConnectionAttempt> m_attempt;
        std::optional<ConnectionFeedback> m_feedback;
        std::optional<ServerProfile> m_activeProfile;
        QString m_activeProfileId;
        QString m_profileRequiringReconnect;
        QString m_connectionStatus;
        QString m_operationStatus;
        bool m_noFilterMatches = false;
        bool m_startupAutoConnectPending = false;
    };
}
