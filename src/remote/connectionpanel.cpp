// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connectionpanel.h"

#include <algorithm>

#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtMath>

#include "connectionbar.h"
#include "connection.h"
#include "localization.h"
#include "sensitiveinfo.h"
#include "syncstore.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QLabel *panelValue(QWidget *parent)
    {
        auto *label = new QLabel(parent);
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        label->setWordWrap(true);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return label;
    }

    QLabel *panelTitle(QWidget *parent, const QString &text)
    {
        auto *label = new QLabel(text, parent);
        label->setTextFormat(Qt::PlainText);
        label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        return label;
    }

    // Widest unwrapped line of a label, used for the panel's natural width.
    int labelNaturalWidth(const QLabel *label)
    {
        const QFontMetricsF metrics(label->font());
        int width = 0;
        const auto lines = label->text().split(u'\n');
        for (const QString &line : lines)
            width = (std::max)(width, qCeil(metrics.horizontalAdvance(line)));
        return width + 2 * label->margin() + 2;
    }
}

Remote::ConnectionPanel::ConnectionPanel(ConnectionBar *bar, Connection *connection, QWidget *parent)
    : QFrame {parent}
    , m_bar {bar}
    , m_connection {connection}
    , m_name {panelValue(this)}
    , m_endpoint {panelValue(this)}
    , m_status {panelValue(this)}
    , m_dataStatus {panelValue(this)}
    , m_lastSync {panelValue(this)}
    , m_error {panelValue(this)}
    , m_advice {panelValue(this)}
    , m_unconfirmed {panelValue(this)}
    , m_copyFeedback {panelValue(this)}
    , m_details {new QToolButton(this)}
    , m_detailsBody {new QWidget(this)}
    , m_transport {panelValue(m_detailsBody)}
    , m_applicationVersion {panelValue(m_detailsBody)}
    , m_apiVersion {panelValue(m_detailsBody)}
    , m_incoming {panelValue(m_detailsBody)}
    , m_interval {panelValue(m_detailsBody)}
    , m_retryRead {new QPushButton(tr("Retry reading"), this)}
    , m_primary {new QPushButton(this)}
    , m_dismissUnconfirmed {new QPushButton(tr("Dismiss"), this)}
    , m_manage {new QPushButton(tr("Manage connections..."), this)}
    , m_copyAddress {new QPushButton(tr("Copy address"), this)}
    , m_copyDiagnostics {new QPushButton(tr("Copy diagnostic info"), this)}
    , m_disconnect {new QPushButton(tr("Disconnect"), this)}
    , m_close {new QPushButton(tr("Close"), this)}
    , m_scroller {new QScrollArea(this)}
{
    setObjectName(u"connectionPanel"_s);
    setFrameShape(QFrame::StyledPanel);
    setFrameShadow(QFrame::Raised);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Window);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_DeleteOnClose, false);
    hide();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(8);

    auto *header = new QHBoxLayout;
    auto *title = new QLabel(tr("Connection"), this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    header->addWidget(title);
    header->addStretch(1);
    m_close->setAutoDefault(false);
    header->addWidget(m_close);
    layout->addLayout(header);

    // Long names, endpoints, advice and error text scroll instead of pushing
    // the panel off screen. The reading order inside the viewport stays the
    // specification order: state and reason, then the primary action, then the
    // secondary actions, then the collapsed technical details.
    m_scroller->setObjectName(u"connectionPanelScroll"_s);
    m_scroller->setWidgetResizable(true);
    m_scroller->setFrameShape(QFrame::NoFrame);
    m_scroller->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroller->setFocusPolicy(Qt::NoFocus);
    m_scroller->viewport()->setAutoFillBackground(false);
    auto *content = new QWidget(m_scroller);
    content->setAutoFillBackground(false);
    auto *body = new QVBoxLayout(content);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(8);
    m_scroller->setWidget(content);
    layout->addWidget(m_scroller, 1);

    QFont nameFont = m_name->font();
    nameFont.setBold(true);
    m_name->setFont(nameFont);
    m_endpoint->setObjectName(u"connectionPanelEndpoint"_s);
    body->addWidget(m_name);
    body->addWidget(m_endpoint);

    auto *facts = new QGridLayout;
    facts->setContentsMargins(0, 0, 0, 0);
    facts->setHorizontalSpacing(10);
    facts->setVerticalSpacing(4);
    int row = 0;
    const auto addFact = [facts, &row](const QString &title, QWidget *value)
    {
        facts->addWidget(panelTitle(value->parentWidget(), title), row, 0, Qt::AlignTop);
        facts->addWidget(value, row, 1);
        value->setProperty("panelFactTitle", title);
        ++row;
    };
    addFact(tr("Connection status:"), m_status);
    addFact(tr("Data status:"), m_dataStatus);
    addFact(tr("Last synchronized:"), m_lastSync);
    body->addLayout(facts);
    m_error->setObjectName(u"connectionPanelError"_s);
    body->addWidget(m_error);
    body->addWidget(m_retryRead);
    m_retryRead->setAutoDefault(false);
    connect(m_retryRead, &QPushButton::clicked, this, &ConnectionPanel::retryReadRequested);
    m_advice->setWordWrap(true);
    body->addWidget(m_advice);
    m_unconfirmed->setWordWrap(true);
    auto *unconfirmedRow = new QHBoxLayout;
    unconfirmedRow->setContentsMargins(0, 0, 0, 0);
    unconfirmedRow->addWidget(m_unconfirmed, 1);
    unconfirmedRow->addWidget(m_dismissUnconfirmed);
    body->addLayout(unconfirmedRow);
    connect(m_dismissUnconfirmed, &QPushButton::clicked, m_connection, &Connection::dismissUnconfirmedOperations);
    body->addWidget(m_primary);
    connect(m_primary, &QPushButton::clicked, this, &ConnectionPanel::primaryRequested);

    // Secondary actions wrap onto their own rows when the panel is narrow, so a
    // long translation or a high DPI factor never clips a button label.
    m_secondary = new QGridLayout;
    m_secondary->setContentsMargins(0, 0, 0, 0);
    m_secondary->setHorizontalSpacing(6);
    m_secondary->setVerticalSpacing(6);
    m_secondaryWidgets = {m_manage, m_copyAddress, m_copyDiagnostics, m_disconnect};
    m_secondaryContainer = new QWidget(this);
    m_secondaryContainer->setLayout(m_secondary);
    body->addWidget(m_secondaryContainer);
    m_copyFeedback->hide();
    body->addWidget(m_copyFeedback);
    auto *settings = new QPushButton(tr("Connection bar settings..."), this);
    settings->setAutoDefault(false);
    body->addWidget(settings, 0, Qt::AlignLeft);
    connect(settings, &QPushButton::clicked, this, [this]
    {
        dismiss();
        emit settingsRequested();
    });

    auto *separator = new QFrame(this);
    separator->setFrameShape(QFrame::HLine);
    separator->setFrameShadow(QFrame::Sunken);
    body->addWidget(separator);

    m_details->setObjectName(u"connectionPanelDetails"_s);
    m_details->setCheckable(true);
    m_details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_details->setArrowType(Qt::RightArrow);
    m_details->setText(tr("Technical details"));
    m_details->setAccessibleName(tr("Technical details"));
    m_details->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    body->addWidget(m_details, 0, Qt::AlignLeft);

    auto *detailsLayout = new QGridLayout(m_detailsBody);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setHorizontalSpacing(10);
    detailsLayout->setVerticalSpacing(4);
    int detailsRow = 0;
    const auto addDetail = [detailsLayout, &detailsRow](const QString &title, QWidget *value)
    {
        detailsLayout->addWidget(panelTitle(value->parentWidget(), title), detailsRow, 0, Qt::AlignTop);
        detailsLayout->addWidget(value, detailsRow, 1);
        value->setProperty("panelFactTitle", title);
        ++detailsRow;
    };
    addDetail(tr("Transport:"), m_transport);
    addDetail(tr("qBittorrent version:"), m_applicationVersion);
    addDetail(tr("WebAPI version:"), m_apiVersion);
    addDetail(tr("Remote incoming connectivity:"), m_incoming);
    addDetail(tr("Refresh interval:"), m_interval);
    m_detailsBody->setVisible(false);
    body->addWidget(m_detailsBody);
    body->addStretch(1);

    for (auto *button : {m_primary, m_manage, m_copyAddress, m_copyDiagnostics, m_disconnect, m_close, m_dismissUnconfirmed})
        button->setAutoDefault(false);
    setTabOrder(m_close, m_primary);
    setTabOrder(m_primary, m_manage);
    setTabOrder(m_manage, m_copyAddress);
    setTabOrder(m_copyAddress, m_copyDiagnostics);
    setTabOrder(m_copyDiagnostics, m_disconnect);
    setTabOrder(m_disconnect, m_details);

    connect(m_close, &QPushButton::clicked, this, &ConnectionPanel::dismiss);
    connect(m_manage, &QPushButton::clicked, this, [this]
    {
        dismiss();
        emit manageRequested();
    });
    connect(m_disconnect, &QPushButton::clicked, this, [this]
    {
        dismiss();
        emit disconnectRequested();
    });
    connect(m_copyAddress, &QPushButton::clicked, this, &ConnectionPanel::copyAddress);
    connect(m_copyDiagnostics, &QPushButton::clicked, this, &ConnectionPanel::copyDiagnostics);
    connect(m_details, &QToolButton::toggled, this, &ConnectionPanel::setDetailsExpanded);
    connect(m_connection, &Connection::runtimeStateChanged, this, &ConnectionPanel::refresh);
    connect(m_connection, &Connection::stateChanged, this, [this] { refresh(); });
    connect(m_connection->store(), &SyncStore::changed, this, &ConnectionPanel::refresh);
    refresh();
}

