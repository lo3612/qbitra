// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Reuses the official TorrentShareLimitsWidget form without local engine types.
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "torrentsharelimitsdialog.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QVBoxLayout>

#include "branding.h"
#include "connection.h"
#include "sensitiveinfo.h"
#include "ui_torrentsharelimitswidget.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    const QStringList ACTIONS {u"Default"_s, u"Stop"_s, u"Remove"_s, u"RemoveWithContent"_s, u"EnableSuperSeeding"_s};
    const QStringList MODES {u"Default"_s, u"MatchAny"_s, u"MatchAll"_s};

    bool validTime(const QJsonValue &value)
    {
        if (!value.isDouble())
            return false;
        const double number = value.toDouble();
        return std::isfinite(number) && (number >= -2)
            && (number <= (std::numeric_limits<int>::max)()) && (std::floor(number) == number);
    }

    QString limitText(const double value)
    {
        if (value == -2)
            return Remote::TorrentShareLimitsDialog::tr("Inherit (-2)");
        if (value == -1)
            return Remote::TorrentShareLimitsDialog::tr("Unlimited (-1)");
        return QString::number(value, 'g', 17);
    }

    void configureLabel(QLabel *label)
    {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    }

    void fitComboBoxCaptions(QComboBox *combo)
    {
        combo->ensurePolished();
        const QFontMetrics metrics = combo->fontMetrics();
        int textWidth = 0;
        for (int index = 0; index < combo->count(); ++index)
            textWidth = qMax(textWidth, metrics.horizontalAdvance(combo->itemText(index)));
        QStyleOptionComboBox option;
        option.initFrom(combo);
        option.editable = combo->isEditable();
        option.frame = combo->hasFrame();
        const int margin = combo->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, &option, combo);
        const QSize content(textWidth + (2 * margin), metrics.height());
        const QSize size = combo->style()->sizeFromContents(QStyle::CT_ComboBox, &option, content, combo);
        option.rect = QRect(QPoint(), size);
        const QRect field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo);
        combo->setMinimumWidth(size.width() + qMax(0, content.width() - field.width()));
    }
}

Remote::TorrentShareLimitsDialog::TorrentShareLimitsDialog(Connection *connection, const Scope scope,
        const QString &target, QWidget *parent)
    : TorrentShareLimitsDialog(connection, scope, QStringList {target}, parent)
{
}

Remote::TorrentShareLimitsDialog::TorrentShareLimitsDialog(Connection *connection, const QStringList &torrentIDs, QWidget *parent)
    : TorrentShareLimitsDialog(connection, Scope::Torrent, torrentIDs, parent)
{
}

