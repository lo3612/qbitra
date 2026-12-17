// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connectionbar.h"

#include <algorithm>
#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QSet>
#include <QSettings>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtMath>

#include "connection.h"
#include "connectionpanel.h"
#include "localization.h"
#include "sensitiveinfo.h"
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

Remote::ConnectionBar::ConnectionBar(Connection *connection, QSettings *settings, QWidget *parent)
    : QWidget {parent}
    , m_connection {connection}
    , m_settings {settings}
    , m_panel {nullptr}
    , m_server {new QToolButton(this)}
    , m_quickList {new QMenu(this)}
    , m_primary {new QPushButton(this)}
    , m_address {new QLabel(this)}
    , m_status {new QLabel(this)}
    , m_updated {new QLabel(this)}
    , m_layout {new QHBoxLayout(this)}
{
    setObjectName(u"remoteConnectionBar"_s);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_layout->setContentsMargins(0, 0, 0, 0);
    // Child widths describe this frame's allocation, not its supported floor.
    // Let minimumSizeHint() protect only the core state and panel entry.
    m_layout->setSizeConstraint(QLayout::SetNoConstraint);
    m_server->setObjectName(u"connectionServerButton"_s);
    m_server->setMinimumWidth(style()->pixelMetric(QStyle::PM_SmallIconSize) + 12);
    // The entire name area has one meaning: expand or collapse the panel.
    // The summary is the keyboard entry point for the whole connection bar.
    m_server->setFocusPolicy(Qt::StrongFocus);
    m_server->installEventFilter(this);
    connect(m_quickList, &QMenu::aboutToShow, this, &ConnectionBar::populateQuickList);
    connect(m_server, &QToolButton::clicked, this, &ConnectionBar::showPanel);
    m_panel = new ConnectionPanel(this, connection, window());
    connect(m_primary, &QPushButton::clicked, this, &ConnectionBar::triggerPrimaryAction);
    connect(m_panel, &ConnectionPanel::primaryRequested, this, &ConnectionBar::triggerPrimaryAction);
    connect(m_panel, &ConnectionPanel::manageRequested, this, &ConnectionBar::manageRequested);
    connect(m_panel, &ConnectionPanel::settingsRequested, this, &ConnectionBar::settingsRequested);
    connect(m_panel, &ConnectionPanel::disconnectRequested, m_connection, &Connection::disconnectFromServer);
    m_status->setObjectName(u"remoteServerIdentity"_s);
    m_address->setObjectName(u"connectionServerAddress"_s);
    for (auto *label : {m_address, m_status, m_updated})
    {
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        label->setMinimumWidth(1);
        label->installEventFilter(this);
    }
    connect(m_panel, &ConnectionPanel::retryReadRequested, this, [this] { readProfiles(); updatePresentation(); });
    // Fixed summary order, built once: name, status, then the optional address
    // and last-synchronized time, followed by the state-dependent action.
    for (auto *widget : {static_cast<QWidget *>(m_server), static_cast<QWidget *>(m_status),
        static_cast<QWidget *>(m_address), static_cast<QWidget *>(m_updated),
        static_cast<QWidget *>(m_primary)})
        m_layout->addWidget(widget);
    m_layout->addStretch(1);
    connect(connection, &Connection::profileDisplayNameChanged, this, [this](const QString &id, const QString &name)
    {
        const QString displayName = Remote::redactSensitiveInfo(name);
        if (m_profileNames.value(id) == displayName)
            return;
        m_profileNames.insert(id, displayName);
        updatePresentation();
    });
    readProfiles();
    connect(connection, &Connection::runtimeStateChanged, this, &ConnectionBar::updatePresentation);
    connect(connection, &Connection::stateChanged, this, [this] { updatePresentation(); });
    connect(connection->store(), &SyncStore::changed, this, &ConnectionBar::updatePresentation);
    connect(connection, &Connection::sessionReset, this, &ConnectionBar::updatePresentation);
    connect(connection, &Connection::synchronized, this, &ConnectionBar::updatePresentation);
    updatePresentation();
}

