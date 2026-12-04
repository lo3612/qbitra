// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "sharingpreferenceswidget.h"

#include <limits>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include "sharingpreferences.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString rawValue(const QJsonObject &preferences, const QString &key, const QString &missing)
    {
        const QJsonValue value = preferences.value(key);
        if (value.isUndefined())
            return missing;
        const QByteArray json = QJsonDocument(QJsonArray {value}).toJson(QJsonDocument::Compact);
        return QString::fromUtf8(json.mid(1, json.size() - 2));
    }

    void configureLabel(QLabel *label)
    {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        label->setFocusPolicy(Qt::ClickFocus);
    }

    QString actionText(const Remote::SharingPreferences::Action action)
    {
        using Action = Remote::SharingPreferences::Action;
        switch (action)
        {
        case Action::Stop:
            return QObject::tr("Stop torrent");
        case Action::Remove:
            return QObject::tr("Remove torrent; keep content");
        case Action::EnableSuperSeeding:
            return QObject::tr("Enable super seeding");
        case Action::RemoveWithContent:
            return QObject::tr("Remove torrent and delete content");
        }
        return {};
    }

    QString modeText(const Remote::SharingPreferences::Mode mode)
    {
        return (mode == Remote::SharingPreferences::Mode::MatchAny)
            ? QObject::tr("Any enabled limit reached (MatchAny)")
            : QObject::tr("All enabled limits reached (MatchAll)");
    }
}

