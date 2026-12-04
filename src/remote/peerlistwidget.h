// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QTreeView>
#include <QStringList>

class QSettings;
class QAction;

namespace Remote
{
    class PeerListModel;

    class PeerListWidget final : public QTreeView
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(PeerListWidget)

    public:
        explicit PeerListWidget(QWidget *parent = nullptr);
        PeerListModel *peerModel() const;
        void updateCountryVisibility();
        void setAddPeersEnabled(bool enabled, const QString &note);
        void setBanPeersEnabled(bool enabled, const QString &note);
        QStringList selectedPeerEndpoints() const;
        void saveSettings(QSettings &settings) const;
        void restoreSettings(const QSettings &settings);

    signals:
        void addPeersRequested();
        void banPeersRequested();

    protected:
        void wheelEvent(QWheelEvent *event) override;

    private:
        void copySelectedPeers() const;
        void displayColumnHeaderMenu();
        PeerListModel *m_peerModel;
        QAction *m_addPeers;
        QAction *m_banPeers;
        bool m_countryVisible = true;
    };
}