Remote::ConnectionBar::PrimaryActionKind Remote::ConnectionBar::primaryActionKind() const
{
    if (m_connection->attemptingConnection())
    {
        return m_connection->reconnectAttempts() > 0
            ? PrimaryActionKind::StopReconnecting : PrimaryActionKind::CancelAttempt;
    }
    const auto &runtime = m_connection->runtimeState();
    if (runtime.preparingProfile)
        return PrimaryActionKind::None;
    // A connected session offers switching even while its first sync runs;
    // data readiness gates remote operations, not this quick action.
    if (m_connection->state() == Connection::State::Connected)
        return PrimaryActionKind::Switch;
    if (!runtime.profileLoadError.isEmpty())
        return PrimaryActionKind::RetryRead;
    if (runtime.targetProfileId.isEmpty() || !m_settings || m_profileErrors.contains(runtime.targetProfileId))
        return PrimaryActionKind::ChooseProfile;
    if (m_connection->state() == Connection::State::Disconnected)
        return PrimaryActionKind::Connect;
    if ((runtime.lastFailure && Connection::isAuthenticationFailure(*runtime.lastFailure))
        || m_connection->state() == Connection::State::AuthenticationRequired)
        return PrimaryActionKind::Reauthenticate;
    if (runtime.lastFailure)
    {
        switch (*runtime.lastFailure)
        {
        case Connection::Failure::TLSCertificate: return PrimaryActionKind::ViewCertificate;
        case Connection::Failure::AccessDenied:
        case Connection::Failure::HTTP:
        case Connection::Failure::InvalidResponse:
        case Connection::Failure::Unsupported: return PrimaryActionKind::ViewDetails;
        default: break;
        }
    }
    return PrimaryActionKind::Retry;
}

QString Remote::ConnectionBar::primaryActionText() const
{
    switch (primaryActionKind())
    {
    case PrimaryActionKind::None: return {};
    case PrimaryActionKind::ChooseProfile: return tr("Choose connection...");
    case PrimaryActionKind::RetryRead: return tr("Retry reading");
    case PrimaryActionKind::Connect: return tr("Connect");
    case PrimaryActionKind::Retry: return tr("Retry");
    case PrimaryActionKind::Reauthenticate: return tr("Re-authenticate…");
    case PrimaryActionKind::ViewCertificate: return tr("View certificate problem");
    case PrimaryActionKind::ViewDetails: return tr("View details");
    case PrimaryActionKind::CancelAttempt: return tr("Cancel connection");
    case PrimaryActionKind::StopReconnecting: return tr("Stop reconnecting");
    case PrimaryActionKind::Disconnect: return tr("Disconnect");
    case PrimaryActionKind::Switch: return tr("Switch...");
    }
    return {};
}

void Remote::ConnectionBar::triggerPrimaryAction()
{
    switch (primaryActionKind())
    {
    case PrimaryActionKind::CancelAttempt:
    case PrimaryActionKind::StopReconnecting:
    case PrimaryActionKind::Disconnect:
        m_connection->disconnectFromServer();
        break;
    case PrimaryActionKind::ChooseProfile:
    case PrimaryActionKind::Switch:
        openQuickList();
        break;
    case PrimaryActionKind::RetryRead:
        readProfiles();
        updatePresentation();
        break;
    case PrimaryActionKind::Connect:
    case PrimaryActionKind::Retry:
    case PrimaryActionKind::Reauthenticate:
        emit profileRequested(m_connection->runtimeState().targetProfileId);
        break;
    case PrimaryActionKind::ViewCertificate:
    case PrimaryActionKind::ViewDetails:
        if (!m_panel->isVisible())
            showPanel();
        m_panel->expandDetails();
        break;
    case PrimaryActionKind::None:
        break;
    }
}