Remote::TorrentShareLimitsDialog::TorrentShareLimitsDialog(Connection *connection, const Scope scope,
        const QStringList &targets, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_scope {scope}
    , m_targets {targets}
    , m_ui {std::make_unique<Ui::TorrentShareLimitsWidget>()}
    , m_editor {new QWidget(this)}
    , m_report {new QLabel(this)}
    , m_status {new QLabel(this)}
    , m_buttons {new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this)}
    , m_reload {new QPushButton(tr("Reload"), this)}
{
    if (scope == Scope::Torrent)
    {
        m_targets.removeAll(QString());
        m_targets.removeDuplicates();
    }
    const bool batch = m_targets.size() > 1;
    const QString target = m_targets.value(0);
    setObjectName(u"remoteTorrentShareLimitsDialog"_s);
    const auto &profile = connection->profile();
    m_inactiveSupported = profile && profile->supports(Feature::InactiveSeedingLimit);
    m_actionSupported = profile && profile->supports(Feature::TorrentShareLimitAction);
    m_extendedSupported = profile && profile->supports(Feature::SharingLimitMode);
    setWindowTitle(scope == Scope::Torrent ? tr("Torrent sharing limits") : tr("Category sharing limits"));
    setWindowIcon(applicationIcon());
    auto *layout = new QVBoxLayout(this);
    const QString name = scope == Scope::Torrent
        ? connection->store()->torrents().value(target).value(u"name"_s).toString(target) : target;
    auto *targetLabel = new QLabel(batch ? tr("Selected torrents: %1").arg(m_targets.size())
        : (scope == Scope::Torrent ? tr("Torrent: %1").arg(name) : tr("Category: %1").arg(name)), this);
    if (!batch)
        targetLabel->setToolTip(target);
    configureLabel(targetLabel);
    targetLabel->setObjectName(u"sharingTargetLabel"_s);
    layout->addWidget(targetLabel);
    auto *hint = new QLabel(!m_extendedSupported
        ? tr("Inherit uses the remote global defaults. Unlimited disables this limit. Time values are minutes.")
        : scope == Scope::Torrent
        ? tr("Inherit uses the remote category and global defaults. Unlimited disables this limit. Time values are minutes.")
        : tr("Inherit uses the remote parent category and global defaults. Torrents with explicit overrides keep their own values. Time values are minutes."), this);
    configureLabel(hint);
    layout->addWidget(hint);
    m_ui->setupUi(m_editor);
    for (QWidget *widget : QList<QWidget *> {m_ui->labelInactiveSeedingTime, m_ui->comboBoxInactiveSeedingTimeMode,
        m_ui->spinBoxInactiveSeedingTimeValue})
        widget->setVisible(m_inactiveSupported);
    for (QWidget *widget : QList<QWidget *> {m_ui->labelAction, m_ui->comboBoxAction})
        widget->setVisible(m_actionSupported);
    for (QWidget *widget : QList<QWidget *> {m_ui->labelMode, m_ui->comboBoxMode})
        widget->setVisible(m_extendedSupported);
    layout->addWidget(m_editor);
    for (QComboBox *combo : {m_ui->comboBoxRatioMode, m_ui->comboBoxSeedingTimeMode, m_ui->comboBoxInactiveSeedingTimeMode})
    {
        combo->addItem(tr("Inherit"), -2);
        combo->addItem(tr("Unlimited"), -1);
        combo->addItem(tr("Set to"), 0);
        connect(combo, &QComboBox::currentIndexChanged, this, &TorrentShareLimitsDialog::updateControls);
    }
    m_ui->comboBoxAction->addItem(tr("Inherit"), u"Default"_s);
    m_ui->comboBoxAction->addItem(tr("Stop torrent"), u"Stop"_s);
    m_ui->comboBoxAction->addItem(tr("Remove torrent, keep content"), u"Remove"_s);
    m_ui->comboBoxAction->addItem(tr("Remove torrent and delete content"), u"RemoveWithContent"_s);
    m_ui->comboBoxAction->addItem(tr("Enable super-seeding"), u"EnableSuperSeeding"_s);
    m_ui->comboBoxMode->addItem(tr("Inherit"), u"Default"_s);
    m_ui->comboBoxMode->addItem(tr("Any enabled limit reached"), u"MatchAny"_s);
    m_ui->comboBoxMode->addItem(tr("All enabled limits reached"), u"MatchAll"_s);
    fitComboBoxCaptions(m_ui->comboBoxMode);
    fitComboBoxCaptions(m_ui->comboBoxAction);
    m_ui->spinBoxRatioValue->setRange(0, (std::numeric_limits<int>::max)());
    m_ui->spinBoxSeedingTimeValue->setRange(0, 9999999);
    m_ui->spinBoxInactiveSeedingTimeValue->setRange(0, 9999999);
    connect(m_ui->comboBoxAction, &QComboBox::currentIndexChanged, this, &TorrentShareLimitsDialog::updateControls);
    connect(m_ui->comboBoxMode, &QComboBox::currentIndexChanged, this, &TorrentShareLimitsDialog::updateControls);
    connect(m_ui->spinBoxRatioValue, &QDoubleSpinBox::valueChanged, this, &TorrentShareLimitsDialog::updateControls);
    connect(m_ui->spinBoxSeedingTimeValue, &QSpinBox::valueChanged, this, &TorrentShareLimitsDialog::updateControls);
    connect(m_ui->spinBoxInactiveSeedingTimeValue, &QSpinBox::valueChanged, this, &TorrentShareLimitsDialog::updateControls);
    configureLabel(m_report);
    m_report->setObjectName(u"torrentSharingReport"_s);
    auto *details = new QPushButton(tr("Server response details"), this);
    details->setCheckable(true);
    details->setObjectName(u"torrentSharingDetails"_s);
    layout->addWidget(details);
    QWidget *report = m_report;
    if (batch)
    {
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setMaximumHeight(180);
        scroll->setWidget(m_report);
        report = scroll;
    }
    layout->addWidget(report);
    report->hide();
    connect(details, &QPushButton::toggled, report, &QWidget::setVisible);
    configureLabel(m_status);
    m_status->setObjectName(u"torrentSharingStatus"_s);
    layout->addWidget(m_status);
    m_buttons->setObjectName(u"torrentSharingButtons"_s);
    m_reload->setObjectName(u"reloadTorrentSharing"_s);
    m_buttons->button(QDialogButtonBox::Ok)->setText(tr("Save changes"));
    m_buttons->addButton(m_reload, QDialogButtonBox::ActionRole);
    layout->addWidget(m_buttons);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &TorrentShareLimitsDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &TorrentShareLimitsDialog::reject);
    connect(m_reload, &QPushButton::clicked, this, [this] { readValues(); });
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value)
    {
        if (!m_reading || (id != m_readID) || !m_sameSession)
            return;
        handleRead(value);
    });
    connect(connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_reading || (id != m_readID) || !m_sameSession)
            return;
        m_reading = false;
        m_verifying = false;
        m_baseline.reset();
        m_reloadRequired = true;
        m_status->setText(tr("%1 Reload before saving again. No automatic retry was made.").arg(message));
        updateControls();
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_writing || (id != m_writeID) || !m_sameSession)
            return;
        m_writing = false;
        readValues(true);
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_writing || (id != m_writeID) || !m_sameSession)
            return;
        m_writing = false;
        m_baseline.reset();
        m_reloadRequired = true;
        m_status->setText(tr("%1 Reload before saving again. No automatic retry was made.").arg(message));
        updateControls();
    });
    connect(connection, &Connection::sessionReset, this, &TorrentShareLimitsDialog::invalidateSession);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            invalidateSession();
    });
    connect(connection->store(), &SyncStore::changed, this, [this]
    {
        if (!m_sameSession || m_reading || m_writing || m_verifying || !m_baseline)
            return;
        if (cachedTargets() != m_cachedSnapshot)
        {
            m_reloadRequired = true;
            m_status->setText(tr("The target or its sharing settings changed. Reload before saving."));
            if (m_confirmation)
                m_confirmation->reject();
            updateControls();
        }
    });
    resize((std::max)(600, sizeHint().width()), sizeHint().height());
    updateControls();
    readValues();
}

