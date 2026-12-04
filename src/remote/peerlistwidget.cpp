// SPDX-FileCopyrightText: Copyright (C) 2023-2025 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez <chris@qbittorrent.org>
// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream authorship retained from src/gui/properties/peerlistwidget.cpp:
// Copyright (C) 2023-2025  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
// Changes copyright (C) 2026 lo3612 (Qbitra remote client rewrite)
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// Mirrors the native peer list's view setup, menus and scroll interaction.

#include "peerlistwidget.h"

#include <algorithm>

#include <QApplication>
#include <QAction>
#include <QClipboard>
#include <QCollator>
#include <QHeaderView>
#include <QHostAddress>
#include <QMenu>
#include <QSettings>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <QWheelEvent>

#include "peerlistmodel.h"
#include "connection.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    class PeerSortModel final : public QSortFilterProxyModel
    {
    public:
        explicit PeerSortModel(QObject *parent)
            : QSortFilterProxyModel(parent)
        {
            setSortRole(Remote::PeerListModel::SortRole);
            m_collator.setNumericMode(true);
            m_collator.setCaseSensitivity(Qt::CaseInsensitive);
        }

    protected:
        bool lessThan(const QModelIndex &left, const QModelIndex &right) const override
        {
            if ((left.column() == Remote::PeerListModel::IP) || (left.column() == Remote::PeerListModel::CLIENT))
            {
                const QString a = left.data(sortRole()).toString();
                const QString b = right.data(sortRole()).toString();
                if (left.column() == Remote::PeerListModel::IP)
                {
                    const QHostAddress ipA(a);
                    const QHostAddress ipB(b);
                    if (!ipA.isNull() && !ipB.isNull())
                    {
                        if (ipA.protocol() != ipB.protocol()) return ipA.protocol() < ipB.protocol();
                        if (ipA.protocol() == QAbstractSocket::IPv4Protocol) return ipA.toIPv4Address() < ipB.toIPv4Address();
                        const Q_IPV6ADDR v6A = ipA.toIPv6Address();
                        const Q_IPV6ADDR v6B = ipB.toIPv6Address();
                        return std::lexicographical_compare(std::begin(v6A.c), std::end(v6A.c), std::begin(v6B.c), std::end(v6B.c));
                    }
                }
                return m_collator.compare(a, b) < 0;
            }
            return QSortFilterProxyModel::lessThan(left, right);
        }

    private:
        QCollator m_collator;
    };
}

Remote::PeerListWidget::PeerListWidget(QWidget *parent)
    : QTreeView(parent)
    , m_peerModel {new PeerListModel(this)}
    , m_addPeers {new QAction(tr("Add peers..."), this)}
    , m_banPeers {new QAction(tr("Ban peer permanently"), this)}
{
    setObjectName(u"remotePeerList"_s);
    setThemedIcon(m_addPeers, u"peers-add"_s);
    setThemedIcon(m_banPeers, u"peers-remove"_s);
    setUniformRowHeights(true);
    setRootIsDecorated(false);
    setItemsExpandable(false);
    setAllColumnsShowFocus(true);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    header()->setFirstSectionMovable(true);
    header()->setSectionsMovable(true);
    header()->setStretchLastSection(false);
    header()->setTextElideMode(Qt::ElideRight);
    auto *proxy = new PeerSortModel(this);
    proxy->setSourceModel(m_peerModel);
    setModel(proxy);
    hideColumn(PeerListModel::IP_HIDDEN);
    hideColumn(PeerListModel::PEERID_CLIENT);
    hideColumn(PeerListModel::COUNTRY);
    setSortingEnabled(true);
    sortByColumn(PeerListModel::COUNTRY, Qt::AscendingOrder);
    setColumnWidth(PeerListModel::IP, 160);
    setColumnWidth(PeerListModel::COUNTRY, 160);
    setContextMenuPolicy(Qt::CustomContextMenu);
    m_addPeers->setObjectName(u"actionAddPeers"_s);
    m_banPeers->setObjectName(u"actionBanPeers"_s);
    const QString unavailable = tr("WebAPI connection unavailable.");
    setAddPeersEnabled(false, unavailable);
    setBanPeersEnabled(false, unavailable);
    connect(m_addPeers, &QAction::triggered, this, &PeerListWidget::addPeersRequested);
    connect(m_banPeers, &QAction::triggered, this, &PeerListWidget::banPeersRequested);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &point)
    {
        QMenu menu(this);
        menu.setToolTipsVisible(true);
        menu.addAction(m_addPeers);
        auto *copy = menu.addAction(tr("Copy IP:port"), this, &PeerListWidget::copySelectedPeers);
        setThemedIcon(copy, u"edit-copy"_s);
        bool canCopy = false;
        for (const QModelIndex &index : selectionModel()->selectedRows())
            canCopy |= !index.data(PeerListModel::EndpointRole).toString().isEmpty();
        copy->setEnabled(canCopy);
        menu.addSeparator();
        menu.addAction(m_banPeers);
        menu.exec(viewport()->mapToGlobal(point));
    });
    header()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header(), &QWidget::customContextMenuRequested, this, &PeerListWidget::displayColumnHeaderMenu);
    auto *copy = new QShortcut(QKeySequence::Copy, this);
    copy->setContext(Qt::WidgetShortcut);
    connect(copy, &QShortcut::activated, this, &PeerListWidget::copySelectedPeers);
}

