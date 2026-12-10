// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>
#include <utility>

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QWidget>

#include "apiprofile.h"

class QSettings;
class QStandardItemModel;
class QTreeView;
class PropTabBar;
class LineEdit;
class DownloadedPiecesBar;
class PieceAvailabilityBar;
class SpeedWidget;

namespace Ui
{
    class PropertiesWidget;
}

namespace Remote
{
    class Connection;
    class PeerListWidget;
    class SpeedHistory;

    // Remote controller for the unchanged official properties form and tab bar.
    class PropertiesWidget final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(PropertiesWidget)

    public:
        explicit PropertiesWidget(Connection *connection, QWidget *parent = nullptr);
        ~PropertiesWidget() override;
        PropTabBar *tabBar() const;
        bool focusContentFilter();
        void saveSettings(QSettings &settings) const;
        void restoreSettings(const QSettings &settings);

    public slots:
        void setTorrentID(const QString &id);
        void setExpanded(bool expanded);
        void refresh();
        void refreshFormattedValues();
        // Tracker writes (also used by the tests): they only collect input, the API call follows.
        void addTrackers();
        void editSelectedTracker();
        void removeSelectedTrackers();
        void reannounceTrackers(bool selectedOnly);
        void editWebSeeds(Remote::Operation operation);
        void addPeers();
        void banSelectedPeers();

    signals:
        void detailsUpdated();
        void errorOccurred(const QString &message);
        void messageReceived(const QString &message);

    protected:
        void showEvent(QShowEvent *event) override;

    private:
        void clear(bool selected);
        void clearPieces();
        void updateVisibility(bool expanded);
        void displayGeneral();
        void requestPieces();
        void updatePiecesBar();
        void updateAvailabilityBar(const QJsonArray &availability);
        void showPiecesAvailability(bool show);
        bool supportsPieceAvailability() const;
        void displayTrackers(const QJsonArray &trackers);
        void copyTrackerURLs() const;
        void copyWebSeedURLs() const;
        // Tracker writes: one request at a time, because the API edits a single tracker per call.
        void moveSelectedTrackerTiers(int delta);
        void sendNextTierEdit();
        void invalidateTrackerContext();
        void updateTrackerActions();
        QStringList selectedTrackerURLs() const;
        bool trackerContextAvailable() const;
        bool trackerWriteAllowed(Remote::Feature feature) const;
        bool peerWriteAllowed(Remote::Operation operation) const;
        void updatePeerActions();

        std::unique_ptr<Ui::PropertiesWidget> m_ui;
        Connection *m_connection;
        PropTabBar *m_tabBar;
        QTreeView *m_trackers;
        QStandardItemModel *m_trackerModel;
        PeerListWidget *m_peers;
        DownloadedPiecesBar *m_downloadedPieces;
        PieceAvailabilityBar *m_piecesAvailability;
        LineEdit *m_contentFilter;
        SpeedWidget *m_speed;
        SpeedHistory *m_speedHistory;
        int m_filterFormat = 1; // Official default: wildcards.
        QString m_torrentID;
        QJsonObject m_properties;
        QJsonArray m_pieceStates;
        QJsonArray m_piecesFiles;
        QList<int> m_pieceAvailability;
        quint64 m_pieceRequestID = 0;
        quint64 m_piecesFilesRequestID = 0;
        quint64 m_availabilityRequestID = 0;
        bool m_piecesFilesRequested = false;
        bool m_piecesFilesRequestObsolete = false;
        bool m_availabilityWanted = false;
        quint64 m_requestID = 0;
        quint64 m_trackerCommandID = 0;
        quint64 m_trackerContextGeneration = 0;
        quint64 m_trackerCommandGeneration = 0;
        bool m_trackerDialogOpen = false;
        quint64 m_peerCommandID = 0;
        quint64 m_peerContextGeneration = 0;
        quint64 m_peerCommandGeneration = 0;
        bool m_peerDialogOpen = false;
        // Pending tier moves as (tracker URL, target tier); sent serially after each confirmation.
        QList<std::pair<QString, int>> m_tierEdits;
        Operation m_resource = Operation::TorrentProperties;
        bool m_expanded = true;
        int m_lastTab = 0;
        QList<int> m_slideSizes;
        int m_handleWidth = -1;
    };
}
