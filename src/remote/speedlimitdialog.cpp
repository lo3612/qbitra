// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "speedlimitdialog.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QDialogButtonBox>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>

#include "connection.h"
#include "ui_speedlimitdialog.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    const std::array<const char *, 4> FIELDS {"up_limit", "dl_limit", "alt_up_limit", "alt_dl_limit"};
}

Remote::SpeedLimitDialog::SpeedLimitDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_ui {std::make_unique<Ui::SpeedLimitDialog>()}
    , m_connection {connection}
{
    m_ui->setupUi(this);
    setObjectName(u"remoteSpeedLimitDialog"_s);
    m_controls = {m_ui->spinUploadLimit, m_ui->spinDownloadLimit, m_ui->spinAltUploadLimit, m_ui->spinAltDownloadLimit};
    m_ui->labelGlobalSpeedIcon->setPixmap(QIcon(u":/icons/slow_off.svg"_s).pixmap(22, 22));
    m_ui->labelAltGlobalSpeedIcon->setPixmap(QIcon(u":/icons/slow.svg"_s).pixmap(22, 22));
    const std::array<QSlider *, 4> sliders {m_ui->sliderUploadLimit, m_ui->sliderDownloadLimit,
        m_ui->sliderAltUploadLimit, m_ui->sliderAltDownloadLimit};
    for (size_t i = 0; i < sliders.size(); ++i)
    {
        QSlider *slider = sliders.at(i);
        slider->setMaximum(10000);
        connect(slider, &QSlider::valueChanged, m_controls.at(i), &QSpinBox::setValue);
        connect(m_controls.at(i), qOverload<int>(&QSpinBox::valueChanged), slider, [slider](const int value)
        {
            slider->setMaximum(std::max(slider->maximum(), value));
            slider->setValue(value);
        });
    }
    connect(m_ui->buttonBox, &QDialogButtonBox::accepted, this, &SpeedLimitDialog::accept);
    connect(m_ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    setEditable(false);
    setWindowTitle(tr("Global Speed Limits — reading server settings…"));
    connect(connection, &Connection::preferencesReceived, this, [this](const quint64 id, const QJsonObject &preferences)
    {
        if (id != m_readID)
            return;
        for (size_t i = 0; i < FIELDS.size(); ++i)
        {
            const QJsonValue value = preferences.value(QLatin1StringView(FIELDS.at(i)));
            if (!value.isDouble() || (value.toDouble() < -1) || (value.toDouble() > std::numeric_limits<int>::max())
                || (std::floor(value.toDouble()) != value.toDouble()))
            {
                setWindowTitle(tr("Global Speed Limits — server fields unavailable"));
                return;
            }
            // The KiB/s wiki text is stale: 3.3.8 changed preference limits to bytes/s.
            // Every supported server (4.0–5.3) therefore uses bytes/s here.
            m_controls.at(i)->setValue(std::max(0, value.toInt()) / 1024);
            // Match the official dialog: compare against the displayed value after
            // spin-box clamping, so an untouched out-of-range limit is not rewritten.
            m_initial.at(i) = m_controls.at(i)->value();
        }
        m_loaded = true;
        const bool editable = m_connection->profile() && m_connection->profile()->supports(Feature::SparsePreferences);
        setWindowTitle(editable ? tr("Global Speed Limits") : tr("Global Speed Limits — read-only on this server"));
        if (!editable)
        {
            const QString explanation = tr("This server can reset unrelated settings when speed limits are updated. Use its WebUI to change limits.");
            m_ui->groupBox->setToolTip(explanation);
            m_ui->groupBox_2->setToolTip(explanation);
            m_ui->buttonBox->button(QDialogButtonBox::Ok)->setToolTip(explanation);
        }
        setEditable(editable);
    });
    connect(connection, &Connection::preferencesFailed, this, [this](const quint64 id, const QString &message)
    {
        if (id == m_readID)
            setWindowTitle(message);
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (id == m_writeID)
            QDialog::accept();
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (id != m_writeID)
            return;
        m_writeID = 0;
        setWindowTitle(message);
        // A failed write may have reached the server. Reopen to read current values.
        m_loaded = false;
        setEditable(false);
    });
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
        {
            m_loaded = false;
            setEditable(false);
            setWindowTitle(tr("Global Speed Limits — connection interrupted; reopen after reconnecting"));
        }
    });
    QTimer::singleShot(0, this, [this] { m_readID = m_connection->readPreferences(); });
}

Remote::SpeedLimitDialog::~SpeedLimitDialog() = default;

void Remote::SpeedLimitDialog::setEditable(const bool editable)
{
    m_ui->groupBox->setEnabled(editable);
    m_ui->groupBox_2->setEnabled(editable);
    m_ui->buttonBox->button(QDialogButtonBox::Ok)->setEnabled(editable);
}

void Remote::SpeedLimitDialog::accept()
{
    if (!m_loaded || m_writeID || (m_connection->state() != Connection::State::Connected)
        || !m_connection->profile() || !m_connection->profile()->supports(Feature::SparsePreferences))
        return;
    QJsonObject patch;
    for (size_t i = 0; i < FIELDS.size(); ++i)
    {
        if (m_controls.at(i)->value() != m_initial.at(i))
            patch.insert(QLatin1StringView(FIELDS.at(i)), m_controls.at(i)->value() * 1024);
    }
    if (patch.isEmpty())
    {
        QDialog::accept();
        return;
    }
    setEditable(false);
    setWindowTitle(tr("Global Speed Limits — waiting for the server…"));
    m_writeID = m_connection->submit(Operation::SetPreferences,
        {{u"json"_s, QString::fromUtf8(QJsonDocument(patch).toJson(QJsonDocument::Compact))}});
}
