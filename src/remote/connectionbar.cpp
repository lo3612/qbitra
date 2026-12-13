// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connectionbar.h"

#include <algorithm>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSettings>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "connection.h"
#include "localization.h"
#include "serverprofiles.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString connectionIconName(const Remote::Connection *connection)
    {
        switch (connection->state())
        {
        case Remote::Connection::State::Connected: return u"connected"_s;
        case Remote::Connection::State::Connecting:
        case Remote::Connection::State::Authenticating:
        case Remote::Connection::State::Reconnecting: return u"view-refresh"_s;
        default: return u"disconnected"_s;
        }
    }

}

QStringList Remote::connectionBarFieldOrder(const QSettings *settings)
{
    const QStringList defaults {u"Name"_s, u"Status"_s, u"Address"_s, u"Version"_s, u"Updated"_s};
    auto order = settings ? settings->value(u"GUI/ConnectionBar/Order"_s, defaults).toStringList() : defaults;
    order.removeDuplicates();
    order.removeIf([&defaults](const QString &key) { return !defaults.contains(key); });
    for (const QString &key : defaults)
    {
        if (!order.contains(key))
            order.append(key);
    }
    return order;
}

Remote::ConnectionBar::ConnectionBar(Connection *connection, QSettings *settings, QWidget *parent)
    : QWidget {parent}
    , m_connection {connection}
    , m_settings {settings}
    , m_server {new QToolButton(this)}
    , m_address {new QLabel(this)}
    , m_status {new QLabel(this)}
    , m_version {new QLabel(this)}
    , m_updated {new QLabel(this)}
    , m_layout {new QHBoxLayout(this)}
{
    setObjectName(u"remoteConnectionBar"_s);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_server->setObjectName(u"connectionServerButton"_s);
    m_server->setMinimumWidth(style()->pixelMetric(QStyle::PM_SmallIconSize) + 12);
    m_server->setPopupMode(QToolButton::InstantPopup);
    m_server->installEventFilter(this);
    auto *servers = new QMenu(m_server);
    m_server->setMenu(servers);
    connect(servers, &QMenu::aboutToShow, this, &ConnectionBar::showConnections);
    m_status->setObjectName(u"remoteServerIdentity"_s);
    m_address->setObjectName(u"connectionServerAddress"_s);
    for (auto *label : {m_address, m_status, m_version, m_updated})
    {
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        label->setMinimumWidth(1);
        label->installEventFilter(this);
    }
    if (settings)
    {
        ServerProfileRepository repository(settings);
        connection->updateProfileAvailability(repository.loadError().isEmpty()
            ? std::optional<bool>(!repository.profiles().isEmpty()) : std::nullopt, repository.loadError());
    }
    connect(connection, &Connection::runtimeStateChanged, this, &ConnectionBar::updatePresentation);
    connect(connection, &Connection::stateChanged, this, [this] { updatePresentation(); });
    connect(connection->store(), &SyncStore::changed, this, &ConnectionBar::updatePresentation);
    connect(connection, &Connection::sessionReset, this, [this]
    {
        m_lastSync = {};
        updatePresentation();
    });
    connect(connection, &Connection::synchronized, this, [this]
    {
        m_lastSync = QDateTime::currentDateTimeUtc();
        updatePresentation();
    });
    updatePresentation();
}

QString Remote::ConnectionBar::statusText() const
{
    switch (m_connection->state())
    {
    case Connection::State::Connected: return tr("Connected");
    case Connection::State::Connecting:
    case Connection::State::Authenticating:
    case Connection::State::Reconnecting: return tr("Connecting");
    case Connection::State::AuthenticationRequired:
    case Connection::State::Failed: return tr("Not connected");
    case Connection::State::Disconnected:
        return m_connection->runtimeState().hasProfiles == std::optional<bool>(false)
            ? tr("Not configured") : tr("Not connected");
    }
    return tr("Not connected");
}

QString Remote::ConnectionBar::serverStatusText() const
{
    if (m_connection->state() != Connection::State::Connected)
        return tr("Unavailable");
    const QString status = m_connection->store()->serverState().value(u"connection_status"_s).toString();
    if (status == u"connected") return tr("Online");
    if (status == u"firewalled") return tr("No direct incoming connections");
    return tr("Not listening for incoming connections");
}