Remote::SharingPreferencesWidget::SharingPreferencesWidget(QWidget *parent)
    : QWidget(parent)
    , m_ratio {new QLabel(this)}
    , m_seedingTime {new QLabel(this)}
    , m_inactiveSeedingTime {new QLabel(this)}
    , m_action {new QLabel(this)}
    , m_mode {new QLabel(this)}
    , m_status {new QLabel(this)}
    , m_ratioEnabled {new QCheckBox(tr("Enabled"), this)}
    , m_ratioValue {new QDoubleSpinBox(this)}
    , m_seedingTimeEnabled {new QCheckBox(tr("Enabled"), this)}
    , m_seedingTimeValue {new QSpinBox(this)}
    , m_inactiveSeedingTimeEnabled {new QCheckBox(tr("Enabled"), this)}
    , m_inactiveSeedingTimeValue {new QSpinBox(this)}
    , m_actionValue {new QComboBox(this)}
    , m_modeValue {new QComboBox(this)}
{
    setObjectName(u"sharingPreferencesPage"_s);
    auto *layout = new QVBoxLayout(this);
    auto *scope = new QLabel(tr("Global defaults on the remote server. Torrent and category overrides "
        "can change the effective limits and action."), this);
    configureLabel(scope);
    scope->setObjectName(u"sharingScopeLabel"_s);
    layout->addWidget(scope);

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    const auto addReportRow = [form](const QString &text, QLabel *value, const QString &name)
    {
        configureLabel(value);
        value->setObjectName(name);
        auto *caption = new QLabel(text, value->parentWidget());
        caption->setTextFormat(Qt::PlainText);
        value->setAccessibleName(text);
        form->addRow(caption, value);
    };
    const auto addEditorRow = [form](const QString &text, QWidget *field, QWidget *buddy)
    {
        auto *caption = new QLabel(text, field->parentWidget());
        caption->setTextFormat(Qt::PlainText);
        caption->setBuddy(buddy);
        form->addRow(caption, field);
    };
    addReportRow(tr("Share ratio limit:"), m_ratio, u"sharingRatioLabel"_s);
    m_ratioEnabled->setObjectName(u"sharingRatioEnabled"_s);
    m_ratioEnabled->setAccessibleName(tr("Enable share ratio limit"));
    m_ratioValue->setObjectName(u"sharingRatioValue"_s);
    m_ratioValue->setDecimals(2);
    m_ratioValue->setRange(0, (std::numeric_limits<int>::max)());
    m_ratioValue->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    m_ratioValue->setAccessibleName(tr("Share ratio value"));
    auto *ratioEditor = new QWidget(this);
    auto *ratioLayout = new QHBoxLayout(ratioEditor);
    ratioLayout->setContentsMargins(0, 0, 0, 0);
    ratioLayout->addWidget(m_ratioEnabled);
    ratioLayout->addWidget(m_ratioValue);
    addEditorRow(tr("Edit share ratio limit:"), ratioEditor, m_ratioEnabled);

    addReportRow(tr("Total seeding time limit:"), m_seedingTime, u"sharingSeedingTimeLabel"_s);
    m_seedingTimeEnabled->setObjectName(u"sharingSeedingTimeEnabled"_s);
    m_seedingTimeEnabled->setAccessibleName(tr("Enable total seeding time limit"));
    m_seedingTimeValue->setObjectName(u"sharingSeedingTimeValue"_s);
    m_seedingTimeValue->setRange(0, 9999999);
    m_seedingTimeValue->setAccessibleName(tr("Total seeding time in minutes"));
    auto *timeEditor = new QWidget(this);
    auto *timeLayout = new QHBoxLayout(timeEditor);
    timeLayout->setContentsMargins(0, 0, 0, 0);
    timeLayout->addWidget(m_seedingTimeEnabled);
    timeLayout->addWidget(m_seedingTimeValue);
    addEditorRow(tr("Edit total seeding time limit (minutes):"), timeEditor, m_seedingTimeEnabled);

    addReportRow(tr("Inactive seeding time limit:"), m_inactiveSeedingTime, u"sharingInactiveSeedingTimeLabel"_s);
    m_inactiveSeedingTimeEnabled->setObjectName(u"sharingInactiveSeedingTimeEnabled"_s);
    m_inactiveSeedingTimeEnabled->setAccessibleName(tr("Enable inactive seeding time limit"));
    m_inactiveSeedingTimeValue->setObjectName(u"sharingInactiveSeedingTimeValue"_s);
    m_inactiveSeedingTimeValue->setRange(0, 9999999);
    m_inactiveSeedingTimeValue->setAccessibleName(tr("Inactive seeding time in minutes"));
    auto *inactiveTimeEditor = new QWidget(this);
    auto *inactiveTimeLayout = new QHBoxLayout(inactiveTimeEditor);
    inactiveTimeLayout->setContentsMargins(0, 0, 0, 0);
    inactiveTimeLayout->addWidget(m_inactiveSeedingTimeEnabled);
    inactiveTimeLayout->addWidget(m_inactiveSeedingTimeValue);
    addEditorRow(tr("Edit inactive seeding time limit (minutes):"), inactiveTimeEditor, m_inactiveSeedingTimeEnabled);

    addReportRow(tr("Action when limits are reached:"), m_action, u"sharingActionLabel"_s);
    m_actionValue->setObjectName(u"sharingActionValue"_s);
    m_actionValue->setAccessibleName(tr("Action when limits are reached:"));
    m_actionValue->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    for (const SharingPreferences::Action action : {SharingPreferences::Action::Stop, SharingPreferences::Action::Remove,
        SharingPreferences::Action::RemoveWithContent, SharingPreferences::Action::EnableSuperSeeding})
    {
        m_actionValue->addItem(actionText(action), static_cast<int>(action));
    }
    m_actionValue->setCurrentIndex(-1);
    addEditorRow(tr("Edit action when limits are reached:"), m_actionValue, m_actionValue);
    addReportRow(tr("Limit matching mode:"), m_mode, u"sharingModeLabel"_s);
    m_modeValue->setObjectName(u"sharingModeValue"_s);
    m_modeValue->setAccessibleName(tr("Limit matching mode:"));
    m_modeValue->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_modeValue->addItem(modeText(SharingPreferences::Mode::MatchAny), u"MatchAny"_s);
    m_modeValue->addItem(modeText(SharingPreferences::Mode::MatchAll), u"MatchAll"_s);
    m_modeValue->setCurrentIndex(-1);
    addEditorRow(tr("Edit limit matching mode:"), m_modeValue, m_modeValue);
    layout->addLayout(form);
    auto *consequences = new QLabel(tr("Reaching a limit can stop or remove existing torrents. "
        "Removing torrents and their content deletes data on the server. "
        "Reading these settings does not change them."), this);
    configureLabel(consequences);
    consequences->setObjectName(u"sharingConsequencesLabel"_s);
    layout->addWidget(consequences);
    configureLabel(m_status);
    m_status->setObjectName(u"sharingPreferencesStatusLabel"_s);
    layout->addWidget(m_status);
    layout->addStretch();
    QWidget::setTabOrder(m_ratioEnabled, m_ratioValue);
    QWidget::setTabOrder(m_ratioValue, m_seedingTimeEnabled);
    QWidget::setTabOrder(m_seedingTimeEnabled, m_seedingTimeValue);
    QWidget::setTabOrder(m_seedingTimeValue, m_inactiveSeedingTimeEnabled);
    QWidget::setTabOrder(m_inactiveSeedingTimeEnabled, m_inactiveSeedingTimeValue);
    QWidget::setTabOrder(m_inactiveSeedingTimeValue, m_actionValue);
    QWidget::setTabOrder(m_actionValue, m_modeValue);

    connect(m_ratioEnabled, &QCheckBox::toggled, this, [this]
    {
        updateControls();
        if (!m_loading)
            emit editingChanged();
    });
    connect(m_ratioValue, &QDoubleSpinBox::textChanged, this, [this]
    {
        if (m_loading)
            return;
        m_ratioValueExplicit = true;
        updateControls();
        emit editingChanged();
    });
    connect(m_seedingTimeEnabled, &QCheckBox::toggled, this, [this]
    {
        updateControls();
        if (!m_loading)
            emit editingChanged();
    });
    connect(m_seedingTimeValue, &QSpinBox::textChanged, this, [this]
    {
        if (m_loading)
            return;
        m_seedingTimeValueExplicit = true;
        updateControls();
        emit editingChanged();
    });
    connect(m_inactiveSeedingTimeEnabled, &QCheckBox::toggled, this, [this]
    {
        updateControls();
        if (!m_loading)
            emit editingChanged();
    });
    connect(m_inactiveSeedingTimeValue, &QSpinBox::textChanged, this, [this]
    {
        if (m_loading)
            return;
        m_inactiveSeedingTimeValueExplicit = true;
        updateControls();
        emit editingChanged();
    });
    for (QComboBox *control : {m_actionValue, m_modeValue})
    {
        connect(control, &QComboBox::currentIndexChanged, this, [this]
        {
            if (!m_loading)
                emit editingChanged();
        });
    }
    clear(tr("Reading sharing settings from the remote server\u2026"));
}