Remote::TorrentShareLimitsDialog::~TorrentShareLimitsDialog() = default;

std::optional<Remote::TorrentShareLimitsDialog::Values> Remote::TorrentShareLimitsDialog::parseValues(const QJsonObject &object) const
{
    const QJsonValue ratio = object.value(u"ratio_limit"_s);
    const QJsonValue time = object.value(u"seeding_time_limit"_s);
    const QJsonValue inactive = m_inactiveSupported ? object.value(u"inactive_seeding_time_limit"_s) : QJsonValue(-2);
    const QJsonValue action = m_actionSupported ? object.value(u"share_limit_action"_s) : QJsonValue(u"Default"_s);
    const QJsonValue mode = m_extendedSupported ? object.value(u"share_limits_mode"_s) : QJsonValue(u"Default"_s);
    if (!ratio.isDouble() || !std::isfinite(ratio.toDouble())
        || ((ratio.toDouble() < 0) && (ratio.toDouble() != -1) && (ratio.toDouble() != -2))
        || !validTime(time) || !validTime(inactive)
        || !action.isString() || !ACTIONS.contains(action.toString())
        || !mode.isString() || !MODES.contains(mode.toString()))
    {
        return std::nullopt;
    }
    return Values {ratio.toDouble(), time.toInt(), inactive.toInt(), action.toString(), mode.toString()};
}

QJsonObject Remote::TorrentShareLimitsDialog::sharingFields(const QJsonObject &object)
{
    QJsonObject result;
    for (const QString &key : {u"ratio_limit"_s, u"seeding_time_limit"_s, u"inactive_seeding_time_limit"_s,
        u"share_limit_action"_s, u"share_limits_mode"_s})
    {
        if (object.contains(key))
            result.insert(key, object.value(key));
    }
    return result;
}