QString Remote::ConnectionBar::displayName() const
{
    const QString id = m_connection->runtimeState().targetProfileId;
    if (m_settings && !id.isEmpty())
    {
        ServerProfileRepository repository(m_settings);
        if (const auto profile = repository.profile(id))
            return profile->name;
    }
    if (m_connection->state() == Connection::State::Disconnected)
        return tr("Choose connection");
    return m_lastName.isEmpty() ? tr("Choose connection") : m_lastName;
}

bool Remote::ConnectionBar::detailedTitle() const
{
    return m_settings && m_settings->value(u"GUI/ConnectionBar/DetailedTitle"_s, false).toBool();
}

bool Remote::ConnectionBar::shouldShow() const
{
    const int mode = m_settings ? m_settings->value(u"GUI/ConnectionBar/Visibility"_s, 0).toInt() : 0;
    return mode == 0 || (mode == 1 && m_connection->state() != Connection::State::Connected);
}

void Remote::ConnectionBar::updatePresentation()
{
    const QSize previousSizeHint = sizeHint();
    if (m_connection->state() == Connection::State::Disconnected)
    {
        m_lastName.clear();
        m_lastAddress.clear();
        m_lastSync = {};
    }
    else if (!m_connection->serverUrl().isEmpty())
    {
        m_lastAddress = m_connection->serverUrl().toDisplayString();
        m_lastName = m_connection->serverDisplayName();
    }
    const QString iconName = connectionIconName(m_connection);
    if (m_iconName != iconName)
    {
        m_iconName = iconName;
        setThemedIcon(m_server, iconName);
    }
    const QString name = displayName();
    m_server->setAccessibleName(name);
    // Measure the complete name before rendering an elided version.
    m_server->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_server->setText(name);
    const int nameTextWidth = m_server->fontMetrics().horizontalAdvance(name);
    m_nameTextPadding = (std::max)(0, m_server->sizeHint().width() - nameTextWidth);
    m_namePreferredWidth = m_nameTextPadding + (std::min)(240, nameTextWidth);
    m_server->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_nameIconWidth = m_server->sizeHint().width();
    QString address = m_lastAddress;
    if (!address.isEmpty() && m_settings && m_settings->value(u"GUI/ConnectionBar/AddressFormat"_s, 0).toInt() == 1)
    {
        const QUrl url(address);
        const QString host = url.host().contains(u':') ? u'[' + url.host() + u']' : url.host();
        address = host + u':' + QString::number(url.port(url.scheme() == u"https" ? 443 : 80));
    }
    QString status = statusText();
    if (m_lastSync.isValid() && m_connection->state() != Connection::State::Connected)
        status += u" - "_s + tr("Last synchronized: %1").arg(Remote::numberDateLocale().toString(m_lastSync.toLocalTime().time(), QLocale::ShortFormat));
    const QString version = m_connection->applicationVersion().isEmpty() || m_connection->apiVersion().isEmpty()
        ? QString() : tr("qBittorrent %1 / WebAPI %2").arg(m_connection->applicationVersion(), m_connection->apiVersion());
    const QString updated = m_lastSync.isValid() ? tr("Last synchronized: %1").arg(
        Remote::numberDateLocale().toString(m_lastSync.toLocalTime().time(), QLocale::ShortFormat)) : QString();
    const QList<QPair<QLabel *, QString>> labels {{m_address, address}, {m_status, status},
        {m_version, version}, {m_updated, updated}};
    for (const auto &[label, text] : labels)
    {
        label->setProperty("fullText", text);
        label->setText(text);
    }
    const QString details = name + u'\n' + m_lastAddress + u'\n' + status + u'\n' + version + u'\n' + updated
        + (m_connection->state() == Connection::State::Disconnected ? QString()
            : u'\n' + tr("Server connectivity: %1").arg(serverStatusText()));
    const QString tooltip = u"<qt>"_s + details.toHtmlEscaped().replace(u'\n', u"<br/>"_s) + u"</qt>"_s;
    setToolTip(tooltip);
    m_server->setToolTip(tooltip);
    const QStringList order {u"Name"_s, u"Status"_s, u"Address"_s, u"Version"_s, u"Updated"_s};
    const QMap<QString, QWidget *> fields {{u"Name"_s, m_server}, {u"Status"_s, m_status},
        {u"Address"_s, m_address}, {u"Version"_s, m_version}, {u"Updated"_s, m_updated}};
    if (m_fieldOrder != order)
    {
        m_fieldOrder = order;
        while (auto *item = m_layout->takeAt(0))
            delete item;
        for (const QString &key : order)
        {
            if (fields.contains(key))
                m_layout->addWidget(fields.value(key));
        }
        m_layout->addStretch(1);
    }
    const bool compact = m_settings && m_settings->value(u"GUI/ConnectionBar/Compact"_s, false).toBool();
    m_layout->setSpacing(compact ? 3 : 8);
    updateAdaptiveFields();
    if (previousSizeHint != sizeHint())
        updateGeometry();
}

