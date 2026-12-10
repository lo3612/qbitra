// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612

#include "servercookiesdialog.h"

#include <algorithm>

#include <QCheckBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QStringConverter>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "connection.h"
#include "localization.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    const auto KEY_COOKIE_NAME = u"name"_s;
    const auto KEY_COOKIE_DOMAIN = u"domain"_s;
    const auto KEY_COOKIE_PATH = u"path"_s;
    const auto KEY_COOKIE_VALUE = u"value"_s;
    const auto KEY_COOKIE_EXPIRATION = u"expirationDate"_s;

    bool validCookieRow(const QJsonValue &value)
    {
        if (!value.isObject())
            return false;
        const auto cookie = value.toObject();
        const auto expiration = cookie.value(KEY_COOKIE_EXPIRATION);
        return cookie.value(KEY_COOKIE_NAME).isString() && cookie.value(KEY_COOKIE_DOMAIN).isString()
            && cookie.value(KEY_COOKIE_PATH).isString() && cookie.value(KEY_COOKIE_VALUE).isString()
            && (expiration.isUndefined() || expiration.isDouble());
    }
}

Remote::ServerCookiesDialog::ServerCookiesDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_connection(connection)
    , m_tree(new QTreeWidget(this))
    , m_status(new QLabel(this))
    , m_add(new QPushButton(tr("Add"), this))
    , m_edit(new QPushButton(tr("Edit"), this))
    , m_remove(new QPushButton(tr("Remove"), this))
    , m_reload(new QPushButton(tr("Retry"), this))
{
    setWindowTitle(tr("Manage server cookies"));
    resize(650, 380);
    auto *layout = new QVBoxLayout(this);
    auto *description = new QLabel(tr("These cookies are used by qBittorrent on the connected server. "
        "Saving replaces the server's cookie list."), this);
    description->setWordWrap(true);
    layout->addWidget(description);

    m_tree->setObjectName(u"serverCookieList"_s);
    m_tree->setHeaderLabels({tr("Domain"), tr("Path"), tr("Name"), tr("Expiration")});
    m_tree->setRootIsDecorated(false);
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setSectionResizeMode(QHeaderView::Stretch);
    layout->addWidget(m_tree);

    auto *actions = new QHBoxLayout;
    actions->addWidget(m_add);
    actions->addWidget(m_edit);
    actions->addWidget(m_remove);
    actions->addStretch();
    actions->addWidget(m_reload);
    layout->addLayout(actions);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    m_save = buttons->button(QDialogButtonBox::Save);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &ServerCookiesDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ServerCookiesDialog::reject);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &ServerCookiesDialog::updateControls);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this]
    {
        editCookie(m_tree->indexOfTopLevelItem(m_tree->currentItem()));
    });
    connect(m_add, &QPushButton::clicked, this, [this] { editCookie(-1); });
    connect(m_edit, &QPushButton::clicked, this, [this]
    {
        editCookie(m_tree->indexOfTopLevelItem(m_tree->currentItem()));
    });
    connect(m_remove, &QPushButton::clicked, this, [this]
    {
        const int row = m_tree->indexOfTopLevelItem(m_tree->currentItem());
        if (row >= 0)
        {
            m_cookies.removeAt(row);
            m_writableValues.removeAt(row);
            m_status->clear();
            rebuild(row);
        }
    });
    connect(m_reload, &QPushButton::clicked, this, &ServerCookiesDialog::load);
    connect(connection, &Connection::sessionReset, this, &ServerCookiesDialog::reject);
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            reject();
    });
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (!m_loadRequest || (id != m_loadRequest))
            return;
        m_loadRequest = 0;
        const auto cookies = value.toArray();
        m_loaded = value.isArray() && std::all_of(cookies.cbegin(), cookies.cend(), validCookieRow);
        if (m_loaded)
        {
            for (const auto &entry : cookies)
            {
                auto cookie = entry.toObject();
                if (cookie.value(KEY_COOKIE_EXPIRATION).toInteger() <= 0)
                    cookie.remove(KEY_COOKIE_EXPIRATION);
                // The WebAPI represents raw bytes as Latin-1 when reading, and writes UTF-8.
                QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
                const QByteArray raw = cookie.value(KEY_COOKIE_VALUE).toString().toLatin1();
                const QString decoded = decoder(raw);
                const bool writable = decoded.toUtf8() == raw;
                if (writable)
                    cookie.insert(KEY_COOKIE_VALUE, decoded);
                m_cookies.append(cookie);
                m_writableValues.append(writable);
            }
            m_original = m_cookies;
            m_originalValuesWritable = !m_writableValues.contains(false);
            m_status->setText(m_cookies.isEmpty() ? tr("The server has no cookies.") : QString());
            rebuild();
        }
        else
        {
            m_status->setText(tr("The server returned an invalid cookie list."));
            updateControls();
        }
    });
    connect(connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &)
    {
        if (!m_loadRequest || (id != m_loadRequest))
            return;
        m_loadRequest = 0;
        m_status->setText(tr("Could not load cookies from the server."));
        updateControls();
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (m_saveRequest && (id == m_saveRequest))
            QDialog::accept();
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &)
    {
        if (!m_saveRequest || (id != m_saveRequest))
            return;
        m_saveRequest = 0;
        m_status->setText(tr("Could not confirm that the server saved the cookies."));
        updateControls();
    });
    load();
}