void Remote::ConnectionPanel::refresh()
{
    const QString name = Remote::redactSensitiveInfo(m_bar->displayName());
    m_name->setText(name.isEmpty() ? tr("No connection") : name);
    const QString endpoint = endpointText();
    m_endpoint->setText(endpoint.isEmpty() ? tr("No address available") : endpoint);
    m_endpoint->setToolTip(endpoint);
    const QString status = connectionStatusText();
    m_status->setText(status);
    m_dataStatus->setText(dataStatusText());
    const QString synchronized = lastSyncText();
    m_lastSync->setText(synchronized);
    const QString error = processText();
    const QString advice = adviceText();
    m_error->setText(error);
    m_error->setVisible(!error.isEmpty());
    m_advice->setText(advice);
    m_advice->setVisible(!advice.isEmpty());
    const bool unconfirmed = m_connection->runtimeState().unconfirmedOperations > 0;
    m_unconfirmed->setText(unconfirmed
        ? tr("Operation result unconfirmed — check it after the connection recovers.") : QString());
    m_unconfirmed->setVisible(unconfirmed);
    m_dismissUnconfirmed->setVisible(unconfirmed);
    m_dismissUnconfirmed->setAutoDefault(false);
    const QUrl url = m_bar->displayEndpoint();
    const bool hasTransport = url.isValid() && !url.scheme().isEmpty();
    m_transport->setText(!hasTransport ? tr("N/A")
        : (url.scheme() == u"https" ? tr("HTTPS (TLS)") : tr("HTTP (unencrypted)")));
    m_applicationVersion->setText(m_connection->applicationVersion().isEmpty()
        ? tr("N/A") : Remote::redactSensitiveInfo(m_connection->applicationVersion()));
    m_apiVersion->setText(m_connection->apiVersion().isEmpty() ? tr("N/A")
        : Remote::redactSensitiveInfo(m_connection->apiVersion()));
    m_incoming->setText(incomingStatusText());
    // A millisecond count is technical data; keep digits ASCII even when the
    // UI language uses non-Latin numerals.
    m_interval->setText(tr("%1 ms").arg(QString::number(m_connection->synchronizationIntervalMs())));
    m_copyAddress->setEnabled(!endpoint.isEmpty());
    m_primary->setText(m_bar->primaryActionText());
    const bool readFailed = !m_connection->runtimeState().profileLoadError.isEmpty();
    m_retryRead->setVisible(readFailed);
    m_primary->setVisible(!m_primary->text().isEmpty() && m_primary->text() != m_retryRead->text());
    m_disconnect->setVisible(m_connection->state() == Connection::State::Connected);
    updateAccessibleText(name, status, advice);
    if (isVisible())
        reposition();
}