void Remote::SharingPreferencesWidget::setPreferences(const QJsonObject &preferences)
{
    m_loading = true;
    m_baseline = preferences;
    const SharingPreferences values = SharingPreferences::fromJson(preferences);
    m_ratioEditable = values.ratio && values.ratio->isEditable();
    m_seedingTimeEditable = values.seedingTime && values.seedingTime->isEditable();
    m_inactiveSeedingTimeEditable = values.inactiveSeedingTime && values.inactiveSeedingTime->isEditable();
    m_ratioEnabled->setChecked(m_ratioEditable && values.ratio->enabled);
    m_ratioValue->setValue(m_ratioEditable && values.ratio->enabled ? values.ratio->value : 0);
    m_seedingTimeEnabled->setChecked(m_seedingTimeEditable && values.seedingTime->enabled);
    m_seedingTimeValue->setValue(m_seedingTimeEditable && values.seedingTime->enabled ? values.seedingTime->minutes : 0);
    m_inactiveSeedingTimeEnabled->setChecked(m_inactiveSeedingTimeEditable && values.inactiveSeedingTime->enabled);
    m_inactiveSeedingTimeValue->setValue(m_inactiveSeedingTimeEditable && values.inactiveSeedingTime->enabled
        ? values.inactiveSeedingTime->minutes : 0);
    m_actionValue->setCurrentIndex(values.action ? m_actionValue->findData(static_cast<int>(*values.action)) : -1);
    m_modeValue->setCurrentIndex(values.mode ? m_modeValue->findData(
        (*values.mode == SharingPreferences::Mode::MatchAny) ? u"MatchAny"_s : u"MatchAll"_s) : -1);
    m_ratioValueExplicit = false;
    m_seedingTimeValueExplicit = false;
    m_inactiveSeedingTimeValueExplicit = false;
    m_loading = false;
    setReport(preferences);
    updateControls();
}