QString Remote::ConnectionBar::failureReasonText() const
{
    const auto &runtime = m_connection->runtimeState();
    if (!runtime.lastFailure)
    {
        return m_connection->state() == Connection::State::AuthenticationRequired
            ? tr("Authentication required") : QString();
    }
    switch (*runtime.lastFailure)
    {
    case Connection::Failure::Transport: return tr("Server unreachable");
    case Connection::Failure::Authentication: return tr("Authentication required");
    case Connection::Failure::InvalidCredentials: return tr("Credentials rejected");
    case Connection::Failure::SessionExpired: return tr("Session expired");
    case Connection::Failure::TLSCertificate: return tr("Certificate problem");
    case Connection::Failure::AccessDenied: return tr("Access denied");
    case Connection::Failure::HTTP: return tr("Server error");
    case Connection::Failure::InvalidResponse: return tr("Unexpected server response");
    case Connection::Failure::Unsupported: return tr("Unsupported server");
    }
    return {};
}

// The session belongs to the profile it successfully connected to. A retained
// connection target or a focused list row is not the current profile.
QString Remote::ConnectionBar::connectedProfileId() const
{
    return m_connection->connectedProfileId();
}

QString Remote::ConnectionBar::statusText() const
{
    switch (m_connection->state())
    {
    case Connection::State::Connected:
        return m_connection->synchronizingData() ? tr("Connected · Synchronizing") : tr("Connected");
    case Connection::State::Connecting:
    case Connection::State::Authenticating:
    case Connection::State::Reconnecting: return tr("Connecting");
    case Connection::State::AuthenticationRequired:
    {
        const QString reason = failureReasonText();
        return reason.isEmpty() ? tr("Not connected") : tr("Not connected") + u" · "_s + reason;
    }
    case Connection::State::Failed:
    {
        QString status = m_connection->runtimeState().retriesExhausted
            ? tr("Not connected · Reconnection stopped") : tr("Not connected");
        const QString reason = failureReasonText();
        if (!reason.isEmpty())
            status += u" · "_s + reason;
        return status;
    }
    case Connection::State::Disconnected:
        return m_connection->runtimeState().hasProfiles == std::optional<bool>(false)
            ? tr("Not configured") : tr("Not connected");
    }
    return tr("Not connected");
}

QString Remote::ConnectionBar::targetConfigurationError() const
{
    return m_profileErrors.value(m_connection->runtimeState().targetProfileId);
}

QString Remote::ConnectionBar::serverStatusText() const
{
    if (!m_connection->dataReady())
        return tr("Unavailable");
    const QString status = m_connection->store()->serverState().value(u"connection_status"_s).toString();
    if (status == u"connected") return tr("Online");
    if (status == u"firewalled") return tr("No direct incoming connections");
    return tr("Not listening for incoming connections");
}

QString Remote::ConnectionBar::displayName() const
{
    const QString id = m_connection->runtimeState().targetProfileId;
    if (m_connection->state() == Connection::State::Connected)
        return Remote::redactSensitiveInfo(m_connection->serverDisplayName());
    if (!id.isEmpty() && m_profileNames.contains(id))
        return m_profileNames.value(id);
    if (m_connection->state() == Connection::State::Disconnected)
        return tr("Choose connection");
    return m_lastName.isEmpty() ? tr("Choose connection") : Remote::redactSensitiveInfo(m_lastName);
}

QDateTime Remote::ConnectionBar::lastSynchronized() const
{
    return m_connection->runtimeState().lastSynchronized;
}

QUrl Remote::ConnectionBar::displayEndpoint() const
{
    if (m_connection->state() == Connection::State::Connected || m_connection->attemptingConnection())
        return m_connection->serverUrl();
    return m_profileEndpoints.value(m_connection->runtimeState().targetProfileId);
}

bool Remote::ConnectionBar::detailedTitle() const
{
    return m_settings && m_settings->value(u"GUI/ConnectionSummary/DetailedTitle"_s, false).toBool();
}

bool Remote::ConnectionBar::showAddress() const
{
    return m_settings && m_settings->value(u"GUI/ConnectionSummary/ShowAddress"_s, false).toBool();
}