// Everything a screen reader needs as text: which target the panel describes,
// the connection status, whether data is synchronized, and what the
// error-handling action would do. Colour is never the only cue.
void Remote::ConnectionPanel::updateAccessibleText(const QString &name, const QString &status,
    const QString &advice)
{
    const QString dataStatus = m_dataStatus->text();
    setAccessibleName(tr("Connection panel: %1, %2").arg(name, status));
    const QString explanation = QStringList {m_error->text(), advice}.join(u'\n').trimmed();
    setAccessibleDescription(tr("Data status: %1. %2").arg(dataStatus, explanation));
    m_name->setAccessibleName(name.isEmpty() ? tr("No connection") : name);
    m_primary->setAccessibleName(m_primary->text());
    m_primary->setAccessibleDescription(advice.isEmpty()
        ? tr("Connection status: %1").arg(status)
        : tr("Connection status: %1. %2").arg(status, advice));
    m_retryRead->setAccessibleName(m_retryRead->text());
    m_copyAddress->setAccessibleName(m_copyAddress->text());
    m_copyDiagnostics->setAccessibleName(m_copyDiagnostics->text());
    m_manage->setAccessibleName(m_manage->text());
    m_disconnect->setAccessibleName(m_disconnect->text());
    m_close->setAccessibleName(m_close->text());
    m_status->setAccessibleName(tr("Connection status: %1").arg(status));
    m_dataStatus->setAccessibleName(tr("Data status: %1").arg(dataStatus));
}