void Remote::ServerCookiesDialog::load()
{
    const auto &profile = m_connection->profile();
    if (m_loadRequest || m_loaded)
        return;
    if ((m_connection->state() == Connection::State::Connected) && profile && profile->endpoint(Operation::ServerCookies))
    {
        m_status->setText(tr("Loading server cookies…"));
        m_loadRequest = m_connection->readResource(Operation::ServerCookies);
    }
    else
    {
        m_status->setText(tr("Cookie management is unavailable on this connection."));
    }
    updateControls();
}

void Remote::ServerCookiesDialog::rebuild(const int selectedRow)
{
    m_tree->clear();
    for (qsizetype row = 0; row < m_cookies.size(); ++row)
    {
        const auto cookie = m_cookies.at(row).toObject();
        const auto expiration = cookie.value(KEY_COOKIE_EXPIRATION);
        const QString displayedExpiration = expiration.isUndefined() ? tr("Session")
            : Remote::numberDateLocale().toString(QDateTime::fromSecsSinceEpoch(expiration.toInteger()), QLocale::ShortFormat);
        auto *item = new QTreeWidgetItem(m_tree, {cookie.value(KEY_COOKIE_DOMAIN).toString(), cookie.value(KEY_COOKIE_PATH).toString(),
            cookie.value(KEY_COOKIE_NAME).toString(), displayedExpiration});
        if (!m_writableValues.at(row))
            item->setToolTip(2, tr("Replace this cookie's value or remove the cookie before saving."));
    }
    if (m_tree->topLevelItemCount() > 0)
        m_tree->setCurrentItem(m_tree->topLevelItem(std::clamp(selectedRow, 0, m_tree->topLevelItemCount() - 1)));
    if (m_writableValues.contains(false))
        m_status->setText(tr("Some cookie values cannot be sent back unchanged. Replace or remove those cookies before saving."));
    updateControls();
}

void Remote::ServerCookiesDialog::updateControls()
{
    const auto &profile = m_connection->profile();
    const bool connected = (m_connection->state() == Connection::State::Connected) && profile.has_value();
    const bool editable = connected && m_loaded && !m_saveRequest && profile->endpoint(Operation::SetServerCookies);
    const bool hasSelection = m_tree->currentItem();
    m_add->setEnabled(editable);
    m_edit->setEnabled(editable && hasSelection);
    m_remove->setEnabled(editable && hasSelection);
    m_reload->setVisible(connected && profile->endpoint(Operation::ServerCookies) && !m_loaded && !m_loadRequest);
    m_save->setEnabled(editable && !m_writableValues.contains(false)
        && (!m_originalValuesWritable || (m_cookies != m_original)));
}