bool Remote::ConnectionBar::showLastSynchronization() const
{
    return m_settings && m_settings->value(u"GUI/ConnectionSummary/ShowLastSynchronization"_s, false).toBool();
}

bool Remote::ConnectionBar::shouldShow() const
{
    const Visibility mode = visibility();
    return mode == Visibility::Always || (mode == Visibility::WhenNotReady && !m_connection->dataReady());
}

void Remote::ConnectionBar::updatePresentation()
{
    const QSize previousSizeHint = sizeHint();
    if (m_connection->state() == Connection::State::Disconnected)
    {
        m_lastName.clear();
        m_lastAddress.clear();
    }
    else if (!m_connection->serverUrl().isEmpty())
    {
        m_lastAddress = Remote::filteredEndpoint(m_connection->serverUrl());
        m_lastName = m_connection->serverDisplayName();
    }
    m_primary->setText(primaryActionText());
    m_primary->setVisible(!m_primary->text().isEmpty());
    const QString iconName = connectionIconName(m_connection);
    if (m_iconName != iconName)
    {
        m_iconName = iconName;
        setThemedIcon(m_server, iconName);
    }
    const QString name = displayName();
    const QString status = statusText();
    // Screen readers get the same facts the summary shows as text: target,
    // connection status and whether the first synchronization is still running.
    // Never a colour, an icon or a tooltip alone.
    m_server->setAccessibleName(Remote::redactSensitiveInfo(name + u", "_s + status));
    // Measure the complete name before rendering an elided version.
    m_server->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_server->setText(name);
    const int nameTextWidth = m_server->fontMetrics().horizontalAdvance(name);
    m_nameTextPadding = (std::max)(0, m_server->sizeHint().width() - nameTextWidth);
    m_namePreferredWidth = m_nameTextPadding + nameTextWidth;
    m_server->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_nameIconWidth = m_server->sizeHint().width();
    QString address = m_lastAddress;
    // 0 is host and port, 1 is the filtered full URL.
    if (!address.isEmpty() && m_settings && m_settings->value(u"GUI/ConnectionSummary/AddressFormat"_s, 0).toInt() == 0)
    {
        const QUrl url(address);
        const QString host = url.host().contains(u':') ? u'[' + url.host() + u']' : url.host();
        address = host + u':' + QString::number(url.port(url.scheme() == u"https" ? 443 : 80));
    }
    // Versions appear only in the panel's technical details, never in the summary.
    const QString updated = lastSynchronized().isValid() ? tr("Last synchronized: %1").arg(
        Remote::numberDateLocale().toString(lastSynchronized().toLocalTime().time(), QLocale::ShortFormat)) : QString();
    const QList<QPair<QLabel *, QString>> labels {{m_address, address}, {m_status, status}, {m_updated, updated}};
    for (const auto &[label, text] : labels)
    {
        label->setProperty("fullText", text);
        label->setText(text);
    }
    const QString details = name + u'\n' + m_lastAddress + u'\n' + status + u'\n' + updated
        + (m_connection->state() == Connection::State::Disconnected ? QString()
            : u'\n' + tr("Server connectivity: %1").arg(serverStatusText()));
    const QString tooltip = u"<qt>"_s + Remote::redactSensitiveInfo(details).toHtmlEscaped().replace(u'\n', u"<br/>"_s) + u"</qt>"_s;
    setToolTip(tooltip);
    m_server->setToolTip(tooltip);
    // Spacing follows the active theme and DPI instead of a stored compact mode
    // and the field order is fixed: name, status, then the optional address and
    // last-synchronized time.
    updateAdaptiveFields();
    if (previousSizeHint != sizeHint())
        updateGeometry();
    m_panel->refresh();
    // The summary announces the same translated data status and advice as the
    // panel, including synchronization, without maintaining a second UI state.
    m_server->setAccessibleDescription(m_panel->accessibleDescription());
    // Keep an open list truthful without re-reading profiles on sync polling
    // or rebuilding actions underneath keyboard focus.
    if (m_quickList->isVisible())
        refreshQuickList();
}