QString Remote::ConnectionPanel::connectionStatusText() const
{
    if (m_connection->state() == Connection::State::Connected)
        return tr("Connected");
    if (m_connection->attemptingConnection())
        return tr("Connecting");
    if (m_connection->state() == Connection::State::Disconnected
        && m_connection->runtimeState().hasProfiles == std::optional<bool>(false))
        return tr("Not configured");
    return tr("Not connected");
}

QString Remote::ConnectionPanel::processText() const
{
    QStringList lines;
    const auto &runtime = m_connection->runtimeState();
    if (m_connection->attemptingConnection())
    {
        if (m_connection->reconnectAttempts() > 0)
            lines.append(tr("Reconnecting — attempt %1 of %2").arg(m_connection->reconnectAttempts())
                .arg(m_connection->maxReconnectAttempts()));
        else if (runtime.attemptKind == Connection::AttemptKind::Switch)
            lines.append(tr("Switching server"));
        else if (runtime.attemptKind == Connection::AttemptKind::Retry)
            lines.append(tr("Retrying"));
        else
            lines.append(tr("Establishing connection"));
    }
    else if (runtime.retriesExhausted)
        lines.append(tr("Reconnection stopped"));
    if (m_connection->state() == Connection::State::Connected && runtime.targetProfileId.isEmpty())
        lines.append(tr("Next connection: choose a profile"));
    const QString error = technicalErrorText();
    if (!error.isEmpty())
        lines.append(error);
    return lines.join(u'\n');
}

QString Remote::ConnectionPanel::endpointText() const
{
    return Remote::filteredEndpoint(m_bar->displayEndpoint());
}

QString Remote::ConnectionPanel::dataStatusText() const
{
    const bool synchronized = m_bar->lastSynchronized().isValid();
    switch (m_connection->state())
    {
    case Connection::State::Connected:
        return m_connection->dataReady() ? tr("Data ready")
            : synchronized ? tr("Restoring data") : tr("Synchronizing data");
    case Connection::State::Connecting:
    case Connection::State::Authenticating:
    case Connection::State::Reconnecting:
        return synchronized ? tr("Waiting for data — showing cached tasks") : tr("Waiting for data");
    case Connection::State::AuthenticationRequired:
    case Connection::State::Failed:
        return synchronized ? tr("Not updated — showing cached tasks") : tr("Data unavailable");
    case Connection::State::Disconnected:
        return synchronized ? tr("Not updated — showing cached tasks") : tr("Data unavailable");
    }
    return tr("Data unavailable");
}

QString Remote::ConnectionPanel::lastSyncText() const
{
    const QDateTime synchronized = m_bar->lastSynchronized();
    return synchronized.isValid()
        ? Remote::numberDateLocale().toString(synchronized.toLocalTime(), QLocale::ShortFormat)
        : tr("Not synchronized");
}

