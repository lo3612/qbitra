// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connectionpanel.h"

#include <algorithm>

#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QFontMetrics>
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
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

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
    , m_details {new QToolButton(this)}
    , m_detailsBody {new QWidget(this)}
    , m_transport {panelValue(m_detailsBody)}
    , m_applicationVersion {panelValue(m_detailsBody)}
    , m_apiVersion {panelValue(m_detailsBody)}
    , m_incoming {panelValue(m_detailsBody)}
    , m_interval {panelValue(m_detailsBody)}
    , m_detailsLastSync {panelValue(m_detailsBody)}
    , m_problemTitle {panelTitle(m_detailsBody, tr("Problem:"))}
    , m_problem {panelValue(m_detailsBody)}
    , m_retryRead {new QPushButton(tr("Retry reading"), this)}
    , m_primary {new QPushButton(this)}
    , m_dismissUnconfirmed {new QPushButton(tr("Dismiss"), this)}
    , m_manage {new QPushButton(tr("Manage connections..."), this)}
    , m_copyAddress {new QPushButton(tr("Copy address"), this)}
    , m_copyDiagnostics {new QPushButton(tr("Copy diagnostic info"), this)}
    , m_disconnect {new QPushButton(tr("Disconnect"), this)}
    , m_close {new QPushButton(tr("Close"), this)}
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

    QFont nameFont = m_name->font();
    nameFont.setBold(true);
    m_name->setFont(nameFont);
    m_endpoint->setObjectName(u"connectionPanelEndpoint"_s);
    layout->addWidget(m_name);
    layout->addWidget(m_endpoint);

    auto *facts = new QGridLayout;
    facts->setContentsMargins(0, 0, 0, 0);
    facts->setHorizontalSpacing(10);
    facts->setVerticalSpacing(4);
    int row = 0;
    const auto addFact = [facts, &row](const QString &title, QWidget *value)
    {
        facts->addWidget(panelTitle(value->parentWidget(), title), row, 0, Qt::AlignTop);
        facts->addWidget(value, row, 1);
        ++row;
    };
    addFact(tr("Connection status:"), m_status);
    addFact(tr("Data status:"), m_dataStatus);
    addFact(tr("Last synchronized:"), m_lastSync);
    layout->addLayout(facts);
    m_error->setObjectName(u"connectionPanelError"_s);
    layout->addWidget(m_error);
    layout->addWidget(m_retryRead);
    m_retryRead->setAutoDefault(false);
    connect(m_retryRead, &QPushButton::clicked, this, &ConnectionPanel::retryReadRequested);
    m_advice->setWordWrap(true);
    layout->addWidget(m_advice);
    m_unconfirmed->setWordWrap(true);
    auto *unconfirmedRow = new QHBoxLayout;
    unconfirmedRow->setContentsMargins(0, 0, 0, 0);
    unconfirmedRow->addWidget(m_unconfirmed, 1);
    unconfirmedRow->addWidget(m_dismissUnconfirmed);
    layout->addLayout(unconfirmedRow);
    connect(m_dismissUnconfirmed, &QPushButton::clicked, m_connection, &Connection::dismissUnconfirmedOperations);
    layout->addWidget(m_primary);
    connect(m_primary, &QPushButton::clicked, this, &ConnectionPanel::primaryRequested);

    auto *secondary = new QHBoxLayout;
    secondary->setContentsMargins(0, 0, 0, 0);
    secondary->addWidget(m_manage);
    secondary->addWidget(m_copyAddress);
    secondary->addWidget(m_copyDiagnostics);
    secondary->addStretch(1);
    secondary->addWidget(m_disconnect);
    layout->addLayout(secondary);
    auto *settings = new QPushButton(tr("Connection bar settings..."), this);
    settings->setAutoDefault(false);
    layout->addWidget(settings, 0, Qt::AlignLeft);
    connect(settings, &QPushButton::clicked, this, [this]
    {
        dismiss();
        emit settingsRequested();
    });

    auto *separator = new QFrame(this);
    separator->setFrameShape(QFrame::HLine);
    separator->setFrameShadow(QFrame::Sunken);
    layout->addWidget(separator);

    m_details->setObjectName(u"connectionPanelDetails"_s);
    m_details->setCheckable(true);
    m_details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_details->setArrowType(Qt::RightArrow);
    m_details->setText(tr("Technical details"));
    m_details->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    layout->addWidget(m_details, 0, Qt::AlignLeft);

    auto *detailsLayout = new QGridLayout(m_detailsBody);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->setHorizontalSpacing(10);
    detailsLayout->setVerticalSpacing(4);
    int detailsRow = 0;
    const auto addDetail = [detailsLayout, &detailsRow](const QString &title, QWidget *value)
    {
        detailsLayout->addWidget(panelTitle(value->parentWidget(), title), detailsRow, 0, Qt::AlignTop);
        detailsLayout->addWidget(value, detailsRow, 1);
        ++detailsRow;
    };
    addDetail(tr("Transport:"), m_transport);
    addDetail(tr("qBittorrent version:"), m_applicationVersion);
    addDetail(tr("WebAPI version:"), m_apiVersion);
    addDetail(tr("Remote incoming connectivity:"), m_incoming);
    addDetail(tr("Refresh interval:"), m_interval);
    addDetail(tr("Last synchronized:"), m_detailsLastSync);
    detailsLayout->addWidget(m_problemTitle, detailsRow, 0, Qt::AlignTop);
    detailsLayout->addWidget(m_problem, detailsRow, 1);
    m_detailsBody->setVisible(false);
    layout->addWidget(m_detailsBody);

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
    QString status = m_bar->statusText();
    if (m_connection->attemptingConnection() && !m_connection->reconnectAttempts())
    {
        const auto kind = m_connection->runtimeState().attemptKind;
        if (kind == Connection::AttemptKind::Switch)
            status += tr(" · Switching server");
        else if (kind == Connection::AttemptKind::Retry)
            status += tr(" · Retrying");
    }
    if (m_connection->state() == Connection::State::Connected
        && m_connection->runtimeState().targetProfileId.isEmpty())
        status += tr(" · Next connection: choose a profile");
    m_status->setText(status);
    m_dataStatus->setText(dataStatusText());
    const QString synchronized = lastSyncText();
    m_lastSync->setText(synchronized);
    m_detailsLastSync->setText(synchronized);
    const QString error = technicalErrorText();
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
    m_problemTitle->setVisible(!error.isEmpty());
    m_problem->setVisible(!error.isEmpty());
    m_problem->setText(error);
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
    if (isVisible())
        reposition();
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
    return Remote::redactSensitiveInfo(errors.join(u'\n'));
}