void Remote::SharingPreferencesWidget::setReport(const QJsonObject &preferences)
{
    const SharingPreferences values = SharingPreferences::fromJson(preferences);
    const QString missing = tr("Not reported by this server");
    const auto invalidPair = [&values, &missing](const QString &enabledKey, const QString &valueKey)
    {
        if (!values.raw.contains(enabledKey) && !values.raw.contains(valueKey))
            return missing;
        return QObject::tr("Invalid: enabled = %1; value = %2")
            .arg(rawValue(values.raw, enabledKey, missing), rawValue(values.raw, valueKey, missing));
    };
    if (values.ratio)
        m_ratio->setText(values.ratio->enabled
            ? tr("Enabled: %1").arg(rawValue(values.raw, u"max_ratio"_s, missing)) : tr("Disabled (-1)"));
    else
        m_ratio->setText(invalidPair(u"max_ratio_enabled"_s, u"max_ratio"_s));
    const auto displayTime = [&invalidPair](QLabel *label, const std::optional<SharingPreferences::TimeLimit> &limit,
        const QString &enabledKey, const QString &valueKey)
    {
        if (limit)
            label->setText(limit->enabled ? QObject::tr("Enabled: %1 min").arg(limit->minutes) : QObject::tr("Disabled (-1)"));
        else
            label->setText(invalidPair(enabledKey, valueKey));
    };
    displayTime(m_seedingTime, values.seedingTime, u"max_seeding_time_enabled"_s, u"max_seeding_time"_s);
    displayTime(m_inactiveSeedingTime, values.inactiveSeedingTime,
        u"max_inactive_seeding_time_enabled"_s, u"max_inactive_seeding_time"_s);
    if (values.action)
        m_action->setText(actionText(*values.action));
    else
        m_action->setText(values.raw.contains(u"max_ratio_act"_s)
            ? tr("Invalid or unknown action: %1").arg(rawValue(values.raw, u"max_ratio_act"_s, missing)) : missing);
    if (values.mode)
        m_mode->setText(modeText(*values.mode));
    else
        m_mode->setText(values.raw.contains(u"share_limits_mode"_s)
            ? tr("Invalid or unknown mode: %1").arg(rawValue(values.raw, u"share_limits_mode"_s, missing)) : missing);
    m_reportStatus = tr("Server values are shown above. Edits apply to global defaults; task and category overrides can differ.");
    m_status->setText(m_reportStatus);
}

void Remote::SharingPreferencesWidget::clear(const QString &message)
{
    m_baseline = {};
    for (QLabel *label : {m_ratio, m_seedingTime, m_inactiveSeedingTime, m_action, m_mode})
        label->setText(tr("Not available"));
    m_reportStatus = message;
    m_status->setText(m_reportStatus);
    setWritable(false);
}

void Remote::SharingPreferencesWidget::setWritable(const bool writable)
{
    m_writable = writable;
    updateControls();
}

void Remote::SharingPreferencesWidget::setInactiveSeedingTimeSupported(const bool supported)
{
    m_inactiveSeedingTimeSupported = supported;
    updateControls();
}

void Remote::SharingPreferencesWidget::setMatchingModeSupported(const bool supported)
{
    m_matchingModeSupported = supported;
    updateControls();
}