QString Remote::ConnectionPanel::incomingStatusText() const
{
    // Data readiness is a separate question; without synchronized facts the
    // server's incoming state is not yet known.
    if (!m_connection->dataReady())
        return tr("Unknown");
    const QJsonObject &state = m_connection->store()->serverState();
    const QString status = state.value(u"connection_status"_s).toString();
    if (status == u"connected") return tr("Normal");
    if (status == u"firewalled") return tr("Restricted — no direct incoming connections");
    if (status == u"disconnected") return tr("Not listening for incoming connections");
    return tr("Unknown");
}

QString Remote::ConnectionPanel::technicalErrorText() const
{
    const auto &runtime = m_connection->runtimeState();
    QStringList errors;
    if (!runtime.errorMessage.isEmpty())
        errors.append(runtime.errorMessage);
    if (!runtime.profileLoadError.isEmpty())
        errors.append(tr("Unable to read connection profiles.") + u'\n' + runtime.profileLoadError);
    // A usable session keeps its own facts; local profile damage is only
    // explained when no session is available to manage that server.
    else if (!runtime.profileConfigurationError.isEmpty()
        && (m_connection->state() != Connection::State::Connected)
        && (runtime.targetProfileId.isEmpty() || !m_bar->targetConfigurationError().isEmpty()))
        errors.append(tr("Configuration abnormal") + u'\n' + runtime.profileConfigurationError
            + u'\n' + tr("Check the saved profiles in Manage connections."));
    return Remote::redactSensitiveInfo(errors.join(u'\n'));
}

int Remote::ConnectionPanel::preferredContentWidth() const
{
    int width = 0;
    const QFontMetricsF panelMetrics(font());
    for (const auto *label : findChildren<QLabel *>())
    {
        if (label->text().isEmpty() || !label->isVisibleTo(this))
            continue;
        width = (std::max)(width, labelNaturalWidth(label));
        // A fact row is its title column plus the value column, not the value alone.
        const QString title = label->property("panelFactTitle").toString();
        if (!title.isEmpty())
            width = (std::max)(width, qCeil(panelMetrics.horizontalAdvance(title)) + 10 + labelNaturalWidth(label));
    }
    for (const auto *button : findChildren<QAbstractButton *>())
    {
        if (button->isVisibleTo(this))
            width = (std::max)(width, button->sizeHint().width());
    }
    if (m_unconfirmed->isVisibleTo(this) && m_dismissUnconfirmed->isVisibleTo(this))
        width = (std::max)(width, labelNaturalWidth(m_unconfirmed) + m_unconfirmedRowSpacing
            + m_dismissUnconfirmed->sizeHint().width());
    return width;
}

void Remote::ConnectionPanel::showNear(const QRect &anchorGlobal, QWidget *anchorWidget)
{
    m_anchor = anchorGlobal;
    m_anchorWidget = anchorWidget;
    // A fresh opening always starts collapsed.
    m_details->setChecked(false);
    setDetailsExpanded(false);
    refresh();
    if (!reposition())
        return;
    if (!isVisible())
    {
        if (qApp)
        {
            qApp->removeEventFilter(this);
            qApp->installEventFilter(this);
        }
        show();
    }
    raise();
    focusInitialAction();
}

// Keyboard users land on the first thing they can act on. The state and reason
// are exposed as the panel's accessible text, and the collapsed technical
// details never take the initial focus.
void Remote::ConnectionPanel::focusInitialAction()
{
    for (auto *button : {m_primary, m_retryRead, m_manage, m_copyAddress, m_copyDiagnostics,
        m_disconnect, m_close})
    {
        if (button->isVisible() && button->isEnabled())
        {
            button->setFocus(Qt::PopupFocusReason);
            return;
        }
    }
    m_close->setFocus(Qt::PopupFocusReason);
}

void Remote::ConnectionPanel::dismiss()
{
    auto *anchor = m_anchorWidget;
    m_details->setChecked(false);
    setDetailsExpanded(false);
    m_anchorWidget = nullptr;
    hide();
    // Closing the panel only closes it. Keyboard focus returns to the control
    // that opened it so Enter/Esc keeps working from the same place.
    if (anchor && anchor->isVisible())
        anchor->setFocus(Qt::PopupFocusReason);
}