void Remote::ConnectionPanel::showNear(const QRect &anchorGlobal, QWidget *anchorWidget)
{
    m_anchor = anchorGlobal;
    m_anchorWidget = anchorWidget;
    // A fresh opening always starts collapsed.
    m_details->setChecked(false);
    setDetailsExpanded(false);
    refresh();
    reposition();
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
    setFocus(Qt::PopupFocusReason);
}

void Remote::ConnectionPanel::dismiss()
{
    m_details->setChecked(false);
    setDetailsExpanded(false);
    m_anchorWidget = nullptr;
    hide();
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
        reposition();
        updateGeometry();
    }
}

void Remote::ConnectionPanel::reposition()
{
    auto *host = parentWidget();
    if (!host)
        return;
    const QRect hostRect = host->rect();
    const int margin = (std::max)(6, style()->pixelMetric(QStyle::PM_LayoutLeftMargin, nullptr, this));
    const int maximumWidth = (std::max)(1, hostRect.width() - margin * 2);
    const int maximumHeight = (std::max)(1, hostRect.height() - margin * 2);
    layout()->activate();
    const int width = (std::min)((std::max)(sizeHint().width(), fontMetrics().averageCharWidth() * 34),
        maximumWidth);
    resize(width, height());
    layout()->activate();
    const int preferredHeight = layout()->hasHeightForWidth()
        ? layout()->totalHeightForWidth(width) : layout()->sizeHint().height();
    const int finalHeight = (std::min)(preferredHeight, maximumHeight);
    resize(width, finalHeight);
    const QPoint anchor = host->mapFromGlobal(m_anchor.topLeft());
    const int gap = margin;
    int y = anchor.y() - finalHeight - gap;
    if (y < margin)
        y = anchor.y() + (std::max)(1, m_anchor.height()) + gap;
    const int x = std::clamp(anchor.x(), margin, (std::max)(margin, hostRect.width() - margin - width));
    y = std::clamp(y, margin, (std::max)(margin, hostRect.height() - margin - finalHeight));
    move(x, y);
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
    lines.append(tr("Connection status: %1").arg(m_bar->statusText()));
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
    if (payload.isEmpty())
        return;
    auto *clipboard = QApplication::clipboard();
    if (clipboard->text() == payload)
        return;
    clipboard->setText(payload);
    if (clipboard->text() == payload)
        return;
    if (attempt >= clipboardWriteAttempts)
        return;
    QTimer::singleShot(clipboardWriteRetryMs, this, [this, payload, attempt]
    {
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