QSize Remote::ConnectionBar::minimumSizeHint() const
{
    return {(std::max)(m_nameIconWidth, style()->pixelMetric(QStyle::PM_SmallIconSize) + 12),
        m_server->sizeHint().height()};
}

QSize Remote::ConnectionBar::sizeHint() const
{
    int width = minimumSizeHint().width();
    const auto shown = [this](const QString &key, const bool fallback)
    {
        if (key == u"Name" || key == u"Status")
            return true;
        return m_settings ? m_settings->value(u"GUI/ConnectionBar/"_s + key, fallback).toBool() : fallback;
    };
    if (shown(u"Name"_s, true))
        width += (std::max)(0, m_namePreferredWidth - (std::max)(m_nameIconWidth, style()->pixelMetric(QStyle::PM_SmallIconSize) + 12));
    for (const auto &[key, label] : {std::pair {u"Status"_s, m_status}, std::pair {u"Address"_s, m_address},
        std::pair {u"Version"_s, m_version}, std::pair {u"Updated"_s, m_updated}})
    {
        const QString text = label->property("fullText").toString();
        if (shown(key, key == u"Status") && !text.isEmpty())
            width += (std::min)(320, label->fontMetrics().horizontalAdvance(text)) + m_layout->spacing();
    }
    return {width, minimumSizeHint().height()};
}

void Remote::ConnectionBar::updateNameText()
{
    const int available = (std::max)(0, m_server->width() - m_nameTextPadding);
    m_server->setText(m_server->toolButtonStyle() == Qt::ToolButtonIconOnly ? QString()
        : m_server->fontMetrics().elidedText(displayName(), Qt::ElideRight, available));
}

