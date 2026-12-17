// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <array>
#include <memory>
#include <optional>

#include <QDialog>
#include <QJsonObject>
#include <QString>

#include "connectionpreferences.h"
#include "defaultthemestore.h"
#include "queuepreferences.h"

class QCheckBox;
class QCloseEvent;
class QDialogButtonBox;
class QEvent;
class QGroupBox;
class QLabel;
class QPushButton;
class QSettings;
class QShowEvent;
class QSpinBox;
class QTimer;

namespace Ui
{
    class OptionsDialog;
}

namespace Remote
{
    class Connection;
    class SharingPreferencesWidget;
    class ServerPreferencesEditor;

    class OptionsDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(OptionsDialog)

    public:
        explicit OptionsDialog(Connection *connection, QWidget *parent = nullptr, QSettings *settings = nullptr);
        ~OptionsDialog() override;
        void showConnectionBarSettings();

    public slots:
        void refreshSavedDisplaySettings();
        void accept() override;
        void reject() override;

    signals:
        void localSettingsApplied();
        void interfaceLanguageChanged();

    protected:
        void changeEvent(QEvent *event) override;
        void closeEvent(QCloseEvent *event) override;
        bool focusNextPrevChild(bool next) override;
        void showEvent(QShowEvent *event) override;

    private:
        void configureLocalSettings();
        void configureExternalThemeSettings();
        QString updateExternalThemeValidation();
        void configureConnectionBarSettings();
        QJsonObject savedDisplaySettings() const;
        void displaySettings(const QJsonObject &values);
        QString noticeForPage(const QString &objectName) const;
        void configureNavigation();
        void configureKeyboardNavigation();
        void updateCategoryIcons();
        void updateColorSchemeControl();
        bool localSettingsChanged() const;
        bool applyLocalSettings();
        QJsonObject changedServerFields() const;
        void saveSettings(bool closeAfterSave);
        void readSettings(bool verifyWrite);
        void reloadSettings();
        void updateControls();
        void invalidateSession();
        void displayValues(const QueuePreferences &values, const QJsonObject &preferences);
        void displaySnapshot(const QJsonObject &preferences);
        void displayConnections(const QJsonObject &preferences);
        void displaySpeedLimits(const QJsonObject &preferences);
        QueuePreferences displayedValues() const;
        ConnectionPreferences displayedConnections() const;
        bool canWrite() const;
        bool writePending() const;

        Connection *m_connection;
        QSettings *m_settings;
        std::unique_ptr<Ui::OptionsDialog> m_ui;
        QString m_initialLanguage;
        QString m_initialStyle;
        QString m_initialColorScheme;
        QString m_fusionColorScheme;
        QJsonObject m_initialPresentation;
        QJsonObject presentationSettings() const;
        // Default theme edits stay in this dialog until Apply or OK commits them.
        // The sub-editor receives a copy and its Cancel never reaches the draft.
        DefaultThemeDraft m_themeDraft;
        DefaultThemeDraft m_themeBaseline;
        DefaultThemeSnapshot m_themeBaselineSnapshot;
        bool m_themeDraftLoaded = false;
        QPushButton *m_chooseThemeFolder;
        QPushButton *m_reloadTheme;
        QLabel *m_externalThemeStatus;
        QTimer *m_themeValidationTimer;
        QGroupBox *m_queue;
        QSpinBox *m_downloads;
        QSpinBox *m_uploads;
        QSpinBox *m_torrents;
        QGroupBox *m_slow;
        QSpinBox *m_slowDownloads;
        QSpinBox *m_slowUploads;
        QSpinBox *m_slowTimer;
        QLabel *m_slowStatus;
        QLabel *m_queueStatus;
        QGroupBox *m_connectionLimits;
        QCheckBox *m_maxConnectionsEnabled;
        QSpinBox *m_maxConnections;
        QCheckBox *m_maxConnectionsPerTorrentEnabled;
        QSpinBox *m_maxConnectionsPerTorrent;
        QCheckBox *m_maxUploadsEnabled;
        QSpinBox *m_maxUploads;
        QCheckBox *m_maxUploadsPerTorrentEnabled;
        QSpinBox *m_maxUploadsPerTorrent;
        QLabel *m_connectionStatus;
        std::array<QGroupBox *, 2> m_speedSections;
        std::array<QSpinBox *, 4> m_speedLimits;
        std::array<QLabel *, 2> m_speedStatus;
        SharingPreferencesWidget *m_sharing;
        ServerPreferencesEditor *m_serverPreferences = nullptr;
        QLabel *m_status;
        QLabel *m_changes;
        QDialogButtonBox *m_buttons;
        QPushButton *m_reload;
        std::optional<QueuePreferences> m_initial = std::nullopt;
        std::optional<ConnectionPreferences> m_initialConnections = std::nullopt;
        std::array<std::optional<int>, 4> m_initialSpeedLimits {};
        std::array<int, 4> m_initialDisplayedSpeedLimits {};
        QJsonObject m_submitted;
        quint64 m_readID = 0;
        quint64 m_writeID = 0;
        bool m_issuingRead = false;
        bool m_issuingWrite = false;
        bool m_confirming = false;
        bool m_verifying = false;
        bool m_sameSession = true;
        bool m_closeAfterSave = true;
        bool m_serverSaveFailed = false;
        bool m_layoutInitialized = false;
        bool m_navigationSectionsBuilt = false;
        QJsonObject m_submittedSharingPolicy;
    };
}