QJsonObject Remote::TorrentShareLimitsDialog::cachedTargets() const
{
    QJsonObject result;
    const SyncStore *store = m_connection->store();
    for (const QString &target : m_targets)
    {
        const QJsonObject object = (m_scope == Scope::Torrent) ? store->torrents().value(target)
            : store->categories().value(target).toObject();
        result.insert(target, sharingFields(object));
    }
    return result;
}

QJsonObject Remote::TorrentShareLimitsDialog::responseTargets(const QJsonValue &value) const
{
    if (m_scope == Scope::Category)
        return value.toObject();

    const QJsonArray items = value.toArray();
    if (items.size() > m_targets.size())
        return {};
    QJsonObject result;
    for (const QJsonValue &item : items)
    {
        const QJsonObject object = item.toObject();
        const QString hash = object.value(u"hash"_s).toString();
        if (hash.isEmpty() || result.contains(hash))
            return {};
        result.insert(hash, object);
    }
    return result;
}

Remote::TorrentShareLimitsDialog::Values Remote::TorrentShareLimitsDialog::editorValues() const
{
    Values values = *m_baseline;
    const auto threshold = [](QComboBox *combo, const double number)
    {
        const int mode = combo->currentData().toInt();
        return (mode == 0) ? number : mode;
    };
    if (m_ratioEditable)
        values.ratio = threshold(m_ui->comboBoxRatioMode, m_ui->spinBoxRatioValue->value());
    if (m_seedingTimeEditable)
        values.seedingTime = static_cast<int>(threshold(m_ui->comboBoxSeedingTimeMode, m_ui->spinBoxSeedingTimeValue->value()));
    if (m_inactiveSeedingTimeEditable)
        values.inactiveSeedingTime = static_cast<int>(threshold(m_ui->comboBoxInactiveSeedingTimeMode, m_ui->spinBoxInactiveSeedingTimeValue->value()));
    if (m_actionSupported)
        values.action = m_ui->comboBoxAction->currentData().toString();
    if (m_extendedSupported)
        values.mode = m_ui->comboBoxMode->currentData().toString();
    return values;
}

QMap<QString, QString> Remote::TorrentShareLimitsDialog::writeParameters(const Values &values) const
{
    QMap<QString, QString> result;
    const bool torrent = m_scope == Scope::Torrent;
    result.insert(torrent ? u"hashes"_s : u"category"_s, torrent ? m_targets.join(u'|') : m_targets.first());
    if (torrent || (values.ratio != m_baseline->ratio))
        result.insert(u"ratioLimit"_s, QString::number(values.ratio, 'g', 17));
    if (torrent || (values.seedingTime != m_baseline->seedingTime))
        result.insert(u"seedingTimeLimit"_s, QString::number(values.seedingTime));
    if (m_inactiveSupported && (torrent || (values.inactiveSeedingTime != m_baseline->inactiveSeedingTime)))
        result.insert(u"inactiveSeedingTimeLimit"_s, QString::number(values.inactiveSeedingTime));
    if (m_actionSupported && (torrent || (values.action != m_baseline->action)))
        result.insert(u"shareLimitAction"_s, values.action);
    if (m_extendedSupported && (torrent || (values.mode != m_baseline->mode)))
        result.insert(u"shareLimitsMode"_s, values.mode);
    return result;
}