QSize Remote::ConnectionBar::minimumSizeHint() const
{
    // At the supported minimum the panel owns the primary action. Neither a
    // long name, optional endpoint nor action caption may inflate that minimum.
    const int iconWidth = m_nameIconWidth;
    const int statusWidth = coreStatusWidth();
    return {iconWidth + statusWidth + m_layout->spacing(),
        (std::max)({m_server->sizeHint().height(), m_primary->sizeHint().height(), m_status->sizeHint().height()})};
}

// Width of the leading state word ("Connected", "Not connected", ...) without
// the optional reason suffix, which may be elided.
//
// Measured by asking the same eliding call that renders the label for the
// smallest width that keeps the word intact. A plain advance is a fraction
// short at fractional device pixel ratios (1.25x, 1.5x), where Qt lays text out
// with sub-pixel advances and elides with integer metrics, so "Connected" became
// "Connect…" and the core status word was lost. The status word is core
// information and must never be traded away.
int Remote::ConnectionBar::coreStatusWidth() const
{
    const QString status = statusText();
    const QString word = status.split(u" · "_s).value(0);
    const auto metrics = m_status->fontMetrics();
    const auto keepWord = [&metrics, &status, &word](const int width)
    {
        return width > 0 && metrics.elidedText(status, Qt::ElideRight, width).startsWith(word);
    };
    // Budget for the word plus the ellipsis that replaces the optional reason,
    // so the rendered label reads "Not connected…" rather than "Not connect…".
    int width = qCeil(QFontMetricsF(metrics).horizontalAdvance(word + u"…"_s));
    for (int slack = 0; slack <= 8 && !keepWord(width); ++slack)
        ++width;
    return width;
}