QString Remote::ConnectionPanel::adviceText() const
{
    const auto failure = m_connection->runtimeState().lastFailure;
    if (!failure || m_connection->attemptingConnection())
        return {};
    if (*failure == Connection::Failure::TLSCertificate)
        return tr("Check the host name, server certificate chain and your system's certificate trust settings.");
    if (Connection::isAuthenticationFailure(*failure))
        return tr("Re-authenticate to enter updated credentials for this connection.");
    if (*failure == Connection::Failure::Transport)
        return tr("Check the server address and network before retrying.");
    return tr("Check the connection settings in Manage connections or select another server.");
}

void Remote::ConnectionPanel::expandDetails()
{
    m_details->setChecked(true);
    m_details->setFocus();
}

bool Remote::ConnectionPanel::detailsExpanded() const
{
    return m_details->isChecked();
}

void Remote::ConnectionPanel::setDetailsExpanded(const bool expanded)
{
    m_detailsBody->setVisible(expanded);
    m_details->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    if (isVisible())
    {
        m_scroller->widget()->adjustSize();
        reposition();
        updateGeometry();
    }
}

bool Remote::ConnectionPanel::reposition()
{
    auto *host = parentWidget();
    if (!host)
        return false;
    // The trigger, not the host's nominal rectangle, selects the screen. Map
    // its usable area into host coordinates (also valid for negative origins)
    // and only place child content in the visible intersection.
    auto *screen = QGuiApplication::screenAt(m_anchor.center());
    if (!screen)
        screen = host->screen();
    QRect bounds = host->rect();
    if (screen)
        bounds = bounds.intersected(QRect(host->mapFromGlobal(screen->availableGeometry().topLeft()),
            screen->availableGeometry().size()));
    if (bounds.isEmpty())
    {
        hide();
        return false;
    }
    const int margin = (std::max)(6, style()->pixelMetric(QStyle::PM_LayoutLeftMargin, nullptr, this));
    const int inset = (std::min)({margin, (bounds.width() - 1) / 2, (bounds.height() - 1) / 2});
    bounds.adjust(inset, inset, -inset, -inset);
    const int maximumWidth = bounds.width();
    const int maximumHeight = bounds.height();
    if (maximumWidth < minimumSizeHint().width() || maximumHeight < minimumSizeHint().height())
    {
        hide();
        return false;
    }
    // The default frame hint ignores the scrolled content, so derive a usable
    // minimum from the widest secondary action plus both side margins.
    int actionWidth = 0;
    for (const auto *button : std::as_const(m_secondaryWidgets))
        actionWidth = (std::max)(actionWidth, button->sizeHint().width());
    const int minimumWidth = (std::min)(maximumWidth, (std::max)({minimumSizeHint().width(),
        actionWidth + layout()->contentsMargins().left() + layout()->contentsMargins().right()
            + 2 * m_scroller->frameWidth(), fontMetrics().averageCharWidth() * 26}));
    // Size to the widest unwrapped line so content is not forced into a narrow
    // fixed-width column and wrapped or scrolled needlessly. Still clamp to the
    // usable area: very long text wraps or scrolls instead of leaving the screen.
    const int scrollerWidth = 2 * frameWidth() + layout()->contentsMargins().left()
        + layout()->contentsMargins().right() + 2 * m_scroller->frameWidth();
    // Keep the panel readable for ordinary content, but do not let one long
    // URL or error sentence stretch it across the whole window; those wrap.
    const int naturalWidth = (std::min)(preferredContentWidth(), 560) + scrollerWidth;
    const int width = std::clamp(naturalWidth, minimumWidth, maximumWidth);
    // The scrolled content never dictates the panel height beyond the visible
    // area: wrapped text is measured at the viewport width, and the viewport
    // scrolls whatever does not fit.
    const int viewportWidth = (std::max)(1, width - scrollerWidth);
    const int scrollBarExtent = m_scroller->verticalScrollBar()->sizeHint().width();
    auto *content = m_scroller->widget();
    const auto measureContent = [&content](const int available)
    {
        return content->layout()->hasHeightForWidth()
            ? content->layout()->totalHeightForWidth(available) : content->layout()->sizeHint().height();
    };
    const int chrome = 2 * frameWidth() + layout()->contentsMargins().top()
        + layout()->contentsMargins().bottom() + layout()->spacing()
        + 2 * m_scroller->frameWidth() + m_close->sizeHint().height();
    int contentWidth = viewportWidth;
    int contentHeight = 0;
    for (int pass = 0; pass < 2; ++pass)
    {
        layoutSecondary(contentWidth);
        contentHeight = measureContent(contentWidth);
        // If a scrollbar is required, reserve its width before measuring wrapped
        // text so the last wrap pass already matches the reduced viewport.
        const int reduced = (std::max)(1, viewportWidth - scrollBarExtent);
        if (contentHeight + chrome <= maximumHeight || contentWidth == reduced)
            break;
        contentWidth = reduced;
    }
    const int preferredHeight = std::clamp(contentHeight + chrome,
        (std::min)(chrome + fontMetrics().height() * 6, maximumHeight), maximumHeight);
    resize(width, preferredHeight);
    // An almost entirely off-screen host may leave less than the native
    // controls' minimum size. Do not expose a clipped panel outside that area.
    if (this->width() > maximumWidth || height() > maximumHeight)
    {
        hide();
        return false;
    }
    layout()->activate();
    // Apply the content geometry in the same pass: the panel and the actions it
    // shows must agree on their position before the next press is routed,
    // otherwise a press computed from a not-yet-laid-out child can fall outside
    // the panel and be mistaken for a click on the window behind it.
    content->layout()->activate();
    const QPoint anchor = host->mapFromGlobal(m_anchor.topLeft());
    const int gap = margin;
    int y = anchor.y() - preferredHeight - gap;
    if (y < bounds.top())
        y = anchor.y() + (std::max)(1, m_anchor.height()) + gap;
    const int x = std::clamp(anchor.x(), bounds.left(), bounds.right() - width + 1);
    y = std::clamp(y, bounds.top(), bounds.bottom() - preferredHeight + 1);
    move(x, y);
    return true;
}

