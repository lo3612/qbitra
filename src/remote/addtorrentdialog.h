// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>
#include <optional>

#include <QDialog>
#include <QJsonObject>
#include <QList>
#include <QStringList>
#include <QTimer>

#include "addtorrentresult.h"
#include "preaddrenamejob.h"

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QShowEvent;

namespace Ui
{
    class RemoteAddTorrentDialog;
}

namespace Remote
{
    class Connection;
    class TagSelector;
    struct TorrentMetadata;

    // Uses the upstream AddNewTorrentDialog layout with remote paths and WebAPI metadata.
    class AddTorrentDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(AddTorrentDialog)

    public:
        enum class Mode
        {
            URLs,
            Files
        };

        explicit AddTorrentDialog(Connection *connection, QStringList localFiles = {}, QWidget *parent = nullptr);
        explicit AddTorrentDialog(Connection *connection, Mode mode, QWidget *parent = nullptr);
        ~AddTorrentDialog() override;
        void addLocalFiles(const QStringList &paths);
        void setURLs(const QStringList &urls);
        void setSearchSource(const QString &url, const QString &plugin);

    signals:
        void locateRequested(const QStringList &ids);

    public:
        void accept() override;
        void reject() override;

    protected:
        void closeEvent(QCloseEvent *event) override;
        void showEvent(QShowEvent *event) override;

    private:
        AddTorrentDialog(Connection *connection, Mode mode, QStringList localFiles, QWidget *parent);
        void updateControls();
        void updateDialogSize(const QPoint &center);
        void updateLocalFileList();
        void showMessage(const QString &message);
        void showResult();
        void connectionInterrupted();
        struct Location
        {
            QString path;
            bool fromCategory = false;
        };

        void loadServerDefaults();
        void updateServerDefaults();
        QString selectedCategory() const;
        bool automaticManagement(bool includeDownloadOverride = true) const;
        bool overridesDownloadPath() const;
        bool usesCategoryPaths(bool automatic) const;
        Location saveLocation() const;
        std::optional<Location> downloadLocation(bool includeOverride = true) const;
        void updateLocationPreview();
        void scheduleFreeSpaceQuery(QString path);
        void showFreeSpace(qint64 bytes);
        QString metadataSource() const;
        void previewMetadata();
        void requestMetadata();
        void setMetadataStatus(const QString &message);
        void stopMetadataPreview(const QString &message = {});
        void metadataInputChanged();
        void showMetadata(const TorrentMetadata &metadata);
        void saveMetadata();
        void filterMetadataFiles();
        void renameMetadataItem();
        void resetMetadataNames();
        QString metadataItemPath(const QTreeWidgetItem *item) const;

        std::unique_ptr<Ui::RemoteAddTorrentDialog> m_ui;
        Connection *m_connection;
        Mode m_mode = Mode::URLs;
        QStringList m_localFiles;
        QSize m_urlEntrySize {501, 220};
        QSize m_preferredDialogSize;
        bool m_placed = false;
        QLineEdit *m_savePath = nullptr;
        QLineEdit *m_savePathPreview = nullptr;
        QGroupBox *m_downloadPathGroup = nullptr;
        QComboBox *m_downloadPathMode = nullptr;
        QLineEdit *m_downloadPath = nullptr;
        QLineEdit *m_downloadPathPreview = nullptr;
        QPushButton *m_browseDownloadPath = nullptr;
        QLabel *m_freeSpace = nullptr;
        QTimer m_freeSpaceTimer;
        QJsonObject m_serverDefaults;
        QString m_freeSpacePath;
        quint64 m_serverDefaultsRequestID = 0;
        quint64 m_freeSpaceRequestID = 0;
        QComboBox *m_addState = nullptr;
        bool m_useFileSelection = false;
        QGroupBox *m_options = nullptr;
        QComboBox *m_category = nullptr;
        TagSelector *m_tags = nullptr;
        QComboBox *m_automaticManagement = nullptr;
        QLineEdit *m_rename = nullptr;
        QComboBox *m_contentLayout = nullptr;
        QComboBox *m_stopCondition = nullptr;
        QCheckBox *m_sequential = nullptr;
        QCheckBox *m_firstLast = nullptr;
        QCheckBox *m_seedMode = nullptr;
        QCheckBox *m_queueTop = nullptr;
        QString m_cachedSource;
        QString m_downloader;
        bool m_searchSource = false;
        QPushButton *m_locate = nullptr;
        QListWidget *m_fileList = nullptr;
        QLabel *m_fileCount = nullptr;
        QPushButton *m_addFiles = nullptr;
        QPushButton *m_removeFiles = nullptr;
        QLabel *m_resultLabel = nullptr;
        QPushButton *m_browsePath = nullptr;
        QPushButton *m_previewMetadata = nullptr;
        QPushButton *m_stopMetadata = nullptr;
        QPushButton *m_saveMetadata = nullptr;
        QLabel *m_metadataStatus = nullptr;
        QLineEdit *m_metadataDetails = nullptr;
        QTreeWidget *m_metadataFiles = nullptr;
        QList<QTreeWidgetItem *> m_metadataFileItems;
        TorrentMetadata m_preview;
        QList<ContentRename> m_contentRenames;
        QPushButton *m_renameContent = nullptr;
        QPushButton *m_resetContentNames = nullptr;
        QLabel *m_renameNotice = nullptr;
        PreAddRenameJob *m_renameJob = nullptr;
        QString m_completionNote;
        QTimer m_metadataTimer;
        QTimer m_autoPreviewTimer;
        QString m_metadataSource;
        QString m_metadataHash;
        QString m_metadataDestination;
        quint64 m_metadataRequestID = 0;
        quint64 m_metadataSaveRequestID = 0;
        bool m_metadataBusy = false;
        bool m_metadataIssuing = false;
        std::optional<AddTorrentResult> m_result;
        QStringList m_observedIDs;
        quint64 m_requestID = 0;
        bool m_inFlight = false;
        bool m_interruptedRequest = false;
        bool m_issuing = false;
        bool m_finished = false;
        bool m_sameSession = true;
    };
} // namespace Remote