Remote::PeerListModel *Remote::PeerListWidget::peerModel() const
{
    return m_peerModel;
}

void Remote::PeerListWidget::setAddPeersEnabled(const bool enabled, const QString &note)
{
    m_addPeers->setEnabled(enabled);
    m_addPeers->setToolTip(note);
}

void Remote::PeerListWidget::setBanPeersEnabled(const bool enabled, const QString &note)
{
    m_banPeers->setEnabled(enabled);
    m_banPeers->setToolTip(note);
}

QStringList Remote::PeerListWidget::selectedPeerEndpoints() const
{
    QStringList peers;
    for (const QModelIndex &index : selectionModel()->selectedRows())
    {
        const auto endpoint = Connection::normalizedPeerEndpoint(index.data(PeerListModel::EndpointRole).toString());
        if (!endpoint)
            return {};
        if (!peers.contains(*endpoint))
            peers.append(*endpoint);
    }
    return peers;
}

void Remote::PeerListWidget::updateCountryVisibility()
{
    setColumnHidden(PeerListModel::COUNTRY, !m_peerModel->showFlags() || !m_countryVisible);
    // Expand legacy icon-only widths when country names become available.
    if (!isColumnHidden(PeerListModel::COUNTRY)
        && columnWidth(PeerListModel::COUNTRY) <= style()->pixelMetric(QStyle::PM_SmallIconSize) + 24)
        resizeColumnToContents(PeerListModel::COUNTRY);
    int visibleCount = 0;
    for (int column = 0; column < PeerListModel::IP_HIDDEN; ++column) visibleCount += !isColumnHidden(column);
    if (visibleCount == 0) showColumn(PeerListModel::IP);
}

void Remote::PeerListWidget::copySelectedPeers() const
{
    QStringList peers;
    for (const QModelIndex &index : selectionModel()->selectedRows())
    {
        const QString endpoint = index.data(PeerListModel::EndpointRole).toString();
        if (!endpoint.isEmpty()) peers.append(endpoint);
    }
    if (!peers.isEmpty()) QApplication::clipboard()->setText(peers.join(u'\n'));
}

void Remote::PeerListWidget::displayColumnHeaderMenu()
{
    QMenu menu(this);
    menu.setTitle(tr("Column visibility"));
    for (int column = 0; column < PeerListModel::IP_HIDDEN; ++column)
    {
        if ((column == PeerListModel::COUNTRY) && !m_peerModel->showFlags()) continue;
        auto *action = menu.addAction(model()->headerData(column, Qt::Horizontal).toString());
        action->setCheckable(true);
        action->setChecked(!isColumnHidden(column));
        connect(action, &QAction::triggered, this, [this, column](const bool visible)
        {
            int visibleCount = 0;
            for (int i = 0; i < PeerListModel::IP_HIDDEN; ++i) visibleCount += !isColumnHidden(i);
            if (!visible && (visibleCount <= 1)) return;
            if (column == PeerListModel::COUNTRY) m_countryVisible = visible;
            setColumnHidden(column, !visible);
            if (visible && (columnWidth(column) <= 5)) resizeColumnToContents(column);
        });
    }
    menu.addSeparator();
    menu.addAction(tr("Resize columns"), this, [this]
    {
        for (int column = 0; column < PeerListModel::IP_HIDDEN; ++column)
        {
            if (!isColumnHidden(column)) resizeColumnToContents(column);
        }
    });
    menu.exec(QCursor::pos());
}

void Remote::PeerListWidget::saveSettings(QSettings &settings) const
{
    settings.setValue(u"GUI/PeerListHeader"_s, header()->saveState());
    settings.setValue(u"GUI/PeerCountryVisible"_s, m_countryVisible);
}

void Remote::PeerListWidget::restoreSettings(const QSettings &settings)
{
    header()->restoreState(settings.value(u"GUI/PeerListHeader"_s).toByteArray());
    m_countryVisible = settings.value(u"GUI/PeerCountryVisible"_s, true).toBool();
    hideColumn(PeerListModel::IP_HIDDEN);
    updateCountryVisibility();
}

void Remote::PeerListWidget::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ShiftModifier)
    {
        event->accept();
        QWheelEvent horizontal {event->position(), event->globalPosition(), event->pixelDelta(), event->angleDelta().transposed(),
            event->buttons(), event->modifiers(), event->phase(), event->inverted(), event->source()};
        QTreeView::wheelEvent(&horizontal);
        return;
    }
    QTreeView::wheelEvent(event);
}