// Lay the secondary actions in as many columns as fit; below the widest label
// they stack. Labels are never squeezed narrower than their size hint.
void Remote::ConnectionPanel::layoutSecondary(const int availableWidth)
{
    if (m_secondaryWidgets.isEmpty())
        return;
    int needed = 0;
    int widest = 0;
    for (const auto *button : std::as_const(m_secondaryWidgets))
    {
        if (button->isHidden())
            continue;
        const int hint = button->sizeHint().width();
        widest = (std::max)(widest, hint);
        needed += hint;
    }
    needed += m_secondary->horizontalSpacing() * (m_secondaryWidgets.size() - 1);
    const int columns = availableWidth >= needed ? m_secondaryWidgets.size()
        : availableWidth >= widest * 3 + m_secondary->horizontalSpacing() * 2 ? 3
        : availableWidth >= widest * 2 + m_secondary->horizontalSpacing() ? 2 : 1;
    while (auto *item = m_secondary->takeAt(0))
        delete item;
    int row = 0;
    int column = 0;
    for (auto *button : std::as_const(m_secondaryWidgets))
    {
        // Visibility stays owned by refresh(); re-laying out must not reveal a
        // button the current state hides (for example Disconnect).
        if (button->isHidden())
            continue;
        m_secondary->addWidget(button, row, column);
        if (++column == columns)
        {
            column = 0;
            ++row;
        }
    }
    // The grid is rebuilt on every pass; activate it so the container reports
    // the height of the rows that were just laid out. A stale hint leaves the
    // actions without geometry, which under-reports the panel height and makes
    // the panel jump once the layout runs later in the event loop.
    m_secondary->activate();
}

void Remote::ConnectionPanel::copyAddress()
{
    const QString endpoint = endpointText();
    if (!endpoint.isEmpty())
        copyToClipboard(endpoint);
}

