// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;

namespace Remote
{
    class SharingPreferencesWidget final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(SharingPreferencesWidget)

    public:
        explicit SharingPreferencesWidget(QWidget *parent = nullptr);

        void setPreferences(const QJsonObject &preferences);
        void setReport(const QJsonObject &preferences);
        void clear(const QString &message);
        void setWritable(bool writable);
        void setInactiveSeedingTimeSupported(bool supported);
        void setMatchingModeSupported(bool supported);
        bool hasEditableUnit() const;
        bool editsComplete() const;
        QJsonObject changedFields() const;
        QJsonObject policySnapshot() const;
        bool policyMatches(const QJsonObject &preferences, const QJsonObject &reviewedPatch = {}) const;
        QString confirmationText(const QJsonObject &patch) const;

    signals:
        void editingChanged();

    private:
        void updateControls();

        QLabel *m_ratio;
        QLabel *m_seedingTime;
        QLabel *m_inactiveSeedingTime;
        QLabel *m_action;
        QLabel *m_mode;
        QLabel *m_status;
        QCheckBox *m_ratioEnabled;
        QDoubleSpinBox *m_ratioValue;
        QCheckBox *m_seedingTimeEnabled;
        QSpinBox *m_seedingTimeValue;
        QCheckBox *m_inactiveSeedingTimeEnabled;
        QSpinBox *m_inactiveSeedingTimeValue;
        QComboBox *m_actionValue;
        QComboBox *m_modeValue;
        QString m_reportStatus;
        QJsonObject m_baseline;
        bool m_writable = false;
        bool m_inactiveSeedingTimeSupported = false;
        bool m_matchingModeSupported = false;
        bool m_ratioEditable = false;
        bool m_seedingTimeEditable = false;
        bool m_inactiveSeedingTimeEditable = false;
        bool m_ratioValueExplicit = false;
        bool m_seedingTimeValueExplicit = false;
        bool m_inactiveSeedingTimeValueExplicit = false;
        bool m_loading = false;
    };
}