void Remote::ServerCookiesDialog::editCookie(const int row)
{
    if (!m_add->isEnabled() || (row >= m_cookies.size()))
        return;
    auto cookie = (row < 0) ? QJsonObject() : m_cookies.at(row).toObject();
    QDialog editor(this);
    editor.setWindowTitle((row < 0) ? tr("Add server cookie") : tr("Edit server cookie"));
    auto *form = new QFormLayout(&editor);
    auto *domain = new QLineEdit(cookie.value(KEY_COOKIE_DOMAIN).toString(), &editor);
    auto *path = new QLineEdit(cookie.value(KEY_COOKIE_PATH).toString(u"/"_s), &editor);
    auto *name = new QLineEdit(cookie.value(KEY_COOKIE_NAME).toString(), &editor);
    auto *value = new QLineEdit(&editor);
    value->setEchoMode(QLineEdit::Password);
    value->setText(cookie.value(KEY_COOKIE_VALUE).toString());
    value->setDragEnabled(false);
    value->setInputMethodHints(Qt::ImhHiddenText | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    const bool writableValue = (row < 0) || m_writableValues.at(row);
    if (!writableValue)
        value->setToolTip(tr("The server requires a replacement value for this cookie."));
    form->addRow(tr("&Domain"), domain);
    form->addRow(tr("&Path"), path);
    form->addRow(tr("&Name"), name);
    form->addRow(tr("&Value"), value);
    auto *session = new QCheckBox(tr("Session cookie"), &editor);
    auto *expiration = new QDateTimeEdit(&editor);
    expiration->setCalendarPopup(true);
    const auto seconds = cookie.value(KEY_COOKIE_EXPIRATION);
    session->setChecked(seconds.isUndefined());
    expiration->setDateTime(seconds.isUndefined() ? QDateTime::currentDateTime().addDays(1)
        : QDateTime::fromSecsSinceEpoch(seconds.toInteger()));
    expiration->setDisabled(session->isChecked());
    form->addRow(session);
    form->addRow(tr("E&xpires (local time)"), expiration);
    connect(session, &QCheckBox::toggled, expiration, &QDateTimeEdit::setDisabled);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &editor);
    form->addRow(buttons);
    const auto updateOK = [name, domain, buttons]
    {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!name->text().trimmed().isEmpty()
            && !domain->text().trimmed().isEmpty());
    };
    connect(name, &QLineEdit::textChanged, &editor, updateOK);
    connect(domain, &QLineEdit::textChanged, &editor, updateOK);
    updateOK();
    connect(buttons, &QDialogButtonBox::accepted, &editor, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
    connect(this, &QDialog::finished, &editor, &QDialog::reject);
    if ((editor.exec() != QDialog::Accepted) || (m_connection->state() != Connection::State::Connected))
        return;

    cookie.insert(KEY_COOKIE_DOMAIN, domain->text().trimmed());
    cookie.insert(KEY_COOKIE_PATH, path->text());
    cookie.insert(KEY_COOKIE_NAME, name->text().trimmed());
    cookie.insert(KEY_COOKIE_VALUE, value->text());
    if (session->isChecked())
        cookie.remove(KEY_COOKIE_EXPIRATION);
    else
        cookie.insert(KEY_COOKIE_EXPIRATION, expiration->dateTime().toSecsSinceEpoch());
    if (row < 0)
    {
        m_cookies.append(cookie);
        m_writableValues.append(true);
    }
    else
    {
        m_cookies.replace(row, cookie);
        m_writableValues[row] = writableValue || value->isModified();
    }
    m_status->clear();
    rebuild((row < 0) ? static_cast<int>(m_cookies.size() - 1) : row);
}

void Remote::ServerCookiesDialog::accept()
{
    if (!m_save->isEnabled())
        return;
    const QString cookies = QString::fromUtf8(QJsonDocument(m_cookies).toJson(QJsonDocument::Compact));
    m_saveRequest = m_connection->submit(Operation::SetServerCookies, {{u"cookies"_s, cookies}});
    m_status->setText(tr("Saving server cookies…"));
    updateControls();
}