void Remote::ConnectionBar::updateAdaptiveFields()
{
    struct Field
    {
        QString key;
        QLabel *label;
        int preferred;
        int minimum;
        int allocated = 0;
    };
    const auto requested = [this](const QString &key, const bool fallback)
    {
        if (key == u"Name" || key == u"Status")
            return true;
        return m_settings ? m_settings->value(u"GUI/ConnectionBar/"_s + key, fallback).toBool() : fallback;
    };
    QList<Field> fields;
    const QMap<QString, QLabel *> labels {{u"Status"_s, m_status}, {u"Address"_s, m_address},
        {u"Version"_s, m_version}, {u"Updated"_s, m_updated}};
    for (const QString &key : connectionBarFieldOrder(m_settings))
    {
        if (!labels.contains(key))
            continue;
        auto *label = labels.value(key);
        const QString text = label->property("fullText").toString();
        const int preferred = (std::min)(320, label->fontMetrics().horizontalAdvance(text));
        const int readable = label->fontMetrics().horizontalAdvance(key == u"Status"
            ? tr("Authentication required") : u"MMMMMMMMMMMM"_s);
        fields.append({key, label, preferred, (std::min)(preferred, readable)});
    }
    const int spacing = m_layout->spacing();
    const int iconWidth = (std::max)(m_nameIconWidth, style()->pixelMetric(QStyle::PM_SmallIconSize) + 12);
    int nameWidth = iconWidth;
    int used = iconWidth;
    // Keep a readable connection status before adding optional information.
    for (auto &field : fields)
    {
        if (field.key == u"Status" && requested(field.key, true) && field.minimum > 0
            && used + field.minimum + spacing <= width())
        {
            field.allocated = field.minimum;
            used += field.minimum + spacing;
        }
    }
    const int nameMinimum = (std::min)(m_namePreferredWidth,
        m_nameTextPadding + m_server->fontMetrics().horizontalAdvance(u"MMMMMMMM"_s));
    if (requested(u"Name"_s, true) && used + nameMinimum - iconWidth <= width())
    {
        nameWidth = (std::max)(iconWidth, nameMinimum);
        used += nameWidth - iconWidth;
    }
    for (auto &field : fields)
    {
        if (field.key != u"Status" && requested(field.key, false) && field.minimum > 0
            && used + field.minimum + spacing <= width())
        {
            field.allocated = field.minimum;
            used += field.minimum + spacing;
        }
    }
    int remaining = (std::max)(0, width() - used);
    const auto grow = [&remaining](int &allocated, const int preferred)
    {
        const int extra = (std::min)(remaining, (std::max)(0, preferred - allocated));
        allocated += extra;
        remaining -= extra;
    };
    if (nameWidth > iconWidth)
        grow(nameWidth, m_namePreferredWidth);
    for (auto &field : fields)
    {
        if (field.key == u"Status" && field.allocated > 0)
            grow(field.allocated, field.preferred);
    }
    for (auto &field : fields)
    {
        if (field.key != u"Status" && field.allocated > 0)
            grow(field.allocated, field.preferred);
        if (field.allocated > 0)
        {
            field.label->setFixedWidth(field.allocated);
            field.label->setText(field.label->fontMetrics().elidedText(
                field.label->property("fullText").toString(), Qt::ElideMiddle, field.allocated));
        }
        field.label->setVisible(field.allocated > 0);
    }
    m_server->setToolButtonStyle(nameWidth > iconWidth ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    m_server->setFixedWidth(nameWidth);
    updateNameText();
}

void Remote::ConnectionBar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateAdaptiveFields();
}

void Remote::ConnectionBar::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        updatePresentation();
}

bool Remote::ConnectionBar::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize)
    {
        if (watched == m_server)
            updateNameText();
        else if (auto *label = qobject_cast<QLabel *>(watched))
            label->setText(label->fontMetrics().elidedText(label->property("fullText").toString(), Qt::ElideMiddle, label->width()));
    }
    return QWidget::eventFilter(watched, event);
}

void Remote::ConnectionBar::showConnections()
{
    auto *menu = m_server->menu();
    menu->clear();
    if (m_settings)
    {
        ServerProfileRepository repository(m_settings);
        for (const ServerProfile &profile : repository.profiles())
        {
            auto *action = menu->addAction(profile.name);
            action->setToolTip(serverProfileEndpoint(profile));
            connect(action, &QAction::triggered, this, [this, id = profile.id] { emit profileRequested(id); });
        }
        if (!repository.profiles().isEmpty()) menu->addSeparator();
    }
    connect(menu->addAction(tr("Manage connections...")), &QAction::triggered, this, &ConnectionBar::manageRequested);
    const bool disconnected = m_connection->state() == Connection::State::Disconnected;
    if (!disconnected)
    {
        menu->addSeparator();
        connect(menu->addAction(tr("Connection details...")), &QAction::triggered, this, &ConnectionBar::showDetails);
        connect(menu->addAction(tr("Copy server address")), &QAction::triggered, this, [this]
        {
            QApplication::clipboard()->setText(m_lastAddress);
        });
    }
    auto *disconnect = menu->addAction(tr("Disconnect"));
    disconnect->setEnabled(!disconnected);
    connect(disconnect, &QAction::triggered, m_connection, &Connection::disconnectFromServer);
}