bool Remote::SharingPreferencesWidget::hasEditableUnit() const
{
    const SharingPreferences values = SharingPreferences::fromJson(m_baseline);
    // The action remains editable when reported thresholds exceed the input ranges.
    return values.action && (!m_baseline.contains(u"share_limits_mode"_s) || values.mode);
}

bool Remote::SharingPreferencesWidget::editsComplete() const
{
    const SharingPreferences values = SharingPreferences::fromJson(m_baseline);
    const bool ratioNeedsValue = m_ratioEditable && values.ratio && !values.ratio->enabled
        && m_ratioEnabled->isChecked() && !m_ratioValueExplicit;
    const bool timeNeedsValue = m_seedingTimeEditable && values.seedingTime && !values.seedingTime->enabled
        && m_seedingTimeEnabled->isChecked() && !m_seedingTimeValueExplicit;
    const bool inactiveTimeNeedsValue = m_inactiveSeedingTimeSupported && m_inactiveSeedingTimeEditable
        && values.inactiveSeedingTime && !values.inactiveSeedingTime->enabled
        && m_inactiveSeedingTimeEnabled->isChecked() && !m_inactiveSeedingTimeValueExplicit;
    return !ratioNeedsValue && !timeNeedsValue && !inactiveTimeNeedsValue
        && (!m_ratioEnabled->isChecked() || m_ratioValue->hasAcceptableInput())
        && (!m_seedingTimeEnabled->isChecked() || m_seedingTimeValue->hasAcceptableInput())
        && (!m_inactiveSeedingTimeEnabled->isChecked() || m_inactiveSeedingTimeValue->hasAcceptableInput());
}

QJsonObject Remote::SharingPreferencesWidget::changedFields() const
{
    QJsonObject patch;
    if (!m_writable || !hasEditableUnit())
        return patch;
    const SharingPreferences values = SharingPreferences::fromJson(m_baseline);
    if (m_ratioEditable && values.ratio)
    {
        if (!m_ratioEnabled->isChecked())
        {
            if (values.ratio->enabled)
            {
                patch.insert(u"max_ratio_enabled"_s, false);
                patch.insert(u"max_ratio"_s, -1);
            }
        }
        else if (values.ratio->enabled || m_ratioValueExplicit)
        {
            const double value = m_ratioValue->value();
            if (!values.ratio->enabled || (values.ratio->value != value))
            {
                patch.insert(u"max_ratio_enabled"_s, true);
                patch.insert(u"max_ratio"_s, value);
            }
        }
    }
    if (m_seedingTimeEditable && values.seedingTime)
    {
        if (!m_seedingTimeEnabled->isChecked())
        {
            if (values.seedingTime->enabled)
            {
                patch.insert(u"max_seeding_time_enabled"_s, false);
                patch.insert(u"max_seeding_time"_s, -1);
            }
        }
        else if (values.seedingTime->enabled || m_seedingTimeValueExplicit)
        {
            const int minutes = m_seedingTimeValue->value();
            if (!values.seedingTime->enabled || (values.seedingTime->minutes != minutes))
            {
                patch.insert(u"max_seeding_time_enabled"_s, true);
                patch.insert(u"max_seeding_time"_s, minutes);
            }
        }
    }
    if (m_inactiveSeedingTimeSupported && m_inactiveSeedingTimeEditable && values.inactiveSeedingTime)
    {
        if (!m_inactiveSeedingTimeEnabled->isChecked())
        {
            if (values.inactiveSeedingTime->enabled)
            {
                patch.insert(u"max_inactive_seeding_time_enabled"_s, false);
                patch.insert(u"max_inactive_seeding_time"_s, -1);
            }
        }
        else if (values.inactiveSeedingTime->enabled || m_inactiveSeedingTimeValueExplicit)
        {
            const int minutes = m_inactiveSeedingTimeValue->value();
            if (!values.inactiveSeedingTime->enabled || (values.inactiveSeedingTime->minutes != minutes))
            {
                patch.insert(u"max_inactive_seeding_time_enabled"_s, true);
                patch.insert(u"max_inactive_seeding_time"_s, minutes);
            }
        }
    }
    if (values.action && (m_actionValue->currentIndex() >= 0)
        && (m_actionValue->currentData().toInt() != static_cast<int>(*values.action)))
    {
        patch.insert(u"max_ratio_act"_s, m_actionValue->currentData().toInt());
    }
    if (m_matchingModeSupported && values.mode && (m_modeValue->currentIndex() >= 0))
    {
        const QString mode = m_modeValue->currentData().toString();
        if (mode != m_baseline.value(u"share_limits_mode"_s).toString())
            patch.insert(u"share_limits_mode"_s, mode);
    }
    return patch;
}