QString Remote::TorrentShareLimitsDialog::confirmationText(const Values &values) const
{
    if (m_targets.size() > 1)
    {
        QString result = tr("Apply these sharing values to all %1 selected torrents?\n\n").arg(m_targets.size())
            + tr("Ratio: %1\n").arg(limitText(values.ratio))
            + tr("Seeding time (minutes): %1\n").arg(limitText(values.seedingTime));
        if (m_inactiveSupported)
            result += tr("Inactive seeding time (minutes): %1\n").arg(limitText(values.inactiveSeedingTime));
        if (m_actionSupported)
            result += tr("Action: %1\n").arg(m_ui->comboBoxAction->currentText());
        if (m_extendedSupported)
            result += tr("Mode: %1\n").arg(m_ui->comboBoxMode->currentText());
        return result + u'\n' + tr("Inherited values resolve for each torrent. Existing eligible torrents may stop, be removed, "
            "or have their server content deleted before readback. Readback cannot undo an action that has already happened.");
    }
    QString result = tr("Review sharing changes for %1:\n\n").arg(m_targets.first())
        + tr("Ratio: %1 -> %2\n").arg(limitText(m_baseline->ratio), limitText(values.ratio))
        + tr("Seeding time (minutes): %1 -> %2\n").arg(limitText(m_baseline->seedingTime), limitText(values.seedingTime));
    if (m_inactiveSupported)
        result += tr("Inactive seeding time (minutes): %1 -> %2\n").arg(limitText(m_baseline->inactiveSeedingTime), limitText(values.inactiveSeedingTime));
    if (m_actionSupported)
        result += tr("Action: %1 -> %2\n").arg(m_baseline->action, values.action);
    if (m_extendedSupported)
        result += tr("Mode: %1 -> %2\n\n").arg(m_baseline->mode, values.mode);
    return result + tr("Inherited values resolve from parent categories and global server settings. Existing eligible torrents may stop, be removed, "
        "or have their server content deleted before readback. A category change affects torrents inheriting its values, including subcategories. "
        "Readback cannot undo an action that has already happened.");
}

void Remote::TorrentShareLimitsDialog::displayValues(const Values &values)
{
    m_ratioEditable = (values.ratio < 0) || ((values.ratio <= (std::numeric_limits<int>::max)())
        && (std::round(values.ratio * 100) / 100 == values.ratio));
    m_seedingTimeEditable = values.seedingTime <= 9999999;
    m_inactiveSeedingTimeEditable = m_inactiveSupported && (values.inactiveSeedingTime <= 9999999);
    const auto modeIndex = [](const double value) { return (value == -2) ? 0 : ((value == -1) ? 1 : 2); };
    m_ui->comboBoxRatioMode->setCurrentIndex(modeIndex(values.ratio));
    m_ui->comboBoxSeedingTimeMode->setCurrentIndex(modeIndex(values.seedingTime));
    m_ui->comboBoxInactiveSeedingTimeMode->setCurrentIndex(modeIndex(values.inactiveSeedingTime));
    if (m_ratioEditable && (values.ratio >= 0))
        m_ui->spinBoxRatioValue->setValue(values.ratio);
    if (m_seedingTimeEditable && (values.seedingTime >= 0))
        m_ui->spinBoxSeedingTimeValue->setValue(values.seedingTime);
    if (m_inactiveSeedingTimeEditable && (values.inactiveSeedingTime >= 0))
        m_ui->spinBoxInactiveSeedingTimeValue->setValue(values.inactiveSeedingTime);
    m_ui->comboBoxAction->setCurrentIndex(m_ui->comboBoxAction->findData(values.action));
    m_ui->comboBoxMode->setCurrentIndex(m_ui->comboBoxMode->findData(values.mode));
    m_ui->comboBoxRatioMode->setToolTip(m_ratioEditable ? QString() : tr("This exact server value is preserved because the editor cannot represent it without rounding."));
    const QString timeHint = tr("This exact server value is preserved because it is outside the editor range.");
    m_ui->comboBoxSeedingTimeMode->setToolTip(m_seedingTimeEditable ? QString() : timeHint);
    m_ui->comboBoxInactiveSeedingTimeMode->setToolTip(m_inactiveSeedingTimeEditable ? QString() : timeHint);
}

void Remote::TorrentShareLimitsDialog::displayMixedFields(const QList<Values> &values)
{
    m_mixed = false;
    const auto markMixed = [this, &values](auto field, QComboBox *combo)
    {
        if (!std::ranges::any_of(values, [this, field](const Values &value)
            { return value.*field != (*m_baseline).*field; }))
        {
            return false;
        }
        m_mixed = true;
        combo->setToolTip({});
        combo->setPlaceholderText(tr("Mixed values — choose a value"));
        combo->setCurrentIndex(-1);
        return true;
    };
    if (markMixed(&Values::ratio, m_ui->comboBoxRatioMode))
    {
        m_ratioEditable = true;
        m_ui->spinBoxRatioValue->setValue(0);
    }
    if (markMixed(&Values::seedingTime, m_ui->comboBoxSeedingTimeMode))
    {
        m_seedingTimeEditable = true;
        m_ui->spinBoxSeedingTimeValue->setValue(0);
    }
    if (m_inactiveSupported && markMixed(&Values::inactiveSeedingTime, m_ui->comboBoxInactiveSeedingTimeMode))
    {
        m_inactiveSeedingTimeEditable = true;
        m_ui->spinBoxInactiveSeedingTimeValue->setValue(0);
    }
    if (m_actionSupported)
        markMixed(&Values::action, m_ui->comboBoxAction);
    if (m_extendedSupported)
        markMixed(&Values::mode, m_ui->comboBoxMode);
}

