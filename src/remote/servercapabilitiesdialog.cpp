// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "servercapabilitiesdialog.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "apicompatibilitycatalog.h"
#include "connection.h"
#include "sensitiveinfo.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    enum ItemRole
    {
        OperationRole = Qt::UserRole,
        FeatureRole,
        CategoryRole,
        DescriptionRole,
        LegacyFeatureRole
    };
}

Remote::ServerCapabilitiesDialog::ServerCapabilitiesDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_server {new QLabel(this)}
    , m_summary {new QLabel(this)}
    , m_filter {new QLineEdit(this)}
    , m_table {new QTreeWidget(this)}
    , m_details {new QTextBrowser(this)}
{
    setObjectName(u"serverCapabilitiesDialog"_s);
    setWindowTitle(tr("Server capabilities"));
    auto *layout = new QVBoxLayout(this);
    m_server->setObjectName(u"serverCapabilitiesServer"_s);
    m_server->setTextFormat(Qt::PlainText);
    m_server->setWordWrap(true);
    m_server->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    layout->addWidget(m_server);
    auto *note = new QLabel(tr("Version support only, not live verification. Available means this client's protocol rules permit the operation. Legacy API support is experimental and has not been fully validated. Permissions, settings and plugins may impose further limits."), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *filterLabel = new QLabel(tr("&Find a feature:"), this);
    filterLabel->setBuddy(m_filter);
    layout->addWidget(filterLabel);
    m_filter->setObjectName(u"serverCapabilitiesFilter"_s);
    m_filter->setPlaceholderText(tr("Search features, requirements and descriptions"));
    m_filter->setClearButtonEnabled(true);
    layout->addWidget(m_filter);
    m_summary->setObjectName(u"serverCapabilitiesSummary"_s);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);
    m_table->setObjectName(u"serverCapabilitiesTable"_s);
    m_table->setColumnCount(3);
    m_table->setHeaderLabels({tr("Feature"), tr("Availability"), tr("Required server version")});
    m_table->setRootIsDecorated(false);
    m_table->setUniformRowHeights(true);
    m_table->setAllColumnsShowFocus(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setIconSize({16, 16});
    m_table->setAccessibleName(tr("Server capability list"));
    m_table->header()->setStretchLastSection(false);
    m_table->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(m_table, 1);
    auto *detailsLabel = new QLabel(tr("Usage and limits"), this);
    detailsLabel->setBuddy(m_details);
    layout->addWidget(detailsLabel);
    m_details->setObjectName(u"serverCapabilitiesDetails"_s);
    m_details->setAccessibleName(tr("Usage and limits"));
    m_details->setOpenLinks(false);
    m_details->setMinimumHeight(fontMetrics().lineSpacing() * 5);
    m_details->setMaximumHeight(fontMetrics().lineSpacing() * 7);
    layout->addWidget(m_details);
    auto *requirementsNote = new QLabel(tr("Requirements follow this client's compatibility rules; some are conservative. Select a feature for usage and limits."), this);
    requirementsNote->setWordWrap(true);
    layout->addWidget(requirementsNote);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    const auto entries = serverCapabilityCatalog();
    for (const auto &entry : entries)
    {
        auto *item = new QTreeWidgetItem(m_table, {entry.name, {}, entry.requirement});
        if (entry.operation)
            item->setData(0, OperationRole, static_cast<int>(*entry.operation));
        if (entry.feature)
            item->setData(0, FeatureRole, static_cast<int>(*entry.feature));
        if (entry.legacyFeature)
            item->setData(0, LegacyFeatureRole, static_cast<int>(*entry.legacyFeature));
        item->setData(0, CategoryRole, entry.category);
        item->setData(0, DescriptionRole, entry.description);
        item->setToolTip(0, entry.category + u"\n"_s + entry.description);
        item->setToolTip(2, entry.requirement);
        setThemedIcon(item, entry.icon);
    }

    connect(m_filter, &QLineEdit::textChanged, this, &ServerCapabilitiesDialog::filterFeatures);
    connect(m_table, &QTreeWidget::currentItemChanged, this, &ServerCapabilitiesDialog::updateDetails);
    connect(connection, &Connection::stateChanged, this, &ServerCapabilitiesDialog::updateAvailability);
    connect(connection, &Connection::sessionReset, this, &ServerCapabilitiesDialog::updateAvailability);
    connect(UIThemeManager::instance(), &UIThemeManager::themeChanged, this, &ServerCapabilitiesDialog::updateAvailability);
    connect(UIThemeManager::instance(), &UIThemeManager::colorModeChanged, this, &ServerCapabilitiesDialog::updateAvailability);
    updateAvailability();
    setMinimumSize(640, 480);
    resize(960, 700);
    m_filter->setFocus();
}

void Remote::ServerCapabilitiesDialog::updateAvailability()
{
    setWindowIcon(themedIcon(u"network-server"_s));
    const auto &currentProfile = m_connection->profile();
    const auto *profile = ((m_connection->state() == Connection::State::Connected) && currentProfile)
        ? &*currentProfile : nullptr;
    const QString endpoint = m_connection->serverUrl().toDisplayString();
    const QString name = m_connection->serverDisplayName();
    const QString identity = (name == endpoint) ? endpoint : u"%1 (%2)"_s.arg(name, endpoint);
    if (profile)
    {
        const QString format = (profile->family() == APIFamily::Legacy) ? tr("%1 — qBittorrent %2 / legacy API %3")
            : tr("%1 — qBittorrent %2 / WebAPI %3");
        m_server->setText(format.arg(identity, redactSensitiveInfo(m_connection->applicationVersion()),
            redactSensitiveInfo(m_connection->apiVersion())));
    }
    else
        m_server->setText(tr("Connect to a server to check availability."));
    for (int index = 0; index < m_table->topLevelItemCount(); ++index)
    {
        auto *item = m_table->topLevelItem(index);
        const QVariant operation = item->data(0, OperationRole);
        const QVariant feature = item->data(0, FeatureRole);
        const QVariant legacyFeature = item->data(0, LegacyFeatureRole);
        const bool boundary = !operation.isValid();
        const bool available = !boundary && profile
            && profile->endpoint(static_cast<Operation>(operation.toInt()))
            && (!feature.isValid() || profile->supports(static_cast<Feature>(feature.toInt())))
            && (!legacyFeature.isValid() || (profile->family() != APIFamily::Legacy)
                || profile->supportsLegacy(static_cast<LegacyFeature>(legacyFeature.toInt())));
        item->setText(1, boundary ? tr("Client limitation") : !profile ? tr("Not connected")
            : available ? tr("Available") : tr("Unavailable"));
        setThemedIcon(item, boundary ? u"help-about"_s : !profile ? u"disconnected"_s
            : available ? u"task-complete"_s : u"task-reject"_s, 1);
    }
    filterFeatures();
}

void Remote::ServerCapabilitiesDialog::filterFeatures()
{
    const QString query = m_filter->text().trimmed();
    int visible = 0;
    int available = 0;
    int unavailable = 0;
    int boundaries = 0;
    QTreeWidgetItem *first = nullptr;
    const bool connected = (m_connection->state() == Connection::State::Connected) && m_connection->profile();
    for (int index = 0; index < m_table->topLevelItemCount(); ++index)
    {
        auto *item = m_table->topLevelItem(index);
        const QString searchable = item->text(0) + u'\n' + item->text(1) + u'\n' + item->text(2)
            + u'\n' + item->data(0, CategoryRole).toString() + u'\n' + item->data(0, DescriptionRole).toString();
        const bool matches = searchable.contains(query, Qt::CaseInsensitive);
        item->setHidden(!matches);
        if (!matches)
            continue;
        ++visible;
        if (!first)
            first = item;
        if (!item->data(0, OperationRole).isValid())
            ++boundaries;
        else if (connected)
            (item->text(1) == tr("Available")) ? ++available : ++unavailable;
    }
    m_summary->setText(connected
        ? tr("%1 of %2 shown · %3 available · %4 unavailable · %5 client limitations").arg(visible)
            .arg(m_table->topLevelItemCount()).arg(available).arg(unavailable).arg(boundaries)
        : tr("%1 of %2 shown · connect to check version support · %3 client limitations").arg(visible)
            .arg(m_table->topLevelItemCount()).arg(boundaries));
    if (!m_table->currentItem() || m_table->currentItem()->isHidden())
        m_table->setCurrentItem(first);
    updateDetails();
}

void Remote::ServerCapabilitiesDialog::updateDetails()
{
    const auto *item = m_table->currentItem();
    if (!item || item->isHidden())
    {
        m_details->setPlainText(tr("No matching features. Clear or change the search to see more capabilities."));
        return;
    }
    m_details->setPlainText(tr("%1 — %2\n%3 · %4\n\n%5").arg(item->data(0, CategoryRole).toString(),
        item->text(0), item->text(1), item->text(2), item->data(0, DescriptionRole).toString()));
}