QJsonObject Remote::SharingPreferencesWidget::policySnapshot() const
{
    QJsonObject snapshot;
    for (const QString &key : {u"max_ratio_act"_s, u"share_limits_mode"_s})
    {
        if (m_baseline.contains(key))
            snapshot.insert(key, m_baseline.value(key));
    }
    return snapshot;
}

bool Remote::SharingPreferencesWidget::policyMatches(const QJsonObject &preferences, const QJsonObject &reviewedPatch) const
{
    if (!hasEditableUnit())
        return false;
    QJsonObject expectedPolicy = policySnapshot();
    for (const QString &key : {u"max_ratio_act"_s, u"share_limits_mode"_s})
    {
        if (reviewedPatch.contains(key))
            expectedPolicy.insert(key, reviewedPatch.value(key));
    }
    const SharingPreferences expected = SharingPreferences::fromJson(expectedPolicy);
    const SharingPreferences current = SharingPreferences::fromJson(preferences);
    if (!expected.action || !current.action || (expected.action != current.action))
        return false;
    if (expectedPolicy.contains(u"share_limits_mode"_s) != preferences.contains(u"share_limits_mode"_s))
        return false;
    if (expectedPolicy.contains(u"share_limits_mode"_s)
        && (!expected.mode || !current.mode || (expected.mode != current.mode)))
    {
        return false;
    }
    return true;
}