void Remote::TorrentShareLimitsDialog::handleRead(const QJsonValue &value)
{
    m_reading = false;
    const bool verifying = m_verifying;
    m_verifying = false;
    const bool batch = m_targets.size() > 1;
    const QJsonObject objects = responseTargets(value);
    QJsonObject report;
    QList<Values> values;
    qsizetype matched = 0;
    for (const QString &target : m_targets)
    {
        const QJsonObject object = objects.value(target).toObject();
        const auto parsed = parseValues(object);
        if (parsed)
        {
            values.append(*parsed);
            if (verifying && m_submitted && (*parsed == *m_submitted))
                ++matched;
        }
        const QJsonObject fields = sharingFields(object);
        if (batch)
            report.insert(target, object.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(fields));
        else
            report = fields;
    }
    m_report->setText(tr("Reported sharing values: %1")
        .arg(QString::fromUtf8(QJsonDocument(report).toJson(batch ? QJsonDocument::Indented : QJsonDocument::Compact))));
    if (verifying)
    {
        if (matched != m_targets.size())
        {
            m_baseline.reset();
            m_reloadRequired = true;
            m_status->setText(batch
                ? tr("Verified sharing values for %1 of %2 torrents. Reload before saving again. No automatic retry was made.")
                    .arg(matched).arg(m_targets.size())
                : tr("The server reply does not match the reviewed sharing values. Reload before saving again. No automatic retry was made."));
            updateControls();
            return;
        }
        m_status->setText(tr("Sharing changes were verified on the remote server."));
        m_connection->refresh();
        QDialog::accept();
        return;
    }
    m_baseline.reset();
    m_cachedSnapshot = cachedTargets();
    m_reloadRequired = false;
    if (!values.isEmpty() && (values.size() == m_targets.size()))
    {
        m_baseline = values.first();
        displayValues(*m_baseline);
        if (batch)
            displayMixedFields(values);
    }
    if (!supported())
        m_status->setText(tr("Read-only: qBittorrent %1 does not support this feature.").arg(
            redactSensitiveInfo(m_connection->applicationVersion())));
    else if (!m_baseline)
        m_status->setText(batch ? tr("Read-only: one or more selected torrents are missing or have invalid sharing values.")
            : tr("Read-only: the target is missing or its sharing fields are incomplete, invalid or unknown."));
    else if (m_mixed)
        m_status->setText(tr("Choose a value for each mixed setting before saving."));
    else
        m_status->setText(tr("Sharing values were read from the remote server."));
    updateControls();
}

void Remote::TorrentShareLimitsDialog::readValues(const bool verifyWrite)
{
    if (!m_sameSession || busy() || m_targets.isEmpty() || (m_connection->state() != Connection::State::Connected))
        return;
    if (!verifyWrite)
        m_baseline.reset();
    m_reading = true;
    m_verifying = verifyWrite;
    m_status->setText(verifyWrite ? tr("Reading sharing values back to verify the save…") : tr("Reading sharing values from the remote server…"));
    updateControls();
    m_readID = m_connection->readResource(m_scope == Scope::Torrent ? Operation::TorrentInfo : Operation::Categories,
        m_scope == Scope::Torrent ? QMap<QString, QString> {{u"hashes"_s, m_targets.join(u'|')}} : QMap<QString, QString>());
}