void Remote::ConnectionBar::showDetails()
{
    if (m_connection->state() == Connection::State::Disconnected)
        return;
    QDialog details(this);
    details.setObjectName(u"connectionDetailsDialog"_s);
    details.setWindowTitle(tr("Connection details"));
    auto *layout = new QVBoxLayout(&details);
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(form);
    QList<QPair<QString, QLabel *>> fields;
    const auto addField = [&details, form, &fields](const QString &title, const QString &name)
    {
        auto *value = new QLabel(&details);
        value->setObjectName(name);
        value->setTextFormat(Qt::PlainText);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        value->setWordWrap(true);
        form->addRow(title, value);
        fields.append({title, value});
        return value;
    };
    auto *name = addField(tr("Connection:"), u"connectionDetailsName"_s);
    auto *status = addField(tr("Status:"), u"connectionDetailsStatus"_s);
    auto *address = addField(tr("Server address:"), u"connectionDetailsAddress"_s);
    auto *transport = addField(tr("Transport:"), u"connectionDetailsTransport"_s);
    auto *applicationVersion = addField(tr("qBittorrent version:"), u"connectionDetailsApplicationVersion"_s);
    auto *apiVersion = addField(tr("WebAPI version:"), u"connectionDetailsAPIVersion"_s);
    auto *connectivity = addField(tr("Server connectivity:"), u"connectionDetailsConnectivity"_s);
    auto *interval = addField(tr("Refresh interval:"), u"connectionDetailsInterval"_s);
    auto *synchronized = addField(tr("Last synchronized:"), u"connectionDetailsSynchronized"_s);
    const auto refresh = [=, this]
    {
        name->setText(displayName());
        status->setText(statusText());
        address->setText(m_connection->serverUrl().toDisplayString());
        transport->setText(m_connection->serverUrl().scheme() == u"https" ? tr("HTTPS (TLS)") : tr("HTTP (unencrypted)"));
        applicationVersion->setText(m_connection->applicationVersion().isEmpty() ? tr("N/A") : m_connection->applicationVersion());
        apiVersion->setText(m_connection->apiVersion().isEmpty() ? tr("N/A") : m_connection->apiVersion());
        connectivity->setText(serverStatusText());
        interval->setText(tr("%1 ms").arg(Remote::numberDateLocale().toString(m_connection->synchronizationIntervalMs())));
        synchronized->setText(m_lastSync.isValid()
            ? Remote::numberDateLocale().toString(m_lastSync.toLocalTime(), QLocale::ShortFormat) : tr("Not synchronized"));
    };
    connect(m_connection, &Connection::stateChanged, &details, [&details, refresh](const Connection::State state)
    {
        if (state == Connection::State::Disconnected)
            details.reject();
        else
            refresh();
    });
    connect(m_connection, &Connection::synchronized, &details, refresh);
    connect(m_connection->store(), &SyncStore::changed, &details, refresh);
    refresh();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &details);
    auto *copy = buttons->addButton(tr("Copy details"), QDialogButtonBox::ActionRole);
    setThemedIcon(copy, u"edit-copy"_s);
    copy->setObjectName(u"copyConnectionDetails"_s);
    connect(copy, &QPushButton::clicked, &details, [fields]
    {
        QStringList lines;
        for (const auto &[title, value] : fields)
            lines.append(title + u' ' + value->text());
        QApplication::clipboard()->setText(lines.join(u'\n'));
    });
    connect(buttons, &QDialogButtonBox::rejected, &details, &QDialog::reject);
    layout->addWidget(buttons);
    details.resize(520, details.sizeHint().height());
    details.exec();
}

void Remote::ConnectionBar::setShown(const bool shown)
{
    saveSettings({{u"Visibility"_s, shown ? 0 : 2}});
}

void Remote::ConnectionBar::saveSettings(const QVariantMap &values)
{
    if (!m_settings)
        return;
    QSettings writer(m_settings->fileName(), m_settings->format());
    writer.setFallbacksEnabled(m_settings->fallbacksEnabled());
    if (!m_settings->group().isEmpty())
        writer.beginGroup(m_settings->group());
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        writer.setValue(u"GUI/ConnectionBar/"_s + it.key(), it.value());
    writer.sync();
    if (writer.status() != QSettings::NoError)
    {
        QMessageBox::warning(this, tr("Connection bar"), tr("Client settings could not be saved."));
        return;
    }
    m_settings->sync();
    emit settingsChanged();
}