QSize Remote::ConnectionBar::sizeHint() const
{
    int width = minimumSizeHint().width();
    if (!m_primary->text().isEmpty())
        width += m_primary->sizeHint().width() + m_layout->spacing();
    width += (std::max)(0, m_namePreferredWidth - m_nameIconWidth);
    for (const auto &[shown, label] : {std::pair {true, m_status},
        std::pair {showAddress(), m_address}, std::pair {showLastSynchronization(), m_updated}})
    {
        const QString text = label->property("fullText").toString();
        if (shown && !text.isEmpty())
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
    const auto requested = [this](const QString &key) { return requestedField(key); };
    QList<Field> fields;
    const QMap<QString, QLabel *> labels {{u"Status"_s, m_status}, {u"Address"_s, m_address},
        {u"Updated"_s, m_updated}};
    for (const QString &key : {u"Name"_s, u"Status"_s, u"Address"_s, u"Updated"_s})
    {
        if (!labels.contains(key))
            continue;
        auto *label = labels.value(key);
        const QString text = label->property("fullText").toString();
        // Measure with fractional metrics for the same reason as the core
        // status width: a truncated integer advance under-allocates at
        // fractional DPI and elides the last glyph of a word that fits.
        const QFontMetricsF metrics(label->fontMetrics());
        const int preferred = (std::min)(320, qCeil(metrics.horizontalAdvance(text)));
        const int readable = qCeil(metrics.horizontalAdvance(key == u"Status"
            ? tr("Authentication required") : u"MMMMMMMMMMMM"_s));
        fields.append({key, label, preferred, (std::min)(preferred, readable)});
    }
    const int spacing = m_layout->spacing();
    const int iconWidth = m_nameIconWidth;
    int nameWidth = iconWidth;
    const QSize preferredAction = m_primary->text().isEmpty() ? QSize(0, 0) : m_primary->sizeHint();
    const bool showAction = !m_primary->text().isEmpty()
        && width() >= minimumSizeHint().width() + preferredAction.width() + spacing;
    m_primary->setVisible(showAction);
    const QSize action = showAction ? preferredAction : QSize(0, 0);
    int used = iconWidth + action.width() + (showAction ? spacing : 0);
    // Degradation order on narrow windows: the optional address and last-sync
    // time go first, then the name is elided. The leading connection status
    // word always stays readable.
    for (auto &field : fields)
    {
        if (field.key != u"Status" || !requested(field.key) || field.minimum <= 0)
            continue;
        field.allocated = (std::min)(field.minimum, coreStatusWidth());
        used += field.allocated + spacing;
    }
    const int nameMinimum = (std::min)(m_namePreferredWidth,
        m_nameTextPadding + m_server->fontMetrics().horizontalAdvance(u"MMMMMMMM"_s));
    // Reserve the whole preferred name before handing out optional fields.
    // Otherwise an address fits first and the name is elided while an optional
    // field is still visible, reversing the documented degradation order.
    const int nameTarget = requested(u"Name"_s) ? m_namePreferredWidth : iconWidth;
    bool nameComplete = false;
    if (nameTarget > iconWidth && used + nameTarget - iconWidth <= width())
    {
        nameWidth = nameTarget;
        used += nameTarget - iconWidth;
        nameComplete = true;
    }
    else if (requested(u"Name"_s) && used + nameMinimum - iconWidth <= width())
    {
        nameWidth = (std::max)(iconWidth, nameMinimum);
        used += nameWidth - iconWidth;
    }
    // Optional fields may only appear once the complete target name has room.
    // If the name must be elided, they stay hidden until it fits in full again.
    if (nameComplete)
    {
        for (auto &field : fields)
        {
            if (field.key == u"Status" || !requested(field.key) || field.minimum <= 0
                || used + field.minimum + spacing > width())
                continue;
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
            // The status must keep its leading state word visible; the brief
            // reason may be truncated at the end on narrow layouts.
            field.label->setText(field.label->fontMetrics().elidedText(
                field.label->property("fullText").toString(),
                field.key == u"Status" ? Qt::ElideRight : Qt::ElideMiddle, field.allocated));
        }
        field.label->setVisible(field.allocated > 0);
    }
    // Grow the name last: it only takes space left after the core status and
    // whichever optional fields still fit.
    if (nameWidth > iconWidth)
    {
        int extra = (std::min)(remaining, (std::max)(0, m_namePreferredWidth - nameWidth));
        nameWidth += extra;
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

bool Remote::ConnectionBar::requestedField(const QString &key) const
{
    if (key == u"Name" || key == u"Status")
        return true;
    if (key == u"Address")
        return showAddress();
    return showLastSynchronization();
}

bool Remote::ConnectionBar::eventFilter(QObject *watched, QEvent *event)
{
    // Enter/Space on the focused summary opens the same panel as a click, and
    // the list key opens the quick switch list.
    if (watched == m_server && event->type() == QEvent::KeyPress)
    {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() == Qt::NoModifier
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Space))
        {
            showPanel();
            key->accept();
            return true;
        }
    }
    if (event->type() == QEvent::Resize)
    {
        if (watched == m_server)
            updateNameText();
        else if (auto *label = qobject_cast<QLabel *>(watched))
            label->setText(label->fontMetrics().elidedText(label->property("fullText").toString(),
                label == m_status ? Qt::ElideRight : Qt::ElideMiddle, label->width()));
    }
    return QWidget::eventFilter(watched, event);
}

QList<Remote::ServerProfile> Remote::ConnectionBar::readProfiles()
{
    if (!m_settings)
        return {};
    ServerProfileRepository repository(m_settings);
    if (!repository.loadError().isEmpty())
    {
        // Failed reads do not prove that the retained target has disappeared.
        m_connection->updateProfileAvailability(std::nullopt, repository.loadError());
        return {};
    }
    const auto profiles = repository.profiles();
    m_profileNames.clear();
    m_profileEndpoints.clear();
    m_profileErrors.clear();
    const QString displayId = m_connection->state() == Connection::State::Connected
        ? connectedProfileId() : m_connection->runtimeState().targetProfileId;
    for (const auto &profile : profiles)
    {
        if (!profile.configurationError.isEmpty())
        {
            m_profileErrors.insert(profile.id, profile.configurationError);
            m_profileNames.insert(profile.id, tr("Configuration abnormal"));
            continue;
        }
        m_profileNames.insert(profile.id, Remote::redactSensitiveInfo(profile.name));
        m_profileEndpoints.insert(profile.id, QUrl(Remote::filteredEndpoint(QUrl(serverProfileEndpoint(profile)))));
        // 只发布有效读取的名称，损坏档案不能覆盖健康会话的展示名。
        if (profile.id == displayId)
            m_connection->updateProfileDisplayName(profile.id, profile.name);
    }
    if (!m_connection->runtimeState().targetProfileId.isEmpty()
        && !repository.profile(m_connection->runtimeState().targetProfileId))
        m_connection->clearTargetProfile();
    m_connection->updateProfileAvailability(!profiles.isEmpty(), {}, repository.configurationError());
    return profiles;
}

// Each entry is name plus endpoint, and identity is the profile id: same-name
// profiles and profiles sharing one endpoint remain distinguishable.
void Remote::ConnectionBar::populateQuickList()
{
    auto *menu = m_quickList;
    menu->clear();
    // Rebuild the whole list before any availability notification can ask an
    // already visible menu to refresh itself.
    const QScopedValueRollback rebuilding(m_quickListRebuilding, true);
    const QString connectedId = connectedProfileId();
    const bool busy = m_connection->attemptingConnection() || m_connection->runtimeState().preparingProfile;
    if (m_settings)
    {
        const auto profiles = readProfiles();
        const auto &runtime = m_connection->runtimeState();
        if (!runtime.profileLoadError.isEmpty())
        {
            menu->addAction(tr("Unable to read connection profiles."))->setEnabled(false);
            connect(menu->addAction(tr("Retry reading")), &QAction::triggered, this, [this]
            {
                // Only reload local profiles. Never submit the retained target.
                readProfiles();
                updatePresentation();
            });
        }
        else if (runtime.hasProfiles == std::optional<bool>(false))
            menu->addAction(tr("No saved connections."))->setEnabled(false);
        const auto displayLabel = [this](const ServerProfile &profile) -> QString
        {
            if (!profile.configurationError.isEmpty())
                return tr("Configuration abnormal") + u" — "_s + profile.configurationError;
            return Remote::redactSensitiveInfo(profile.name) + u"  "_s
                + Remote::redactSensitiveInfo(Remote::filteredEndpoint(QUrl(serverProfileEndpoint(profile))));
        };
        for (const ServerProfile &profile : profiles)
        {
            QString label = displayLabel(profile);
            // Only collision labels (same name and endpoint) need an identity
            // hint; the visible name/endpoint pair stays the normal case.
            if (profile.configurationError.isEmpty()
                && std::count_if(profiles.cbegin(), profiles.cend(), [&label, &displayLabel](const ServerProfile &other)
                { return displayLabel(other) == label; }) > 1)
                label += u"  ["_s + profile.id + u']';
            auto *action = menu->addAction(label);
            action->setData(profile.id);
            action->setProperty("profileLabel", label);
            if (!connectedId.isEmpty() && profile.id == connectedId)
                action->setText(label + u"  "_s + tr("(Current)"));
            action->setToolTip(profile.configurationError.isEmpty()
                ? Remote::redactSensitiveInfo(Remote::filteredEndpoint(QUrl(serverProfileEndpoint(profile))))
                : profile.configurationError);
            action->setEnabled(!busy && profile.configurationError.isEmpty()
                && m_connection->runtimeState().profileLoadError.isEmpty());
            connect(action, &QAction::triggered, this, [this, id = profile.id]
            {
                if (m_connection->attemptingConnection() || m_connection->runtimeState().preparingProfile
                    || !m_connection->runtimeState().profileLoadError.isEmpty())
                    return;
                // The current session already serves this profile; only close.
                if (!id.isEmpty() && (m_connection->connectedProfileId() == id))
                    return;
                emit profileRequested(id);
            });
        }
        if (!menu->actions().isEmpty()) menu->addSeparator();
    }
    // Management belongs to the full manager; the quick list never duplicates
    // its add/edit/delete forms. Disconnect stays a secondary panel action.
    connect(menu->addAction(tr("Manage connections...")), &QAction::triggered, this, &ConnectionBar::manageRequested);
}

void Remote::ConnectionBar::refreshQuickList()
{
    if (m_quickListRebuilding)
        return;
    const bool busy = m_connection->attemptingConnection() || m_connection->runtimeState().preparingProfile;
    const QString current = connectedProfileId();
    for (auto *action : m_quickList->actions())
    {
        const QString id = action->data().toString();
        if (id.isEmpty())
            continue;
        action->setEnabled(!busy && !m_profileErrors.contains(id)
            && m_connection->runtimeState().profileLoadError.isEmpty());
        const QString label = action->property("profileLabel").toString();
        action->setText(label + (id == current ? u"  "_s + tr("(Current)") : QString()));
    }
}

void Remote::ConnectionBar::openQuickList()
{
    // The panel action also opens this same list, including when the summary
    // is hidden. Capture its anchor before dismissing the panel.
    auto *anchor = m_panel->isVisible() ? static_cast<QWidget *>(m_panel) : m_primary;
    const QPoint position = anchor->mapToGlobal(QPoint(0, anchor->height()));
    m_panel->dismiss();
    m_quickList->popup(position);
}

void Remote::ConnectionBar::showPanel()
{
    if (m_panel->isVisible())
    {
        m_panel->dismiss();
        return;
    }
    readProfiles();
    updatePresentation();
    m_panel->showNear(QRect(m_server->mapToGlobal(QPoint(0, 0)), m_server->size()), m_server);
}

void Remote::ConnectionBar::showPanelAt(const QPoint &globalAnchor)
{
    if (m_panel->isVisible())
        m_panel->dismiss();
    readProfiles();
    updatePresentation();
    m_panel->showNear(QRect(globalAnchor, QSize(1, 1)));
}

Remote::ConnectionBar::Visibility Remote::ConnectionBar::visibility() const
{
    return static_cast<Visibility>(qBound(0,
        m_settings ? m_settings->value(u"GUI/ConnectionSummary/Visibility"_s, 0).toInt() : 0, 2));
}

void Remote::ConnectionBar::setVisibility(const Visibility visibility)
{
    saveSettings({{u"Visibility"_s, static_cast<int>(visibility)}});
}

void Remote::ConnectionBar::saveSettings(const QVariantMap &values)
{
    if (!m_settings)
        return;
    QSettings writer(m_settings->fileName(), m_settings->format());
    writer.setFallbacksEnabled(m_settings->fallbacksEnabled());
    if (!m_settings->group().isEmpty())
        writer.beginGroup(m_settings->group());
    QVariantMap previous;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
    {
        const QString key = u"GUI/ConnectionSummary/"_s + it.key();
        if (writer.contains(key))
            previous.insert(key, writer.value(key));
        writer.setValue(key, it.value());
    }
    writer.sync();
    if (writer.status() != QSettings::NoError)
    {
        // QSettings shares a cache even after a failed write. Restore only new
        // preference keys so later presentation updates cannot consume failed input.
        for (auto it = values.cbegin(); it != values.cend(); ++it)
        {
            const QString key = u"GUI/ConnectionSummary/"_s + it.key();
            if (previous.contains(key))
                writer.setValue(key, previous.value(key));
            else
                writer.remove(key);
        }
        writer.sync();
        QMessageBox::warning(this, tr("Connection bar"), tr("Client settings could not be saved."));
        return;
    }
    m_settings->sync();
    emit settingsChanged();
}