void Remote::TorrentShareLimitsDialog::updateControls()
{
    const bool writable = m_sameSession && !busy() && !m_reloadRequired && m_baseline && supported()
        && (m_connection->state() == Connection::State::Connected);
    m_editor->setEnabled(writable);
    m_ui->comboBoxRatioMode->setEnabled(writable && m_ratioEditable);
    m_ui->comboBoxSeedingTimeMode->setEnabled(writable && m_seedingTimeEditable);
    m_ui->comboBoxInactiveSeedingTimeMode->setEnabled(writable && m_inactiveSeedingTimeEditable);
    const auto custom = [](const QComboBox *combo)
    {
        return (combo->currentIndex() >= 0) && (combo->currentData().toInt() == 0);
    };
    m_ui->spinBoxRatioValue->setEnabled(writable && m_ratioEditable && custom(m_ui->comboBoxRatioMode));
    m_ui->spinBoxSeedingTimeValue->setEnabled(writable && m_seedingTimeEditable && custom(m_ui->comboBoxSeedingTimeMode));
    m_ui->spinBoxInactiveSeedingTimeValue->setEnabled(writable && m_inactiveSeedingTimeEditable && custom(m_ui->comboBoxInactiveSeedingTimeMode));
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(writable && hasChanges());
    m_buttons->button(QDialogButtonBox::Cancel)->setEnabled(!m_writing && !m_verifying);
    m_reload->setEnabled(m_sameSession && !busy() && !m_targets.isEmpty()
        && (m_connection->state() == Connection::State::Connected));
}

void Remote::TorrentShareLimitsDialog::accept()
{
    if (!m_sameSession || busy() || m_reloadRequired || !m_baseline || !supported() || !hasChanges()
        || (m_connection->state() != Connection::State::Connected))
    {
        return;
    }
    const Values values = editorValues();
    const auto parameters = writeParameters(values);
    m_confirming = true;
    updateControls();
    QMessageBox confirmation(QMessageBox::Warning, tr("Review sharing changes"), confirmationText(values),
        QMessageBox::Yes | QMessageBox::Cancel, this);
    confirmation.setObjectName(u"torrentSharingConfirmation"_s);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::Cancel);
    confirmation.setEscapeButton(QMessageBox::Cancel);
    confirmation.button(QMessageBox::Yes)->setText(tr("Save changes"));
    m_confirmation = &confirmation;
    const int result = confirmation.exec();
    m_confirmation.clear();
    m_confirming = false;
    if ((result != QMessageBox::Yes) || !m_sameSession || m_reloadRequired || !m_baseline
        || (editorValues() != values) || (writeParameters(values) != parameters)
        || (m_connection->state() != Connection::State::Connected))
    {
        updateControls();
        return;
    }
    m_submitted = values;
    m_writing = true;
    m_status->setText(tr("Saving sharing values on the remote server…"));
    updateControls();
    m_writeID = m_connection->submit(m_scope == Scope::Torrent ? Operation::SetTorrentShareLimits
        : Operation::SetCategoryShareLimits, parameters);
}

void Remote::TorrentShareLimitsDialog::reject()
{
    if (!m_writing && !m_verifying && !m_confirming)
        QDialog::reject();
}

void Remote::TorrentShareLimitsDialog::closeEvent(QCloseEvent *event)
{
    if (m_writing || m_verifying || m_confirming)
        event->ignore();
    else
        QDialog::closeEvent(event);
}

void Remote::TorrentShareLimitsDialog::invalidateSession()
{
    if (!m_sameSession)
        return;
    m_sameSession = false;
    m_baseline.reset();
    m_reading = false;
    m_writing = false;
    m_verifying = false;
    if (m_confirmation)
        m_confirmation->reject();
    updateControls();
    QDialog::reject();
}

bool Remote::TorrentShareLimitsDialog::supported() const
{
    const auto &profile = m_connection->profile();
    return profile && profile->supports(m_scope == Scope::Torrent ? Feature::TorrentShareLimits : Feature::CategoryShareLimits);
}

bool Remote::TorrentShareLimitsDialog::busy() const
{
    return m_reading || m_writing || m_confirming || m_verifying;
}

bool Remote::TorrentShareLimitsDialog::hasChanges() const
{
    return (m_ui->comboBoxRatioMode->currentIndex() >= 0)
        && (m_ui->comboBoxSeedingTimeMode->currentIndex() >= 0)
        && (!m_inactiveSupported || (m_ui->comboBoxInactiveSeedingTimeMode->currentIndex() >= 0))
        && (!m_actionSupported || (m_ui->comboBoxAction->currentIndex() >= 0))
        && (!m_extendedSupported || (m_ui->comboBoxMode->currentIndex() >= 0))
        && (m_mixed || (editorValues() != *m_baseline));
}