QString Remote::SharingPreferencesWidget::confirmationText(const QJsonObject &patch) const
{
    const SharingPreferences values = SharingPreferences::fromJson(m_baseline);
    QJsonObject prospective = policySnapshot();
    for (const QString &key : {u"max_ratio_act"_s, u"share_limits_mode"_s})
    {
        if (patch.contains(key))
            prospective.insert(key, patch.value(key));
    }
    const SharingPreferences policy = SharingPreferences::fromJson(prospective);
    QStringList changes;
    if (patch.contains(u"max_ratio_enabled"_s))
    {
        const QString before = values.ratio && values.ratio->enabled
            ? tr("Enabled: %1").arg(rawValue(m_baseline, u"max_ratio"_s, tr("unavailable")))
            : tr("Disabled (-1)");
        const QString after = patch.value(u"max_ratio_enabled"_s).toBool()
            ? tr("Enabled: %1").arg(QString::number(patch.value(u"max_ratio"_s).toDouble(), 'f', 2))
            : tr("Disabled (-1)");
        changes.append(tr("Share ratio: %1 -> %2").arg(before, after));
    }
    if (patch.contains(u"max_seeding_time_enabled"_s))
    {
        const QString before = values.seedingTime && values.seedingTime->enabled
            ? tr("Enabled: %1 min").arg(values.seedingTime->minutes) : tr("Disabled (-1)");
        const QString after = patch.value(u"max_seeding_time_enabled"_s).toBool()
            ? tr("Enabled: %1 min").arg(patch.value(u"max_seeding_time"_s).toInt())
            : tr("Disabled (-1)");
        changes.append(tr("Total seeding time: %1 -> %2").arg(before, after));
    }
    if (patch.contains(u"max_inactive_seeding_time_enabled"_s))
    {
        const QString before = values.inactiveSeedingTime && values.inactiveSeedingTime->enabled
            ? tr("Enabled: %1 min").arg(values.inactiveSeedingTime->minutes) : tr("Disabled (-1)");
        const QString after = patch.value(u"max_inactive_seeding_time_enabled"_s).toBool()
            ? tr("Enabled: %1 min").arg(patch.value(u"max_inactive_seeding_time"_s).toInt())
            : tr("Disabled (-1)");
        changes.append(tr("Inactive seeding time: %1 -> %2").arg(before, after));
    }

    if (patch.contains(u"max_ratio_act"_s) && values.action && policy.action)
        changes.append(tr("Action when a limit is reached: %1 -> %2").arg(actionText(*values.action), actionText(*policy.action)));
    if (patch.contains(u"share_limits_mode"_s) && values.mode && policy.mode)
        changes.append(tr("Limit matching mode: %1 -> %2").arg(modeText(*values.mode), modeText(*policy.mode)));

    QStringList details {tr("Review these global sharing changes:"), changes.join(u'\n')};
    if (policy.action && !patch.contains(u"max_ratio_act"_s))
        details.append(tr("Action when a limit is reached: %1.").arg(actionText(*policy.action)));
    if (policy.mode && !patch.contains(u"share_limits_mode"_s))
        details.append(tr("Limit matching mode: %1.").arg(modeText(*policy.mode)));
    else if (!policy.mode)
        details.append(tr("The server did not report a recognized limit matching mode."));
    details.append(tr("Existing matching torrents may perform the action before the server settings are read back. "
        "Task and category overrides remain in effect. A global Stop action does not guarantee every torrent stops. "
        "Removing a torrent and its content deletes server data. The affected torrents cannot be identified here, "
        "and read-back cannot undo an action that has already happened."));
    return details.join(u"\n\n"_s);
}

void Remote::SharingPreferencesWidget::updateControls()
{
    m_status->setText(m_reportStatus);
    const SharingPreferences values = SharingPreferences::fromJson(m_baseline);
    const bool policyKnown = values.action && (!m_baseline.contains(u"share_limits_mode"_s) || values.mode);
    const bool canEdit = m_writable && policyKnown;
    m_ratioEnabled->setEnabled(canEdit && m_ratioEditable);
    m_ratioValue->setEnabled(canEdit && m_ratioEditable);
    m_seedingTimeEnabled->setEnabled(canEdit && m_seedingTimeEditable);
    m_seedingTimeValue->setEnabled(canEdit && m_seedingTimeEditable);
    m_inactiveSeedingTimeEnabled->setEnabled(canEdit && m_inactiveSeedingTimeSupported && m_inactiveSeedingTimeEditable);
    m_inactiveSeedingTimeValue->setEnabled(canEdit && m_inactiveSeedingTimeSupported && m_inactiveSeedingTimeEditable);
    m_actionValue->setEnabled(canEdit);
    m_modeValue->setEnabled(canEdit && m_matchingModeSupported && values.mode);
    if (m_writable && m_ratioEditable && values.ratio && !values.ratio->enabled
        && m_ratioEnabled->isChecked() && !m_ratioValueExplicit)
    {
        m_status->setText(tr("Choose a share ratio threshold before enabling this limit."));
    }
    else if (m_writable && m_seedingTimeEditable && values.seedingTime && !values.seedingTime->enabled
        && m_seedingTimeEnabled->isChecked() && !m_seedingTimeValueExplicit)
    {
        m_status->setText(tr("Choose a total seeding time threshold before enabling this limit."));
    }
    else if (m_writable && m_inactiveSeedingTimeSupported && m_inactiveSeedingTimeEditable
        && values.inactiveSeedingTime && !values.inactiveSeedingTime->enabled
        && m_inactiveSeedingTimeEnabled->isChecked() && !m_inactiveSeedingTimeValueExplicit)
    {
        m_status->setText(tr("Choose an inactive seeding time threshold before enabling this limit."));
    }
}