void Remote::ConnectionPanel::copyDiagnostics()
{
    const QString endpoint = endpointText();
    QStringList lines;
    lines.append(tr("Connection: %1").arg(m_bar->displayName()));
    lines.append(tr("Server address: %1").arg(endpoint.isEmpty() ? tr("Not available") : endpoint));
    lines.append(tr("Connection status: %1").arg(connectionStatusText()));
    lines.append(tr("Data status: %1").arg(dataStatusText()));
    lines.append(tr("Transport: %1").arg(m_transport->text()));
    lines.append(tr("qBittorrent version: %1").arg(m_applicationVersion->text()));
    lines.append(tr("WebAPI version: %1").arg(m_apiVersion->text()));
    lines.append(tr("Remote incoming connectivity: %1").arg(incomingStatusText()));
    lines.append(tr("Refresh interval: %1").arg(m_interval->text()));
    lines.append(tr("Last synchronized: %1").arg(lastSyncText()));
    const QString error = technicalErrorText();
    if (!error.isEmpty())
        lines.append(tr("Problem: %1").arg(error));
    if (m_connection->runtimeState().unconfirmedOperations > 0)
        lines.append(tr("Operation result unconfirmed — check it after the connection recovers."));
    copyToClipboard(Remote::redactSensitiveInfo(lines.join(u'\n')));
}

// Windows clipboard viewers (ctfmon.exe, TextInputHost.exe, third-party
// helpers) briefly hold the clipboard open, so a single OLE write fails with
// CLIPBRD_E_CANT_OPEN and Qt does not retry. Verify the write and retry the
// same already-filtered payload briefly; never substitute unfiltered text.
void Remote::ConnectionPanel::copyToClipboard(const QString &payload, const int attempt)
{
    // Even an already-copied value supersedes callbacks from earlier actions.
    const quint64 generation = attempt == 0 ? ++m_copyGeneration : m_copyGeneration;
    if (payload.isEmpty())
        return;
    const auto feedback = [this](const QString &text)
    {
        m_copyFeedback->setText(text);
        m_copyFeedback->setAccessibleName(text);
        m_copyFeedback->show();
        if (isVisible())
            reposition();
    };
    if (attempt == 0)
        feedback(tr("Copying to clipboard…"));
    auto *clipboard = QApplication::clipboard();
    bool confirmed = clipboard->text() == payload;
    if (generation != m_copyGeneration)
        return;
    if (!confirmed)
    {
        clipboard->setText(payload);
        confirmed = clipboard->text() == payload;
    }
    if (generation != m_copyGeneration)
        return;
    if (confirmed)
    {
        feedback(tr("Copied to clipboard."));
        return;
    }
    if (attempt >= clipboardWriteAttempts)
    {
        feedback(tr("Copy failed — clipboard was not updated. Try again."));
        return;
    }
    QTimer::singleShot(clipboardWriteRetryMs, this, [this, payload, attempt, generation]
    {
        if (generation == m_copyGeneration)
            copyToClipboard(payload, attempt + 1);
    });
}

bool Remote::ConnectionPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (!isVisible())
        return QFrame::eventFilter(watched, event);
    auto *widget = qobject_cast<QWidget *>(watched);
    const bool sameWindow = !widget || (widget->window() == window());
    if (sameWindow && (event->type() == QEvent::KeyPress))
    {
        auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Escape) && (key->modifiers() == Qt::NoModifier))
        {
            dismiss();
            key->accept();
            return true;
        }
    }
    if (sameWindow && ((event->type() == QEvent::MouseButtonPress)
        || (event->type() == QEvent::NonClientAreaMouseButtonPress)))
    {
        // A press delivered to the panel itself or one of its children is a
        // click inside the panel, whatever the recorded position says after a
        // relayout. Only presses that the panel does not own count as clicks on
        // the window behind it.
        if (widget && (widget == this || isAncestorOf(widget)))
            return QFrame::eventFilter(watched, event);
        QPoint global;
        if (auto *mouse = dynamic_cast<QMouseEvent *>(event))
            global = mouse->globalPosition().toPoint();
        else if (widget)
            global = widget->mapToGlobal(QPoint());
        if (rect().contains(mapFromGlobal(global)))
            return QFrame::eventFilter(watched, event);
        if (m_anchorWidget && (widget == m_anchorWidget || m_anchorWidget->isAncestorOf(widget)))
            return QFrame::eventFilter(watched, event);
        dismiss();
    }
    if ((event->type() == QEvent::Resize) && (watched == window()) && isVisible())
        QTimer::singleShot(0, this, [this] { if (isVisible()) reposition(); });
    return QFrame::eventFilter(watched, event);
}

void Remote::ConnectionPanel::hideEvent(QHideEvent *event)
{
    QFrame::hideEvent(event);
    if (qApp)
        qApp->removeEventFilter(this);
    m_anchorWidget = nullptr;
}
