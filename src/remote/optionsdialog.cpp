// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Reuses the upstream OptionsDialog form with independent remote bindings.
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "optionsdialog.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QSystemTrayIcon>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>
#include <QFont>
#include <QFontMetrics>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

#include "ui_optionsdialog.h"

#include "appearance.h"
#include "branding.h"
#include "connection.h"
#include "connectionbar.h"
#include "localization.h"
#include "sharingpreferences.h"
#include "sharingpreferenceswidget.h"
#include "serverpreferenceseditor.h"
#include "uitememanager.h"
#include "uithemedialog.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
#ifdef Q_OS_WIN
    bool registerFileAssociations()
    {
        const auto format = sizeof(void *) == 8 ? QSettings::Registry64Format : QSettings::Registry32Format;
        QSettings registry(u"HKEY_CURRENT_USER\\Software"_s, format);
        const QString executable = u'"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + u'"';
        const QString command = executable + uR"( "%1")"_s;
        const QString icon = executable + u",0"_s;
        registry.setValue(u"Classes/Qbitra.Torrent/Default"_s, u"Qbitra torrent file"_s);
        registry.setValue(u"Classes/Qbitra.Torrent/DefaultIcon/Default"_s, icon);
        registry.setValue(u"Classes/Qbitra.Torrent/shell/open/command/Default"_s, command);
        registry.setValue(u"Classes/Qbitra.Magnet/Default"_s, u"Qbitra magnet link"_s);
        registry.setValue(u"Classes/Qbitra.Magnet/URL Protocol"_s, QString());
        registry.setValue(u"Classes/Qbitra.Magnet/DefaultIcon/Default"_s, icon);
        registry.setValue(u"Classes/Qbitra.Magnet/shell/open/command/Default"_s, command);
        registry.setValue(u"Classes/.torrent/OpenWithProgids/Qbitra.Torrent"_s, QString());

        const QSettings magnet(u"HKEY_CLASSES_ROOT\\magnet"_s, format);
        if (!magnet.contains(u"URL Protocol"_s))
            registry.setValue(u"Classes/magnet/URL Protocol"_s, QString());

        const QString capabilities = u"Qbitra/Capabilities/"_s;
        registry.setValue(capabilities + u"ApplicationName"_s, u"Qbitra"_s);
        registry.setValue(capabilities + u"ApplicationDescription"_s, u"Qbitra remote client"_s);
        registry.setValue(capabilities + u"ApplicationIcon"_s, icon);
        registry.setValue(capabilities + u"FileAssociations/.torrent"_s, u"Qbitra.Torrent"_s);
        registry.setValue(capabilities + u"UrlAssociations/magnet"_s, u"Qbitra.Magnet"_s);
        registry.setValue(u"RegisteredApplications/Qbitra"_s, u"Software\\Qbitra\\Capabilities"_s);
        registry.sync();
        if (registry.status() != QSettings::NoError)
            return false;
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return true;
    }
#endif

    void configureLabel(QLabel *label)
    {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        label->setFocusPolicy(Qt::ClickFocus);
    }

    void hideWidgetTree(QWidget *widget)
    {
        widget->hide();
        widget->setEnabled(false);
        for (QWidget *child : widget->findChildren<QWidget *>())
        {
            child->hide();
            child->setEnabled(false);
        }
    }

    bool isConnectionField(const QString &key)
    {
        return (key == u"max_connec") || (key == u"max_connec_per_torrent")
            || (key == u"max_uploads") || (key == u"max_uploads_per_torrent");
    }

    bool isSharingField(const QString &key)
    {
        return (key == u"max_ratio_enabled") || (key == u"max_ratio")
            || (key == u"max_seeding_time_enabled") || (key == u"max_seeding_time")
            || (key == u"max_inactive_seeding_time_enabled") || (key == u"max_inactive_seeding_time")
            || (key == u"max_ratio_act") || (key == u"share_limits_mode");
    }

    const std::array<QString, 4> &speedFields()
    {
        static const std::array<QString, 4> fields {u"up_limit"_s, u"dl_limit"_s,
            u"alt_up_limit"_s, u"alt_dl_limit"_s};
        return fields;
    }

    bool isSpeedField(const QString &key)
    {
        const auto &fields = speedFields();
        return std::find(fields.begin(), fields.end(), key) != fields.end();
    }

    bool isQueueField(const QString &key)
    {
        return (key == u"queueing_enabled") || (key == u"max_active_downloads")
            || (key == u"max_active_uploads") || (key == u"max_active_torrents")
            || (key == u"dont_count_slow_torrents") || (key == u"slow_torrent_dl_rate_threshold")
            || (key == u"slow_torrent_ul_rate_threshold") || (key == u"slow_torrent_inactive_timer");
    }

    std::array<std::optional<int>, 4> speedLimitsFromJson(const QJsonObject &preferences)
    {
        std::array<std::optional<int>, 4> values {};
        const auto &fields = speedFields();
        for (size_t i = 0; i < fields.size(); ++i)
        {
            const QJsonValue value = preferences.value(fields.at(i));
            if (value.isDouble() && (value.toDouble() >= -1)
                && (value.toDouble() <= (std::numeric_limits<int>::max)())
                && (std::floor(value.toDouble()) == value.toDouble()))
            {
                values.at(i) = value.toInt();
            }
        }
        return values;
    }

    bool speedSectionAvailable(const std::array<std::optional<int>, 4> &values, const size_t section)
    {
        return values.at(section * 2).has_value() && values.at((section * 2) + 1).has_value();
    }

    QString rawPreferenceValue(const QJsonObject &preferences, const QString &key, const QString &unavailable)
    {
        const QJsonValue value = preferences.value(key);
        if (value.isUndefined())
            return unavailable;
        const QByteArray json = QJsonDocument(QJsonArray {value}).toJson(QJsonDocument::Compact);
        return QString::fromUtf8(json.mid(1, json.size() - 2));
    }

    struct OptionsPageSpec
    {
        const char *name;
        const char *icon;
        bool local;
    };

    const std::array<OptionsPageSpec, 10> &optionsPageSpecs()
    {
        static const std::array<OptionsPageSpec, 10> specs {{
            {"tabAppearancePage", "preferences-desktop", true},
            {"tabBehaviorPage", "configure", true},
            {"tabDownloadsPage", "download", false},
            {"tabAutomationPage", "folder-remote", false},
            {"tabConnectionPage", "network-connect", false},
            {"tabSpeedPage", "speedometer", false},
            {"tabBitTorrentPage", "preferences-bittorrent", false},
            {"tabRSSPage", "application-rss", false},
            {"tabWebUIPage", "preferences-webui", false},
            {"tabAdvancedPage", "preferences-advanced", false},
        }};
        return specs;
    }

    const OptionsPageSpec *optionsPageSpec(const QString &objectName)
    {
        for (const auto &spec : optionsPageSpecs())
        {
            if (objectName == QLatin1String(spec.name))
                return &spec;
        }
        return nullptr;
    }
}

Remote::OptionsDialog::OptionsDialog(Connection *connection, QWidget *parent, QSettings *settings)
    : QDialog(parent)
    , m_connection {connection}
    , m_settings {settings}
    , m_ui {std::make_unique<Ui::OptionsDialog>()}
{
    m_ui->setupUi(this);
    setObjectName(u"remoteOptionsDialog"_s);
    const auto updateTitle = [this]
    {
        const QString serverName = m_connection->serverDisplayName();
        const QString serverUrl = m_connection->serverUrl().toDisplayString();
        const QString serverIdentity = (serverName == serverUrl) ? serverUrl : u"%1 — %2"_s.arg(serverName, serverUrl);
        setWindowTitle(serverIdentity.isEmpty() ? tr("Options") : u"%1 — %2"_s.arg(tr("Options"), serverIdentity));
    };
    updateTitle();
    connect(connection, &Connection::profileDisplayNameChanged, this, updateTitle);
    setWindowIcon(applicationIcon());
    m_queue = m_ui->checkEnableQueueing;
    m_downloads = m_ui->spinMaxActiveDownloads;
    m_uploads = m_ui->spinMaxActiveUploads;
    m_torrents = m_ui->spinMaxActiveTorrents;
    m_slow = m_ui->checkIgnoreSlowTorrentsForQueueing;
    m_slowDownloads = m_ui->spinDownloadRateForSlowTorrents;
    m_slowUploads = m_ui->spinUploadRateForSlowTorrents;
    m_slowTimer = m_ui->spinSlowTorrentsInactivityTimer;
    m_connectionLimits = m_ui->nbConnecBox;
    m_maxConnectionsEnabled = m_ui->checkMaxConnections;
    m_maxConnections = m_ui->spinMaxConnec;
    m_maxConnectionsPerTorrentEnabled = m_ui->checkMaxConnectionsPerTorrent;
    m_maxConnectionsPerTorrent = m_ui->spinMaxConnecPerTorrent;
    m_maxUploadsEnabled = m_ui->checkMaxUploads;
    m_maxUploads = m_ui->spinMaxUploads;
    m_maxUploadsPerTorrentEnabled = m_ui->checkMaxUploadsPerTorrent;
    m_maxUploadsPerTorrent = m_ui->spinMaxUploadsPerTorrent;
    m_buttons = m_ui->buttonBox;
    // Keep the Designer-owned layouts intact. These aliases let the existing
    // read-only/editability paths control the upstream groups without moving
    // a live QLayout to another parent widget.
    m_speedSections = {m_ui->rateLimitBox, m_ui->altRateLimitBox};
    m_speedLimits = {m_ui->spinUploadLimit, m_ui->spinDownloadLimit,
        m_ui->spinUploadLimitAlt, m_ui->spinDownloadLimitAlt};

    // Upstream groups that do not apply to the remote client remain in the
    // Designer form for parity, but stay hidden and disabled.
    const QList<QWidget *> unsupportedControls {
        m_ui->boxTorrentContent, m_ui->powerManagementGroupBox, m_ui->checkFileLog,
        m_ui->checkBoxPerformanceWarning, m_ui->checkShowSplash,
        m_ui->checkProgramExitConfirm, m_ui->checkProgramAutoExitConfirm,
        m_ui->checkProgramUpdates, m_ui->checkShowSpeedInDock, m_ui->checkShowMenuBarIcon};
    for (QWidget *control : unsupportedControls)
        hideWidgetTree(control);

    for (int i = 0; i < m_ui->tabOption->count(); ++i)
    {
        QWidget *page = m_ui->tabOption->widget(i);
        auto *scroll = page->findChild<QScrollArea *>();
        if (scroll)
            scroll->setFocusPolicy(Qt::NoFocus);
        auto *pageLayout = qobject_cast<QVBoxLayout *>(scroll ? scroll->widget()->layout() : page->layout());
        if (!pageLayout)
            continue;
        auto *notice = new QLabel(noticeForPage(page->objectName()), page);
        configureLabel(notice);
        notice->setObjectName(u"settingsAvailabilityNotice_"_s + page->objectName());
        pageLayout->insertWidget(0, notice);
    }
    configureLocalSettings();

    configureNavigation();
    updateCategoryIcons();
    m_ui->hsplitter->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    m_ui->hsplitter->setStretchFactor(0, 0);
    m_ui->hsplitter->setStretchFactor(1, 1);
    connect(m_ui->tabSelection, &QListWidget::currentRowChanged, this, [this](const int row)
    {
        const QListWidgetItem *item = m_ui->tabSelection->item(row);
        if (!item)
            return;
        const QVariant pageIndex = item->data(Qt::UserRole);
        if (pageIndex.isValid())
            m_ui->tabOption->setCurrentIndex(pageIndex.toInt());
    });
    m_slowStatus = new QLabel(this);
    m_slowStatus->setObjectName(u"slowTorrentStatusLabel"_s);
    configureLabel(m_slowStatus);
    m_queueStatus = new QLabel(this);
    m_queueStatus->setObjectName(u"queuePreferencesStatusLabel"_s);
    configureLabel(m_queueStatus);
    m_connectionStatus = new QLabel(this);
    m_connectionStatus->setObjectName(u"connectionPreferencesStatusLabel"_s);
    configureLabel(m_connectionStatus);
    auto *connectionPageLayout = qobject_cast<QVBoxLayout *>(m_connectionLimits->parentWidget()->layout());
    if (connectionPageLayout)
        connectionPageLayout->insertWidget(connectionPageLayout->indexOf(m_connectionLimits) + 1, m_connectionStatus);
    auto *bitTorrentLayout = qobject_cast<QVBoxLayout *>(m_queue->parentWidget()->layout());
    bitTorrentLayout->insertWidget(bitTorrentLayout->indexOf(m_queue), m_queueStatus);
    bitTorrentLayout->insertWidget(bitTorrentLayout->indexOf(m_queue) + 1, m_slowStatus);
    m_queueStatus->hide();
    m_slowStatus->hide();
    m_queue->hide();
    m_connectionLimits->hide();
    m_connectionStatus->setText(tr("Reading connection settings from the remote server\u2026"));
    auto *speedPageLayout = qobject_cast<QVBoxLayout *>(m_speedSections.front()->parentWidget()->layout());
    for (size_t section = 0; section < m_speedSections.size(); ++section)
    {
        m_speedStatus.at(section) = new QLabel(this);
        m_speedStatus.at(section)->setObjectName(section == 0
            ? u"speedPreferencesStatusLabel"_s : u"alternativeSpeedPreferencesStatusLabel"_s);
        configureLabel(m_speedStatus.at(section));
        m_speedStatus.at(section)->setText(tr("Reading speed limits from the remote server\u2026"));
        speedPageLayout->insertWidget(speedPageLayout->indexOf(m_speedSections.at(section)) + 1, m_speedStatus.at(section));
        m_speedSections.at(section)->hide();
    }
    const int speedIconExtent = m_ui->spinUploadLimit->sizeHint().height();
    setThemedPixmap(m_ui->labelGlobalRate, u"slow_off"_s, QSize {speedIconExtent, speedIconExtent}, devicePixelRatioF());
    setThemedPixmap(m_ui->labelAltRate, u"slow"_s, QSize {speedIconExtent, speedIconExtent}, devicePixelRatioF());
    m_ui->spinUploadLimit->setAccessibleName(tr("Global upload limit (KiB/s)"));
    m_ui->spinDownloadLimit->setAccessibleName(tr("Global download limit (KiB/s)"));
    m_ui->spinUploadLimitAlt->setAccessibleName(tr("Alternative upload limit (KiB/s)"));
    m_ui->spinDownloadLimitAlt->setAccessibleName(tr("Alternative download limit (KiB/s)"));

    for (QSpinBox *spin : {m_maxConnections, m_maxConnectionsPerTorrent, m_maxUploads, m_maxUploadsPerTorrent})
    {
        spin->setRange(1, (std::numeric_limits<int>::max)());
        spin->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    }
    for (QCheckBox *check : {m_maxConnectionsEnabled, m_maxConnectionsPerTorrentEnabled,
        m_maxUploadsEnabled, m_maxUploadsPerTorrentEnabled})
    {
        connect(check, &QCheckBox::toggled, this, &OptionsDialog::updateControls);
    }
    for (QSpinBox *spin : {m_downloads, m_uploads, m_torrents, m_slowDownloads, m_slowUploads, m_slowTimer,
        m_maxConnections, m_maxConnectionsPerTorrent, m_maxUploads, m_maxUploadsPerTorrent,
        m_ui->spinUploadLimit, m_ui->spinDownloadLimit, m_ui->spinUploadLimitAlt, m_ui->spinDownloadLimitAlt})
    {
        connect(spin, &QSpinBox::valueChanged, this, &OptionsDialog::updateControls);
    }

    // Hide unsupported upstream sharing controls; the page below owns the
    // narrowly scoped editor and preserves exact values outside its input range.
    for (QWidget *control : m_ui->seedingLimitsBox->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
    {
        control->hide();
        control->setEnabled(false);
    }
    m_sharing = new SharingPreferencesWidget(m_ui->seedingLimitsBox);
    m_sharing->layout()->setContentsMargins(0, 0, 0, 0);
    connect(m_sharing, &SharingPreferencesWidget::editingChanged, this, &OptionsDialog::updateControls);
    if (auto *sharingLayout = qobject_cast<QGridLayout *>(m_ui->seedingLimitsBox->layout()))
    {
        const int columns = sharingLayout->columnCount();
        // Hidden upstream controls and spacers must not reserve empty rows.
        while (QLayoutItem *item = sharingLayout->takeAt(0))
            delete item;
        for (int row = 0; row < sharingLayout->rowCount(); ++row)
        {
            sharingLayout->setRowMinimumHeight(row, 0);
            sharingLayout->setRowStretch(row, 0);
        }
        for (int column = 0; column < columns; ++column)
        {
            sharingLayout->setColumnMinimumWidth(column, 0);
            sharingLayout->setColumnStretch(column, 0);
        }
        sharingLayout->addWidget(m_sharing, 0, 0, 1, columns);
    }

    m_status = new QLabel(this);
    m_status->setObjectName(u"settingsStatusLabel"_s);
    configureLabel(m_status);
    m_ui->verticalLayout_3->insertWidget(m_ui->verticalLayout_3->indexOf(m_buttons), m_status);
    m_changes = new QLabel(this);
    m_changes->setObjectName(u"settingsChangesLabel"_s);
    configureLabel(m_changes);
    m_ui->verticalLayout_3->insertWidget(m_ui->verticalLayout_3->indexOf(m_status), m_changes);
    m_reload = new QPushButton(tr("Reload"), this);
    m_reload->setObjectName(u"reloadServerPreferences"_s);
    m_reload->setToolTip(tr("Read the server settings again. Client interface changes are kept."));
    m_buttons->addButton(m_reload, QDialogButtonBox::ActionRole);
    m_serverPreferences = new ServerPreferencesEditor(this, connection, m_ui->advPageLayout,
        [this] { updateControls(); });
    connect(m_queue, &QGroupBox::toggled, this, &OptionsDialog::updateControls);
    connect(m_slow, &QGroupBox::toggled, this, &OptionsDialog::updateControls);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &OptionsDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &OptionsDialog::reject);
    connect(m_buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this] { saveSettings(false); });
    connect(m_reload, &QPushButton::clicked, this, &OptionsDialog::reloadSettings);
    configureKeyboardNavigation();

    // Queued delivery also handles the backend's synchronous preflight rejection:
    // the returned request ID has been assigned before a result is inspected.
    connect(connection, &Connection::preferencesReceived, this, [this](const quint64 id, const QJsonObject &preferences)
    {
        if (!m_sameSession || (id != m_readID))
            return;
        m_readID = 0;
        m_sharing->setReport(preferences);
        const bool verifying = m_verifying;
        m_verifying = false;
        const auto values = QueuePreferences::fromJson(preferences);
        const auto connections = ConnectionPreferences::fromJson(preferences);
        const auto speedLimits = speedLimitsFromJson(preferences);
        if (verifying)
        {
            bool matches = true;
            bool submittedQueueSettings = false;
            bool submittedSlowSettings = false;
            bool submittedConnectionSettings = false;
            bool submittedSharingSettings = false;
            std::array<bool, 2> submittedSpeedSettings {};
            QJsonObject submittedSharingPatch;
            for (auto it = m_submitted.constBegin(); it != m_submitted.constEnd(); ++it)
            {
                submittedConnectionSettings |= isConnectionField(it.key());
                submittedSharingSettings |= isSharingField(it.key());
                submittedQueueSettings |= isQueueField(it.key());
                if (isSpeedField(it.key()))
                    submittedSpeedSettings.at(it.key().startsWith(u"alt_") ? 1 : 0) = true;
                if (isSharingField(it.key()))
                    submittedSharingPatch.insert(it.key(), it.value());
                submittedSlowSettings |= (it.key() == u"dont_count_slow_torrents")
                    || it.key().startsWith(u"slow_torrent_");
                if ((it.key() != u"web_ui_password") && (preferences.value(it.key()) != it.value()))
                {
                    matches = false;
                    break;
                }
            }
            if (submittedQueueSettings && !values)
                matches = false;
            if (submittedSlowSettings && (!values || !values->slowTorrents || !values->slowTorrents->isEditable()))
                matches = false;
            if (submittedConnectionSettings && (!connections || !connections->isEditable()))
                matches = false;
            for (size_t section = 0; section < submittedSpeedSettings.size(); ++section)
            {
                if (submittedSpeedSettings.at(section) && !speedSectionAvailable(speedLimits, section))
                    matches = false;
            }
            if (submittedSharingSettings && (!Remote::SharingPreferences::isValidPatch(submittedSharingPatch)
                || !m_sharing->policyMatches(preferences, submittedSharingPatch)
                || (m_submittedSharingPolicy != m_sharing->policySnapshot())))
            {
                matches = false;
            }
            if (!matches)
            {
                m_serverSaveFailed = true;
                m_initial.reset();
                m_initialConnections.reset();
                m_initialSpeedLimits = {};
                m_initialDisplayedSpeedLimits = {};
                m_status->setText(tr("The server returned different or invalid settings, so the save is not verified. "
                    "Your input is preserved. Reload to inspect the current server values before trying again."));
                updateControls();
                return;
            }
            m_initial = values;
            m_initialConnections = connections;
            m_initialSpeedLimits = speedLimits;
            m_sharing->setPreferences(preferences);
            displaySnapshot(preferences);
            m_status->setText(m_submitted.contains(u"web_ui_password"_s)
                ? tr("Settings saved. Reconnect with the new password to verify the credential change.")
                : tr("Settings saved and verified on the server."));
            m_serverSaveFailed = false;
            const bool clientSaved = applyLocalSettings();
            if (!clientSaved)
            {
                // The remote commit already happened and cannot be rolled back by
                // the local failure, so report both outcomes explicitly.
                m_status->setText(m_status->text() + u'\n'
                    + tr("The server settings were saved and verified."));
            }
            updateControls();
            if (m_closeAfterSave && clientSaved)
                QDialog::accept();
            return;
        }
        m_initial = values;
        m_initialConnections = connections;
        m_initialSpeedLimits = speedLimits;
        m_sharing->setPreferences(preferences);
        m_serverSaveFailed = false;
        displaySnapshot(preferences);
        if (!values && (!connections || !connections->isEditable())
            && !speedSectionAvailable(speedLimits, 0) && !speedSectionAvailable(speedLimits, 1))
            m_status->setText(tr("Queue, connection and speed settings are unavailable or invalid. "
                "Other pages show the reported server values. Reload to read them again."));
        else
            m_status->setText(canWrite()
                ? tr("Settings read from the remote server.")
                : tr("Read-only on this server: saving partial preferences can reset unrelated settings. Use the server's WebUI to change them."));
        updateControls();
    }, Qt::QueuedConnection);
    connect(connection, &Connection::preferencesFailed, this, [this](const quint64 id, const QString &message)
    {
        if (!m_sameSession || (id != m_readID))
            return;
        m_readID = 0;
        const bool verifying = m_verifying;
        m_verifying = false;
        m_serverSaveFailed |= verifying;
        m_initial.reset();
        m_initialConnections.reset();
        m_initialSpeedLimits = {};
        m_initialDisplayedSpeedLimits = {};
        m_sharing->clear(tr("Sharing settings could not be read. Reload to try again."));
        m_status->setText(verifying
            ? tr("The save is not verified. %1\nYour input is preserved. Reload before trying again.").arg(message)
            : tr("%1\nReload to read the server settings again.").arg(message));
        updateControls();
    }, Qt::QueuedConnection);
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_sameSession || (id != m_writeID))
            return;
        m_writeID = 0;
        readSettings(true);
    }, Qt::QueuedConnection);
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_sameSession || (id != m_writeID))
            return;
        m_writeID = 0;
        m_serverSaveFailed = true;
        m_initial.reset();
        m_initialConnections.reset();
        m_initialSpeedLimits = {};
        m_initialDisplayedSpeedLimits = {};
        m_status->setText(tr("%1\nThe request may have changed server settings. Your input is preserved. "
            "Reload before trying again; the request will not be repeated automatically.").arg(message));
        updateControls();
    }, Qt::QueuedConnection);
    connect(connection, &Connection::sessionReset, this, &OptionsDialog::invalidateSession);
    connect(connection, &Connection::dataReadyChanged, this, [this](const bool ready)
    {
        if (!ready)
            invalidateSession();
    });

    if (!connection->dataReady())
    {
        m_status->setText(tr("Client settings are available offline. Connect to a server to read its settings."));
        m_connectionStatus->setText(tr("Not connected to a server."));
        for (QLabel *label : m_speedStatus)
            label->setText(tr("Not connected to a server."));
        m_sharing->clear(tr("Not connected to a server."));
    }
    updateControls();
    for (int row = 0; row < m_ui->tabSelection->count(); ++row)
    {
        const QVariant pageIndex = m_ui->tabSelection->item(row)->data(Qt::UserRole);
        if (pageIndex.isValid() && (pageIndex.toInt() == 0))
        {
            m_ui->tabSelection->setCurrentRow(row);
            break;
        }
    }
    QTimer::singleShot(0, this, [this] { readSettings(false); });
}

Remote::OptionsDialog::~OptionsDialog() = default;

QString Remote::OptionsDialog::noticeForPage(const QString &objectName) const
{
    if (objectName == u"tabAppearancePage"_s)
        return tr("Appearance, connection bar, and status bar settings are stored on this computer.");
    if (objectName == u"tabBehaviorPage"_s)
        return tr("Behavior settings are stored on this computer.");
    if (objectName == u"tabDownloadsPage"_s)
        return tr("Download and storage settings apply to the connected server.");
    if (objectName == u"tabAutomationPage"_s)
        return tr("Watched folders, external programs, and notifications are configured on the connected server.");
    if (objectName == u"tabConnectionPage"_s)
        return tr("Connection and upload-slot limits apply to the connected server. Uncheck a limit for unlimited.");
    if (objectName == u"tabSpeedPage"_s)
        return tr("Speed limits and scheduling apply to the connected server. Use 0 for unlimited.");
    if (objectName == u"tabBitTorrentPage"_s)
        return tr("Privacy, queueing, sharing, and tracker settings apply to the connected server.");
    if (objectName == u"tabRSSPage"_s)
        return tr("RSS settings apply to the connected server.");
    if (objectName == u"tabWebUIPage"_s)
        return tr("Web UI settings apply to the connected server.");
    if (objectName == u"tabAdvancedPage"_s)
        return tr("Advanced settings apply to the connected server.");
    return tr("Settings apply to the connected server.");
}

void Remote::OptionsDialog::configureNavigation()
{
    auto *navigation = m_ui->tabSelection;
    navigation->setAccessibleName(tr("Settings categories"));
    constexpr int iconExtent = 32;
    constexpr int padding = 6;
    navigation->setIconSize({iconExtent, iconExtent});

    if (!m_navigationSectionsBuilt)
    {
        // Designer lists the ten pages in display order. The user role keeps the
        // navigation-to-stack mapping stable while section captions are inserted.
        for (int row = 0; row < navigation->count(); ++row)
            navigation->item(row)->setData(Qt::UserRole, row);

        int serverBoundary = -1;
        for (int i = 0; i < m_ui->tabOption->count(); ++i)
        {
            const OptionsPageSpec *spec = optionsPageSpec(m_ui->tabOption->widget(i)->objectName());
            if (spec && !spec->local)
            {
                serverBoundary = i;
                break;
            }
        }
        Q_ASSERT(serverBoundary >= 0);

        auto *connected = new QListWidgetItem;
        connected->setText(tr("Connected server"));
        connected->setFlags(Qt::NoItemFlags);
        navigation->insertItem(serverBoundary, connected);

        auto *client = new QListWidgetItem;
        client->setText(tr("This client"));
        client->setFlags(Qt::NoItemFlags);
        navigation->insertItem(0, client);

        m_navigationSectionsBuilt = true;
    }

    const QFontMetrics metrics = navigation->fontMetrics();
    QFont headerFont = navigation->font();
    headerFont.setBold(true);
    const QFontMetrics headerMetrics(headerFont);
    const int itemHeight = iconExtent + metrics.height() + (2 * padding);
    const int headerHeight = headerMetrics.height() + (2 * padding);
    int textWidth = 0;
    for (int row = 0; row < navigation->count(); ++row)
    {
        auto *item = navigation->item(row);
        if (item->data(Qt::UserRole).isValid())
        {
            item->setTextAlignment(Qt::AlignHCenter);
            // The icon-mode list lays out one native item across the full row.
            item->setSizeHint({(std::numeric_limits<int>::max)(), itemHeight});
            item->setData(Qt::AccessibleTextRole, item->text());
            item->setToolTip(item->text().toHtmlEscaped());
            textWidth = (std::max)(textWidth, metrics.horizontalAdvance(item->text()));
        }
        else
        {
            item->setFont(headerFont);
            item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            item->setSizeHint({(std::numeric_limits<int>::max)(), headerHeight});
            textWidth = (std::max)(textWidth, headerMetrics.horizontalAdvance(item->text()));
        }
    }
    const int frame = 2 * navigation->frameWidth();
    const int scrollbar = navigation->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, navigation);
    const int width = (std::max)(textWidth, iconExtent) + (2 * padding);
    navigation->setMinimumWidth(width + frame + scrollbar);
}

void Remote::OptionsDialog::configureKeyboardNavigation()
{
    auto *themePath = m_ui->customThemeFilePath;
    const QList<QWidget *> controls {m_ui->tabSelection,
        m_ui->comboLanguage, m_ui->comboNumberDateFormat, m_ui->comboStyle, m_ui->comboColorScheme,
        m_ui->checkUseCustomTheme, themePath->findChild<QLineEdit *>(u"remotePathValue"_s),
        themePath->findChild<QToolButton *>(QString(), Qt::FindDirectChildrenOnly),
        m_chooseThemeFolder, m_reloadTheme, m_ui->checkUseSystemIcon, m_ui->buttonCustomizeUITheme,
        m_ui->connectionBarVisibility, m_ui->connectionBarAddress,
        m_ui->connectionBarUpdated, m_ui->connectionBarAddressFormat,
        m_ui->connectionBarDetailedTitle, m_ui->connectionBarReset,
        m_ui->checkMinimizeToSysTray, m_ui->checkCloseToSystray, m_ui->buttonOpenDefaultApps,
        m_ui->checkBoxFreeDiskSpaceStatusBar, m_ui->checkBoxExternalIPStatusBar,
        m_maxConnectionsEnabled, m_maxConnections, m_maxConnectionsPerTorrentEnabled, m_maxConnectionsPerTorrent,
        m_maxUploadsEnabled, m_maxUploads, m_maxUploadsPerTorrentEnabled, m_maxUploadsPerTorrent,
        m_ui->spinUploadLimit, m_ui->spinDownloadLimit, m_ui->spinUploadLimitAlt, m_ui->spinDownloadLimitAlt,
        m_queue, m_downloads, m_uploads, m_torrents,
        m_slow, m_slowDownloads, m_slowUploads, m_slowTimer,
        m_sharing->findChild<QWidget *>(u"sharingRatioEnabled"_s),
        m_sharing->findChild<QWidget *>(u"sharingRatioValue"_s),
        m_sharing->findChild<QWidget *>(u"sharingSeedingTimeEnabled"_s),
        m_sharing->findChild<QWidget *>(u"sharingSeedingTimeValue"_s),
        m_sharing->findChild<QWidget *>(u"sharingInactiveSeedingTimeEnabled"_s),
        m_sharing->findChild<QWidget *>(u"sharingInactiveSeedingTimeValue"_s),
        m_sharing->findChild<QWidget *>(u"sharingActionValue"_s),
        m_sharing->findChild<QWidget *>(u"sharingModeValue"_s),
        m_reload, m_buttons->button(QDialogButtonBox::Apply),
        m_buttons->button(QDialogButtonBox::Ok), m_buttons->button(QDialogButtonBox::Cancel)};
    for (int i = 1; i < controls.size(); ++i)
        setTabOrder(controls.at(i - 1), controls.at(i));
}

void Remote::OptionsDialog::updateCategoryIcons()
{
    for (int row = 0; row < m_ui->tabSelection->count(); ++row)
    {
        auto *item = m_ui->tabSelection->item(row);
        const QVariant pageIndex = item->data(Qt::UserRole);
        if (!pageIndex.isValid())
            continue;
        const QWidget *page = m_ui->tabOption->widget(pageIndex.toInt());
        if (const OptionsPageSpec *spec = optionsPageSpec(page->objectName()))
            setThemedIcon(item, QString::fromLatin1(spec->icon));
    }
}

void Remote::OptionsDialog::configureExternalThemeSettings()
{
    auto *group = m_ui->checkUseCustomTheme;
    auto *path = m_ui->customThemeFilePath;
    group->setChecked(m_settings && m_settings->value(u"GUI/UseCustomUITheme"_s, false).toBool());
    path->setText(m_settings ? m_settings->value(u"GUI/CustomUIThemePath"_s).toString() : QString());
    path->setLocalFileDialog(tr("Select qBittorrent UI Theme file"),
        tr("qBittorrent UI Theme file (*.qbtheme config.json);;All files (*)"));

    auto *pathEdit = path->findChild<QLineEdit *>(u"remotePathValue"_s);
    auto *chooseFile = path->findChild<QToolButton *>(QString(), Qt::FindDirectChildrenOnly);
    m_ui->label_16->setText(tr("Theme &source"));
    m_ui->label_16->setBuddy(pathEdit);
    chooseFile->setText(tr("Choose &file..."));
    chooseFile->setToolButtonStyle(Qt::ToolButtonTextOnly);

    m_chooseThemeFolder = new QPushButton(tr("Choose f&older..."), group);
    m_chooseThemeFolder->setObjectName(u"chooseThemeFolder"_s);
    m_chooseThemeFolder->setAutoDefault(false);
    m_reloadTheme = new QPushButton(tr("Reload &theme"), group);
    m_reloadTheme->setObjectName(u"reloadExternalTheme"_s);
    m_reloadTheme->setAutoDefault(false);
    m_externalThemeStatus = new QLabel(group);
    m_externalThemeStatus->setObjectName(u"externalThemeStatus"_s);
    configureLabel(m_externalThemeStatus);
    configureLabel(m_ui->defaultThemeDraftStatus);
    m_ui->defaultThemeDraftStatus->hide();

    auto *groupLayout = m_ui->horizontalLayout_18;
    groupLayout->removeWidget(m_ui->label_16);
    groupLayout->removeWidget(path);
    auto *layout = new QVBoxLayout;
    groupLayout->addLayout(layout);
    auto *sourceRow = new QHBoxLayout;
    layout->addLayout(sourceRow);
    sourceRow->addWidget(m_ui->label_16);
    sourceRow->addWidget(path, 1);
    sourceRow->addWidget(m_chooseThemeFolder);
    auto *statusRow = new QHBoxLayout;
    layout->addLayout(statusRow);
    statusRow->addWidget(m_externalThemeStatus, 1);
    statusRow->addWidget(m_reloadTheme, 0, Qt::AlignTop);

    m_themeValidationTimer = new QTimer(this);
    m_themeValidationTimer->setSingleShot(true);
    m_themeValidationTimer->setInterval(250);
    connect(m_themeValidationTimer, &QTimer::timeout, this, &OptionsDialog::updateExternalThemeValidation);
    connect(pathEdit, &QLineEdit::textChanged, this, [this]
    {
        m_externalThemeStatus->clear();
        m_themeValidationTimer->start();
        updateControls();
    });
    connect(m_chooseThemeFolder, &QPushButton::clicked, this, [this, path]
    {
        const QString currentPath = path->text().trimmed();
        const QFileInfo source(currentPath);
        const QString directory = (currentPath.isEmpty() || source.isDir()) ? currentPath : source.absolutePath();
        const QString folder = QFileDialog::getExistingDirectory(this, tr("Select UI theme folder"), directory);
        if (!folder.isEmpty())
            path->setText(folder);
    });
    connect(m_reloadTheme, &QPushButton::clicked, this, [this]
    {
        m_themeValidationTimer->stop();
        QString error;
        const bool reloaded = UIThemeManager::instance()->reloadCustomTheme(&error);
        m_externalThemeStatus->setText(reloaded
            ? tr("UI theme reloaded.") : tr("Could not reload the UI theme: %1").arg(error));
    });
    m_ui->buttonCustomizeUITheme->setEnabled(!group->isChecked());
    m_reloadTheme->setVisible(group->isChecked());
    connect(group, &QGroupBox::toggled, this, [this](const bool enabled)
    {
        m_ui->buttonCustomizeUITheme->setEnabled(!enabled);
        m_reloadTheme->setVisible(enabled);
        updateExternalThemeValidation();
        updateControls();
    });
    updateExternalThemeValidation();
}

QString Remote::OptionsDialog::updateExternalThemeValidation()
{
    m_themeValidationTimer->stop();
    const bool enabled = m_ui->checkUseCustomTheme->isChecked();
    m_externalThemeStatus->setVisible(enabled);
    if (!enabled)
        return {};
    const QString path = m_ui->customThemeFilePath->text().trimmed();
    QString error;
    if (UIThemeManager::instance()->validateTheme(path, &error))
    {
        m_externalThemeStatus->setText(tr("UI theme is valid."));
        return {};
    }
    const QString message = tr("The selected UI theme could not be loaded: %1").arg(error);
    m_externalThemeStatus->setText(path.isEmpty()
        ? tr("Choose a .qbtheme file, a theme folder, or its config.json file.") : message);
    return message;
}

void Remote::OptionsDialog::configureLocalSettings()
{
    m_ui->checkShowSystray->setTitle(tr("Notification area"));
    m_ui->checkMinimizeToSysTray->setText(tr("Minimize Qbitra to notification area"));
    m_ui->checkCloseToSystray->setText(tr("Close Qbitra to notification area"));

    m_ui->checkShowSystray->setChecked(!m_settings || m_settings->value(u"GUI/ShowTray"_s, true).toBool());
    connect(m_ui->checkShowSystray, &QGroupBox::toggled, this, &OptionsDialog::updateControls);
    m_ui->comboTrayIcon->setCurrentIndex(m_settings ? qBound(0, m_settings->value(u"GUI/TrayIconStyle"_s).toInt(), 1) : 0);
    connect(m_ui->comboTrayIcon, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    auto *startup = m_ui->windowStateComboBox;
    startup->addItems({tr("Normal"), tr("Minimized"), tr("Notification area")});
    startup->setCurrentIndex(m_settings ? qBound(0, m_settings->value(u"GUI/StartupWindow"_s).toInt(), 2) : 0);
    connect(startup, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    m_ui->checkMinimizeToSysTray->setChecked(m_settings && m_settings->value(u"GUI/MinimizeToTray"_s, false).toBool());
    m_ui->checkCloseToSystray->setChecked(m_settings && m_settings->value(u"GUI/CloseToTray"_s, true).toBool());
    for (auto *check : {m_ui->checkMinimizeToSysTray, m_ui->checkCloseToSystray})
        connect(check, &QCheckBox::toggled, this, &OptionsDialog::updateControls);
    const std::pair<QCheckBox *, QString> checks[] {
        {m_ui->confirmDeletion, u"GUI/ConfirmDeletion"_s},
        {m_ui->checkHideZero, u"GUI/HideZero"_s},
        {m_ui->checkBoxUseSeparateTrackerStatusFilter, u"GUI/SeparateTrackerStatus"_s},
        {m_ui->checkBoxHideZeroStatusFilters, u"GUI/HideZeroStatusFilters"_s},
        {m_ui->checkAltRowColors, u"GUI/AlternatingRowColors"_s},
        {m_ui->checkUseTorrentStatesColors, u"GUI/TorrentStateColors"_s},
        {m_ui->checkProgressBarFollowsTextColor, u"GUI/ProgressBarFollowsTextColor"_s},
        {m_ui->checkBoxFreeDiskSpaceStatusBar, u"GUI/FreeSpace"_s},
        {m_ui->checkBoxExternalIPStatusBar, u"GUI/ExternalIP"_s}};
    for (const auto &[check, key] : checks)
    {
        check->setChecked(m_settings ? m_settings->value(key, (check == m_ui->confirmDeletion || check == m_ui->checkAltRowColors || check == m_ui->checkUseTorrentStatesColors)).toBool()
            : (check == m_ui->confirmDeletion || check == m_ui->checkAltRowColors || check == m_ui->checkUseTorrentStatesColors));
        connect(check, &QCheckBox::toggled, this, &OptionsDialog::updateControls);
    }
    configureExternalThemeSettings();
    connect(m_ui->buttonCustomizeUITheme, &QPushButton::clicked, this, [this]
    {
        if (!m_themeDraftLoaded)
        {
            DefaultThemeDraft draft;
            QString error;
            if (!UIThemeManager::instance()->loadDefaultThemeDraft(&draft, &error))
            {
                m_status->setText(tr("The default UI theme could not be read: %1\nNo theme files were changed.").arg(error));
                return;
            }
            m_themeDraft = draft;
            m_themeBaseline = draft;
            m_themeBaselineSnapshot = draft.baselineSnapshot;
            m_themeDraftLoaded = true;
        }
        auto *dialog = new UIThemeDialog(m_themeDraft, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        // Only an accepted editor replaces the outer draft. Cancel, Esc, or
        // closing the sub-window leaves the previous draft untouched.
        connect(dialog, &QDialog::accepted, this, [this, dialog]
        {
            m_themeDraft = dialog->draft();
            m_themeDraft.baselineSnapshot = m_themeBaselineSnapshot;
            updateControls();
        });
        dialog->open();
    });
#if (defined(Q_OS_UNIX) && !defined(Q_OS_MACOS))
    m_ui->checkUseSystemIcon->setChecked(m_settings
        && m_settings->value(u"GUI/UseSystemIcons"_s, false).toBool());
    connect(m_ui->checkUseSystemIcon, &QCheckBox::toggled, this, &OptionsDialog::updateControls);
#else
    hideWidgetTree(m_ui->checkUseSystemIcon);
#endif
    m_ui->comboHideZero->setCurrentIndex(m_settings ? qBound(0, m_settings->value(u"GUI/HideZeroMode"_s).toInt(), 1) : 0);
    connect(m_ui->comboHideZero, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    for (QComboBox *combo : {m_ui->actionTorrentDlOnDblClBox, m_ui->actionTorrentFnOnDblClBox})
    {
        combo->clear();
        combo->addItem(tr("Start / stop torrent"), u"toggle"_s);
        combo->addItem(tr("Torrent sharing limits"), u"sharing"_s);
        combo->addItem(tr("No action"), u"none"_s);
        const QString key = combo == m_ui->actionTorrentDlOnDblClBox
            ? u"GUI/DownloadingDoubleClick"_s : u"GUI/CompletedDoubleClick"_s;
        const QString value = m_settings ? m_settings->value(key, u"toggle"_s).toString() : u"toggle"_s;
        const int index = combo->findData(value);
        combo->setCurrentIndex(index < 0 ? 0 : index);
        combo->setToolTip(tr("Files are stored on the server. Choose an action available to the remote client."));
        connect(combo, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    }
    configureConnectionBarSettings();
#ifdef Q_OS_WIN
    QSettings run(u"HKEY_CURRENT_USER/Software/Microsoft/Windows/CurrentVersion/Run"_s, QSettings::NativeFormat);
    m_ui->checkStartup->setText(tr("Start Qbitra when signing in to Windows"));
    m_ui->checkStartup->setChecked(run.contains(u"Qbitra"_s));
    connect(m_ui->checkStartup, &QCheckBox::toggled, this, &OptionsDialog::updateControls);
    hideWidgetTree(m_ui->assocPanel);
    m_ui->labelSetAssoc->setText(tr(
        "Open Windows Default Apps and choose Qbitra for .torrent files and magnet links."));
    connect(m_ui->buttonOpenDefaultApps, &QPushButton::clicked, this, [this]
    {
        if (!registerFileAssociations())
        {
            m_status->setText(tr("Could not register Qbitra for .torrent files and magnet links."));
            return;
        }
        if (!QDesktopServices::openUrl(QUrl(u"ms-settings:defaultapps"_s)))
            m_status->setText(tr("Open Default Apps in Windows Settings to choose Qbitra."));
    });
#else
    hideWidgetTree(m_ui->groupFileAssociation);
    hideWidgetTree(m_ui->checkStartup);
#endif
    m_ui->comboNumberDateFormat->addItem(tr("System locale"), u"system"_s);
    m_ui->comboNumberDateFormat->addItem(tr("Interface language"), u"interface"_s);
    const QString numberDateFormat = m_settings
        ? m_settings->value(u"GUI/NumberDateFormat"_s, u"system"_s).toString() : u"system"_s;
    const int numberDateIndex = m_ui->comboNumberDateFormat->findData(numberDateFormat);
    m_ui->comboNumberDateFormat->setCurrentIndex(numberDateIndex < 0 ? 0 : numberDateIndex);
    m_ui->comboNumberDateFormat->setToolTip(tr("System locale uses your operating system's number and date formats. "
        "Interface language follows the language currently in use; a pending language change applies after restart."));
    connect(m_ui->comboNumberDateFormat, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    m_initialPresentation = presentationSettings();
    m_initialLanguage = Localization::savedLanguageKey(m_settings
        ? m_settings->value(u"GUI/Language"_s).toString() : QString {});
    m_initialStyle = styleKey(styleChoice());
    m_initialColorScheme = colorSchemeKey(colorScheme());
    m_fusionColorScheme = m_initialColorScheme;
    m_ui->comboLanguage->addItem(tr("System"), u"system"_s);
    m_ui->comboLanguage->addItem(tr("English"), u"en"_s);
    m_ui->comboLanguage->addItem(tr("简体中文"), u"zh_CN"_s);
    for (const QString &key : Localization::installedLanguageKeys())
    {
        const QLocale locale(QString(key).replace(u'-', u'_'));
        const QString name = locale.nativeLanguageName();
        m_ui->comboLanguage->addItem(name.isEmpty() ? key : tr("%1 (%2)").arg(name, key), key);
    }
    if (m_ui->comboLanguage->findData(m_initialLanguage) < 0)
        m_ui->comboLanguage->addItem(tr("%1 (language pack unavailable)").arg(m_initialLanguage), m_initialLanguage);
    m_ui->comboStyle->addItem(tr("System"), u"system"_s);
    m_ui->comboStyle->addItem(u"Fusion"_s, u"fusion"_s);
    m_ui->comboColorScheme->addItem(tr("System"), u"system"_s);
    m_ui->comboColorScheme->addItem(tr("Light"), u"light"_s);
    m_ui->comboColorScheme->addItem(tr("Dark"), u"dark"_s);
    m_ui->comboLanguage->setCurrentIndex(m_ui->comboLanguage->findData(m_initialLanguage));
    m_ui->comboStyle->setCurrentIndex(m_ui->comboStyle->findData(m_initialStyle));
    m_ui->comboColorScheme->setCurrentIndex(m_ui->comboColorScheme->findData(m_initialColorScheme));
    m_ui->labelRestartRequired->setText(tr("The language selection is saved immediately, but the interface and its "
        "number and date formats change only after Qbitra restarts."));
    m_ui->labelRestartRequired->setWordWrap(true);
    m_ui->labelStyleHint->setText(tr("System style always uses a light appearance. Color scheme applies to Fusion."));
    m_ui->labelStyleHint->setWordWrap(true);
    const int labelWidth = (std::max)({m_ui->labelLanguage->sizeHint().width(),
        m_ui->labelNumberDateFormat->sizeHint().width(), m_ui->labelStyle->sizeHint().width(),
        m_ui->labelColorScheme->sizeHint().width()});
    for (QLabel *label : {m_ui->labelLanguage, m_ui->labelNumberDateFormat, m_ui->labelStyle, m_ui->labelColorScheme})
        label->setMinimumWidth(labelWidth);
    m_ui->labelLanguage->setBuddy(m_ui->comboLanguage);
    m_ui->labelNumberDateFormat->setBuddy(m_ui->comboNumberDateFormat);
    m_ui->labelStyle->setBuddy(m_ui->comboStyle);
    m_ui->labelColorScheme->setBuddy(m_ui->comboColorScheme);
    m_ui->comboLanguage->setAccessibleName(m_ui->labelLanguage->text());
    m_ui->comboNumberDateFormat->setAccessibleName(m_ui->labelNumberDateFormat->text());
    m_ui->comboStyle->setAccessibleName(m_ui->labelStyle->text());
    m_ui->comboColorScheme->setAccessibleName(m_ui->labelColorScheme->text());
    updateColorSchemeControl();
    connect(m_ui->comboLanguage, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    connect(m_ui->comboStyle, &QComboBox::currentIndexChanged, this, [this]
    {
        updateColorSchemeControl();
        updateControls();
    });
    connect(m_ui->comboColorScheme, &QComboBox::currentIndexChanged, this, [this]
    {
        if (m_ui->comboStyle->currentData().toString() == u"fusion")
            m_fusionColorScheme = m_ui->comboColorScheme->currentData().toString();
        else
            updateColorSchemeControl();
        updateControls();
    });
}

void Remote::OptionsDialog::showConnectionBarSettings()
{
    m_ui->tabOption->setCurrentWidget(m_ui->tabAppearancePage);
    for (int row = 0; row < m_ui->tabSelection->count(); ++row)
    {
        const auto page = m_ui->tabSelection->item(row)->data(Qt::UserRole);
        if (page.isValid() && page.toInt() == m_ui->tabOption->indexOf(m_ui->tabAppearancePage))
        {
            m_ui->tabSelection->setCurrentRow(row);
            break;
        }
    }
    m_ui->connectionBarVisibility->setFocus(Qt::OtherFocusReason);
    for (auto *parent = m_ui->connectionBarVisibility->parentWidget(); parent; parent = parent->parentWidget())
        if (auto *scroll = qobject_cast<QScrollArea *>(parent))
        {
            scroll->ensureWidgetVisible(m_ui->connectionBarVisibility);
            break;
        }
}

QJsonObject Remote::OptionsDialog::savedDisplaySettings() const
{
    QJsonObject values {{u"GUI/ConnectionSummary/Visibility"_s, 0},
        {u"GUI/ConnectionSummary/ShowAddress"_s, false},
        {u"GUI/ConnectionSummary/ShowLastSynchronization"_s, false},
        {u"GUI/ConnectionSummary/AddressFormat"_s, 0},
        {u"GUI/ConnectionSummary/DetailedTitle"_s, false},
        {u"GUI/FreeSpace"_s, false}, {u"GUI/ExternalIP"_s, false}};
    if (m_settings)
    {
        const QFileInfo source(m_settings->fileName());
        if (source.exists() && !source.isFile())
            return {};
        QSettings reader(m_settings->fileName(), m_settings->format());
        reader.setFallbacksEnabled(m_settings->fallbacksEnabled());
        reader.beginGroup(m_settings->group());
        reader.sync();
        if (reader.status() != QSettings::NoError)
            return {};
        for (auto it = values.begin(); it != values.end(); ++it)
        {
            const QVariant value = reader.value(it.key(), it.value().toVariant());
            it.value() = it.value().isBool() ? QJsonValue(value.toBool())
                : QJsonValue(qBound(0, value.toInt(), it.key().endsWith(u"Visibility") ? 2 : 1));
        }
    }
    return values;
}

void Remote::OptionsDialog::displaySettings(const QJsonObject &values)
{
    for (const auto &[combo, key] : {std::pair {m_ui->connectionBarVisibility, u"GUI/ConnectionSummary/Visibility"_s},
        std::pair {m_ui->connectionBarAddressFormat, u"GUI/ConnectionSummary/AddressFormat"_s}})
        if (values.contains(key))
        {
            const QSignalBlocker blocker(combo);
            combo->setCurrentIndex(values.value(key).toInt());
        }
    for (const auto &[check, key] : {std::pair {m_ui->connectionBarAddress, u"GUI/ConnectionSummary/ShowAddress"_s},
        std::pair {m_ui->connectionBarUpdated, u"GUI/ConnectionSummary/ShowLastSynchronization"_s},
        std::pair {m_ui->connectionBarDetailedTitle, u"GUI/ConnectionSummary/DetailedTitle"_s},
        std::pair {m_ui->checkBoxFreeDiskSpaceStatusBar, u"GUI/FreeSpace"_s},
        std::pair {m_ui->checkBoxExternalIPStatusBar, u"GUI/ExternalIP"_s}})
        if (values.contains(key))
        {
            const QSignalBlocker blocker(check);
            check->setChecked(values.value(key).toBool());
        }
}

void Remote::OptionsDialog::refreshSavedDisplaySettings()
{
    const auto saved = savedDisplaySettings();
    const auto draft = presentationSettings();
    QJsonObject following;
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (draft.value(it.key()) == m_initialPresentation.value(it.key())
            || draft.value(it.key()) == it.value())
        {
            following.insert(it.key(), it.value());
            m_initialPresentation.insert(it.key(), it.value());
        }
    displaySettings(following);
    updateControls();
}

void Remote::OptionsDialog::configureConnectionBarSettings()
{
    // New summary preferences deliberately never consult legacy ConnectionBar keys.
    m_ui->connectionBarVisibility->setCurrentIndex(qBound(0,
        m_settings ? m_settings->value(u"GUI/ConnectionSummary/Visibility"_s, 0).toInt() : 0, 2));
    m_ui->connectionBarAddressFormat->setCurrentIndex(qBound(0,
        m_settings ? m_settings->value(u"GUI/ConnectionSummary/AddressFormat"_s, 0).toInt() : 0, 1));
    for (const auto &[check, key] : {std::pair {m_ui->connectionBarAddress, u"ShowAddress"_s},
        std::pair {m_ui->connectionBarUpdated, u"ShowLastSynchronization"_s},
        std::pair {m_ui->connectionBarDetailedTitle, u"DetailedTitle"_s}})
    {
        check->setChecked(m_settings && m_settings->value(u"GUI/ConnectionSummary/"_s + key, false).toBool());
        connect(check, &QCheckBox::toggled, this, &OptionsDialog::updateControls);
    }
    connect(m_ui->connectionBarVisibility, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    connect(m_ui->connectionBarAddressFormat, &QComboBox::currentIndexChanged, this, &OptionsDialog::updateControls);
    connect(m_ui->connectionBarReset, &QPushButton::clicked, this, [this]
    {
        m_ui->connectionBarVisibility->setCurrentIndex(0);
        m_ui->connectionBarAddressFormat->setCurrentIndex(0);
        m_ui->connectionBarAddress->setChecked(false);
        m_ui->connectionBarUpdated->setChecked(false);
        m_ui->connectionBarDetailedTitle->setChecked(false);
        updateControls();
    });
}

void Remote::OptionsDialog::updateColorSchemeControl()
{
    const bool fusion = m_ui->comboStyle->currentData().toString() == u"fusion";
    const QSignalBlocker blocker(m_ui->comboColorScheme);
    m_ui->comboColorScheme->setCurrentIndex(m_ui->comboColorScheme->findData(fusion ? m_fusionColorScheme : u"light"_s));
    m_ui->comboColorScheme->setEnabled(fusion);
}

bool Remote::OptionsDialog::localSettingsChanged() const
{
    return (presentationSettings() != m_initialPresentation)
        || (m_ui->comboLanguage->currentData().toString() != m_initialLanguage)
        || (m_ui->comboStyle->currentData().toString() != m_initialStyle)
        || (m_fusionColorScheme != m_initialColorScheme)
        || (m_themeDraftLoaded && (m_themeDraft != m_themeBaseline));
}

QJsonObject Remote::OptionsDialog::presentationSettings() const
{
    QJsonObject settings {{u"GUI/AlternatingRowColors"_s, m_ui->checkAltRowColors->isChecked()},
        {u"GUI/TorrentStateColors"_s, m_ui->checkUseTorrentStatesColors->isChecked()},
        {u"GUI/ProgressBarFollowsTextColor"_s, m_ui->checkProgressBarFollowsTextColor->isChecked()},
        {u"GUI/DownloadingDoubleClick"_s, m_ui->actionTorrentDlOnDblClBox->currentData().toString()},
        {u"GUI/CompletedDoubleClick"_s, m_ui->actionTorrentFnOnDblClBox->currentData().toString()},
        {u"GUI/ConfirmDeletion"_s, m_ui->confirmDeletion->isChecked()},
        {u"GUI/HideZero"_s, m_ui->checkHideZero->isChecked()},
        {u"GUI/HideZeroMode"_s, m_ui->comboHideZero->currentIndex()},
        {u"GUI/SeparateTrackerStatus"_s, m_ui->checkBoxUseSeparateTrackerStatusFilter->isChecked()},
        {u"GUI/HideZeroStatusFilters"_s, m_ui->checkBoxHideZeroStatusFilters->isChecked()},
        {u"GUI/TrayIconStyle"_s, m_ui->comboTrayIcon->currentIndex()},
        {u"GUI/ShowTray"_s, m_ui->checkShowSystray->isChecked()},
        {u"GUI/StartupWindow"_s, m_ui->windowStateComboBox->currentIndex()},
        {u"GUI/MinimizeToTray"_s, m_ui->checkMinimizeToSysTray->isChecked()},
        {u"GUI/CloseToTray"_s, m_ui->checkCloseToSystray->isChecked()},
        {u"GUI/FreeSpace"_s, m_ui->checkBoxFreeDiskSpaceStatusBar->isChecked()},
        {u"GUI/ExternalIP"_s, m_ui->checkBoxExternalIPStatusBar->isChecked()},
        {u"GUI/UseCustomUITheme"_s, m_ui->checkUseCustomTheme->isChecked()},
        {u"GUI/CustomUIThemePath"_s, m_ui->customThemeFilePath->text()},
        {u"GUI/UseSystemIcons"_s, m_ui->checkUseSystemIcon->isChecked()},
        {u"GUI/NumberDateFormat"_s, m_ui->comboNumberDateFormat->currentData().toString()},
        {u"GUI/ConnectionSummary/Visibility"_s, m_ui->connectionBarVisibility->currentIndex()},
        {u"GUI/ConnectionSummary/ShowAddress"_s, m_ui->connectionBarAddress->isChecked()},
        {u"GUI/ConnectionSummary/ShowLastSynchronization"_s, m_ui->connectionBarUpdated->isChecked()},
        {u"GUI/ConnectionSummary/AddressFormat"_s, m_ui->connectionBarAddressFormat->currentIndex()},
        {u"GUI/ConnectionSummary/DetailedTitle"_s, m_ui->connectionBarDetailedTitle->isChecked()}};
#ifdef Q_OS_WIN
    settings.insert(u"GUI/RunAtSignIn"_s, m_ui->checkStartup->isChecked());
#endif
    return settings;
}

bool Remote::OptionsDialog::applyLocalSettings()
{
    // Re-read before every submit and retry. Never construct a writer when the
    // saved display values cannot be read: a failed write to a directory can
    // otherwise clear QSettings' shared cache, including untouched menu values.
    const auto savedDisplay = savedDisplaySettings();
    if (savedDisplay.isEmpty())
    {
        m_status->setText(tr("Client settings could not be saved. Check that the settings location is writable, "
            "then try again. Your input is preserved."));
        return false;
    }
    refreshSavedDisplaySettings();
    if (!localSettingsChanged())
        return true;
    const QString language = m_ui->comboLanguage->currentData().toString();
    const bool languageChanged = (language != m_initialLanguage);
    const QString style = m_ui->comboStyle->currentData().toString();
    const QString scheme = m_fusionColorScheme;
    const bool useCustomTheme = m_ui->checkUseCustomTheme->isChecked();
    const QString themePath = m_ui->customThemeFilePath->text().trimmed();
    const bool useSystemIcons = m_ui->checkUseSystemIcon->isChecked();
    if (const QString themeError = updateExternalThemeValidation(); !themeError.isEmpty())
    {
        m_status->setText(themeError);
        return false;
    }

    // Prepare the complete default-theme replacement before any local setting
    // is written. Nothing in the formal theme directory changes until commit.
    const bool themeDraftChanged = m_themeDraftLoaded && (m_themeDraft != m_themeBaseline);
    std::unique_ptr<DefaultThemeTransaction> themeTransaction;
    if (themeDraftChanged)
    {
        QString error;
        themeTransaction = UIThemeManager::instance()->prepareDefaultTheme(m_themeDraft,
            m_themeBaselineSnapshot, &error);
        if (!themeTransaction)
        {
            m_status->setText(tr("The default UI theme could not be saved: %1\n"
                "Your theme edits and other input are preserved.").arg(error));
            return false;
        }
    }

    QJsonObject presentation = presentationSettings();
    const QString visibilityKey = u"GUI/ConnectionSummary/Visibility"_s;
    const int draftVisibility = m_ui->connectionBarVisibility->currentIndex();
    const int baselineVisibility = m_initialPresentation.value(visibilityKey).toInt();
    const int savedVisibility = savedDisplay.value(visibilityKey).toInt();
    int resolvedVisibility = draftVisibility;
    if (draftVisibility == baselineVisibility)
        resolvedVisibility = savedVisibility;
    else if (savedVisibility != baselineVisibility && savedVisibility != draftVisibility)
    {
        QMessageBox confirmation(QMessageBox::Question, tr("Review display setting conflict"),
            tr("Visibility was changed outside this form.\nDraft: %1\nSaved: %2")
                .arg(m_ui->connectionBarVisibility->itemText(draftVisibility),
                    m_ui->connectionBarVisibility->itemText(savedVisibility)),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, this);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.button(QMessageBox::Yes)->setText(tr("Use draft"));
        confirmation.button(QMessageBox::No)->setText(tr("Keep saved value"));
        confirmation.setDefaultButton(QMessageBox::Cancel);
        confirmation.setEscapeButton(QMessageBox::Cancel);
        const auto answer = confirmation.exec();
        if (answer != QMessageBox::Yes && answer != QMessageBox::No)
            return false;
        if (answer == QMessageBox::No)
            resolvedVisibility = savedVisibility;
    }
    // 未修改或保留外部保存的字段不参与本次写入及失败回滚。
    presentation.insert(visibilityKey, resolvedVisibility);
    for (auto it = savedDisplay.begin(); it != savedDisplay.end(); ++it)
        if (presentation.value(it.key()) == it.value())
            presentation.remove(it.key());
    QStringList writtenKeys {u"GUI/Language"_s, u"GUI/Style"_s, u"GUI/ColorScheme"_s};
    for (auto it = presentation.begin(); it != presentation.end(); ++it)
        writtenKeys.append(it.key());
    writtenKeys.removeDuplicates();

    struct Backup
    {
        QString key;
        bool existed;
        QVariant value;
    };
    QList<Backup> backups;
    const auto settingsWriter = [this]() -> std::unique_ptr<QSettings>
    {
        if (!m_settings)
            return {};
        auto writer = std::make_unique<QSettings>(m_settings->fileName(), m_settings->format());
        writer->setFallbacksEnabled(m_settings->fallbacksEnabled());
        if (!m_settings->group().isEmpty())
            writer->beginGroup(m_settings->group());
        return writer;
    };
    // Restore only the keys this operation writes, never the whole INI.
    const auto restoreLocalSettings = [this, &backups, &settingsWriter]() -> bool
    {
        if (!m_settings || backups.isEmpty())
            return true;
        const auto writer = settingsWriter();
        for (const Backup &backup : backups)
        {
            if (backup.existed)
                writer->setValue(backup.key, backup.value);
            else
                writer->remove(backup.key);
        }
        writer->sync();
        m_settings->sync();
        return writer->status() == QSettings::NoError;
    };
    const auto reportFailure = [this](const QString &message, const bool restored)
    {
        m_status->setText(restored ? message
            : tr("%1\nThe previous client settings could not be fully restored. "
                 "Review the values before trying again.").arg(message));
    };

#ifdef Q_OS_WIN
    QSettings startupWriter(u"HKEY_CURRENT_USER/Software/Microsoft/Windows/CurrentVersion/Run"_s,
        QSettings::NativeFormat);
    const bool startupExisted = startupWriter.contains(u"Qbitra"_s);
    const QVariant startupValue = startupWriter.value(u"Qbitra"_s);
    const auto restoreStartup = [&startupWriter, startupExisted, &startupValue]() -> bool
    {
        if (startupExisted)
            startupWriter.setValue(u"Qbitra"_s, startupValue);
        else
            startupWriter.remove(u"Qbitra"_s);
        startupWriter.sync();
        return startupWriter.status() == QSettings::NoError;
    };
#endif

    if (m_settings)
    {
        // QSettings retains its first error. A fresh writer allows an explicit
        // retry after the user repairs the same settings location.
        const auto writer = settingsWriter();
        for (const QString &key : std::as_const(writtenKeys))
            backups.append({key, writer->contains(key), writer->value(key)});
        writer->setValue(u"GUI/Language"_s, language);
        writer->setValue(u"GUI/Style"_s, style);
        writer->setValue(u"GUI/ColorScheme"_s, scheme);
        for (auto it = presentation.begin(); it != presentation.end(); ++it)
            writer->setValue(it.key(), it.value().toVariant());
        writer->sync();
        if (writer->status() != QSettings::NoError)
        {
            reportFailure(tr("Client settings could not be saved. Check that the settings location is writable, "
                "then try again. Your input is preserved."), restoreLocalSettings());
            return false;
        }
        m_settings->sync();
    }
#ifdef Q_OS_WIN
    if (m_initialPresentation.value(u"GUI/RunAtSignIn"_s).toBool() != m_ui->checkStartup->isChecked())
    {
        if (m_ui->checkStartup->isChecked())
            startupWriter.setValue(u"Qbitra"_s, QString(u'"'
                + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + u'"'));
        else
            startupWriter.remove(u"Qbitra"_s);
        startupWriter.sync();
        if (startupWriter.status() != QSettings::NoError)
        {
            reportFailure(tr("Windows sign-in startup could not be updated."),
                restoreLocalSettings() && restoreStartup());
            return false;
        }
    }
#endif
    if (themeTransaction)
    {
        QString error;
        if (!UIThemeManager::instance()->commitDefaultTheme(*themeTransaction, &error))
        {
            const bool settingsRestored = restoreLocalSettings();
#ifdef Q_OS_WIN
            const bool startupRestored = restoreStartup();
#else
            const bool startupRestored = true;
#endif
            reportFailure(tr("The default UI theme could not be saved: %1\n"
                "Your theme edits and other input are preserved.").arg(error),
                settingsRestored && startupRestored);
            return false;
        }
    }

    // Only a fully successful commit advances the baselines, so Apply stays
    // enabled after a failure and a retry uses the preserved draft.
    m_initialStyle = style;
    m_initialColorScheme = scheme;
    m_initialLanguage = language;
    {
        const QSignalBlocker blocker(m_ui->connectionBarVisibility);
        m_ui->connectionBarVisibility->setCurrentIndex(resolvedVisibility);
    }
    m_initialPresentation = presentationSettings();
    if (m_themeDraftLoaded)
    {
        m_themeBaseline = m_themeDraft;
        if (themeTransaction)
            m_themeBaselineSnapshot = UIThemeManager::instance()->defaultThemeSnapshot();
    }
    setStyleChoice(styleChoiceFromKey(style));
    setColorScheme(colorSchemeFromKey(scheme));
    UIThemeManager::instance()->setTheme(useCustomTheme, themePath, useSystemIcons);
    // Formatting follows the catalog installed in this process, not a language
    // choice that still waits for the restart prompt.
    setNumberDateInterfaceLanguage(Localization::currentLanguageKey());
    setNumberDateFormatMode(m_ui->comboNumberDateFormat->currentData().toString());
    emit localSettingsApplied();
    if (m_settings && languageChanged)
        emit interfaceLanguageChanged();
    return true;
}

bool Remote::OptionsDialog::canWrite() const
{
    const auto &profile = m_connection->profile();
    return m_sameSession && (m_connection->dataReady())
        && profile && profile->supports(Feature::SparsePreferences);
}

bool Remote::OptionsDialog::writePending() const
{
    return m_issuingWrite || m_confirming || (m_writeID != 0) || m_verifying;
}

void Remote::OptionsDialog::readSettings(const bool verifyWrite)
{
    if (!m_sameSession || m_issuingRead || m_readID || m_issuingWrite || m_writeID
        || (!m_connection->dataReady()))
        return;
    m_initial.reset();
    m_initialConnections.reset();
    m_initialSpeedLimits = {};
    m_initialDisplayedSpeedLimits = {};
    m_verifying = verifyWrite;
    if (!verifyWrite)
        m_sharing->clear(tr("Reading sharing settings from the remote server\u2026"));
    m_status->setText(verifyWrite
        ? tr("The server accepted the request. Reading back settings to verify the save\u2026")
        : tr("Reading settings from the remote server\u2026"));
    m_issuingRead = true;
    updateControls();
    const quint64 id = m_connection->readPreferences();
    m_issuingRead = false;
    if (m_sameSession)
        m_readID = id;
    updateControls();
}

void Remote::OptionsDialog::reloadSettings()
{
    if (!m_sameSession || m_issuingRead || m_readID || writePending()
        || (!m_connection->dataReady()))
        return;
    if (m_serverSaveFailed || !m_sharing->editsComplete() || !changedServerFields().isEmpty())
    {
        m_confirming = true;
        updateControls();
        QMessageBox confirmation(QMessageBox::Warning, tr("Reload server settings"),
            tr("Reloading discards unsaved server edits and replaces them with the current server values. "
                "Client interface changes are kept."), QMessageBox::Discard | QMessageBox::Cancel, this);
        confirmation.setObjectName(u"reloadSettingsConfirmation"_s);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.setInformativeText(windowTitle());
        confirmation.setDefaultButton(QMessageBox::Cancel);
        confirmation.setEscapeButton(QMessageBox::Cancel);
        confirmation.button(QMessageBox::Discard)->setText(tr("Reload server settings"));
        const auto answer = static_cast<QMessageBox::StandardButton>(confirmation.exec());
        m_confirming = false;
        updateControls();
        if (answer != QMessageBox::Discard)
            return;
    }
    readSettings(false);
}

void Remote::OptionsDialog::displayValues(const QueuePreferences &values, const QJsonObject &preferences)
{
    m_queue->setChecked(values.queueingEnabled);
    m_downloads->setValue(values.maxActiveDownloads);
    m_uploads->setValue(values.maxActiveUploads);
    m_torrents->setValue(values.maxActiveTorrents);
    if (values.slowTorrents)
    {
        const auto &slow = *values.slowTorrents;
        m_slow->setCheckable(true);
        m_slow->setChecked(slow.dontCountSlowTorrents);
        const auto displayThreshold = [](QSpinBox *control, const int value, const int minimum, const int maximum)
        {
            // Preserve a complete but out-of-range snapshot without silently clamping it.
            control->setRange((std::min)(value, minimum), (std::max)(value, maximum));
            control->setValue(value);
        };
        displayThreshold(m_slowDownloads, slow.downloadRateThreshold, 0, 2000000);
        displayThreshold(m_slowUploads, slow.uploadRateThreshold, 0, 2000000);
        displayThreshold(m_slowTimer, slow.inactiveTimer, 1, 999999);
        m_slow->show();
        m_slowStatus->setText(slow.isEditable() ? QString()
            : tr("Read-only slow-torrent settings: a server value is outside the supported editing range. "
                "Rates must be 0\u20132000000 KiB/s and the timer 1\u2013999999 seconds. "
                "The server values are preserved; use its WebUI to change them."));
        m_slowStatus->setVisible(!slow.isEditable());
    }
    else
    {
        const QJsonValue enabled = preferences.value(u"dont_count_slow_torrents"_s);
        m_slow->setCheckable(enabled.isBool());
        m_slow->setChecked(enabled.isBool() && enabled.toBool());
        m_slow->hide();
        m_slowStatus->setText(tr("Slow-torrent settings are unavailable or invalid and are read-only. "
            "Current server values: switch = %1; download threshold (KiB/s) = %2; "
            "upload threshold (KiB/s) = %3; inactivity timer (seconds) = %4.")
            .arg(rawPreferenceValue(preferences, u"dont_count_slow_torrents"_s, tr("unavailable")),
                rawPreferenceValue(preferences, u"slow_torrent_dl_rate_threshold"_s, tr("unavailable")),
                rawPreferenceValue(preferences, u"slow_torrent_ul_rate_threshold"_s, tr("unavailable")),
                rawPreferenceValue(preferences, u"slow_torrent_inactive_timer"_s, tr("unavailable"))));
        m_slowStatus->show();
    }
}

void Remote::OptionsDialog::displaySnapshot(const QJsonObject &preferences)
{
    m_serverPreferences->display(preferences);
    m_queue->setVisible(m_initial.has_value());
    m_queueStatus->setVisible(!m_initial);
    if (m_initial)
        displayValues(*m_initial, preferences);
    else
    {
        m_slowStatus->hide();
        m_queueStatus->setText(tr("Queue settings are unavailable or invalid and are read-only. "
            "Current server values: switch = %1; active downloads = %2; active uploads = %3; active torrents = %4.")
            .arg(rawPreferenceValue(preferences, u"queueing_enabled"_s, tr("unavailable")),
                rawPreferenceValue(preferences, u"max_active_downloads"_s, tr("unavailable")),
                rawPreferenceValue(preferences, u"max_active_uploads"_s, tr("unavailable")),
                rawPreferenceValue(preferences, u"max_active_torrents"_s, tr("unavailable"))));
    }
    displayConnections(preferences);
    displaySpeedLimits(preferences);
}

void Remote::OptionsDialog::displayConnections(const QJsonObject &preferences)
{
    m_connectionLimits->setVisible(m_initialConnections.has_value());
    m_connectionStatus->setVisible(!m_initialConnections || !m_initialConnections->isEditable());
    const QString rawValues = tr("Current server values: global connections = %1; connections per torrent = %2; "
        "global upload slots = %3; upload slots per torrent = %4.")
        .arg(rawPreferenceValue(preferences, u"max_connec"_s, tr("unavailable")),
            rawPreferenceValue(preferences, u"max_connec_per_torrent"_s, tr("unavailable")),
            rawPreferenceValue(preferences, u"max_uploads"_s, tr("unavailable")),
            rawPreferenceValue(preferences, u"max_uploads_per_torrent"_s, tr("unavailable")));
    if (m_initialConnections)
    {
        const auto &values = *m_initialConnections;
        const auto displayLimit = [](QCheckBox *check, QSpinBox *spin, const int value)
        {
            check->setChecked(value != -1);
            // -1 is explicitly represented by the unchecked limit, not by the retained spin value.
            spin->setRange((std::min)(1, (value == -1) ? 1 : value), (std::numeric_limits<int>::max)());
            spin->setValue((value == -1) ? 1 : value);
        };
        displayLimit(m_maxConnectionsEnabled, m_maxConnections, values.maxConnections);
        displayLimit(m_maxConnectionsPerTorrentEnabled, m_maxConnectionsPerTorrent, values.maxConnectionsPerTorrent);
        displayLimit(m_maxUploadsEnabled, m_maxUploads, values.maxUploads);
        displayLimit(m_maxUploadsPerTorrentEnabled, m_maxUploadsPerTorrent, values.maxUploadsPerTorrent);
        m_connectionStatus->setText(values.isEditable() ? QString()
            : tr("Read-only connection settings: enabled limits must be at least 1, or -1 for unlimited. "
                "The server returned a value outside this range. Its exact values are preserved; use its WebUI to change them. %1")
                .arg(rawValues));
    }
    else
    {
        m_connectionStatus->setText(tr("Connection settings are unavailable or invalid and are read-only. %1").arg(rawValues));
    }
}

void Remote::OptionsDialog::displaySpeedLimits(const QJsonObject &preferences)
{
    const auto &fields = speedFields();
    for (size_t section = 0; section < m_speedSections.size(); ++section)
    {
        bool rounded = false;
        for (size_t i = section * 2; i < (section + 1) * 2; ++i)
        {
            QSpinBox *spin = m_speedLimits.at(i);
            const QSignalBlocker blocker(spin);
            if (const auto &value = m_initialSpeedLimits.at(i))
            {
                // Match the official KiB/s controls while keeping the exact B/s
                // baseline: untouched fractional-KiB and clamped limits stay intact.
                spin->setValue((std::max)(0, *value) / 1024);
                m_initialDisplayedSpeedLimits.at(i) = spin->value();
                rounded |= (*value > 0) && (*value != spin->value() * 1024);
                spin->setToolTip(tr("Current server value: %1 B/s. Unchanged limits are preserved exactly.")
                    .arg(rawPreferenceValue(preferences, fields.at(i), tr("unavailable"))));
            }
            else
            {
                spin->clear();
                spin->setToolTip(tr("This speed limit is unavailable or invalid on the server."));
            }
        }
        m_speedSections.at(section)->show();
        QLabel *status = m_speedStatus.at(section);
        const QString values = tr("Current server values (B/s): upload = %1; download = %2.")
            .arg(rawPreferenceValue(preferences, fields.at(section * 2), tr("unavailable")),
                rawPreferenceValue(preferences, fields.at((section * 2) + 1), tr("unavailable")));
        if (!speedSectionAvailable(m_initialSpeedLimits, section))
            status->setText(tr("Read-only speed limits: server fields are unavailable or invalid. %1").arg(values));
        else if (rounded)
            status->setText(tr("Some server limits cannot be shown exactly in whole KiB/s. "
                "Unchanged values are preserved. %1").arg(values));
        else
            status->clear();
        status->setVisible(!speedSectionAvailable(m_initialSpeedLimits, section) || rounded);
    }
}

Remote::QueuePreferences Remote::OptionsDialog::displayedValues() const
{
    QueuePreferences values {m_queue->isChecked(), m_downloads->value(), m_uploads->value(), m_torrents->value()};
    if (m_initial && m_initial->slowTorrents && m_initial->slowTorrents->isEditable())
    {
        values.slowTorrents = SlowTorrentPreferences {m_slow->isChecked(), m_slowDownloads->value(),
            m_slowUploads->value(), m_slowTimer->value()};
    }
    return values;
}

Remote::ConnectionPreferences Remote::OptionsDialog::displayedConnections() const
{
    return {m_maxConnectionsEnabled->isChecked() ? m_maxConnections->value() : -1,
        m_maxConnectionsPerTorrentEnabled->isChecked() ? m_maxConnectionsPerTorrent->value() : -1,
        m_maxUploadsEnabled->isChecked() ? m_maxUploads->value() : -1,
        m_maxUploadsPerTorrentEnabled->isChecked() ? m_maxUploadsPerTorrent->value() : -1};
}

void Remote::OptionsDialog::updateControls()
{
    if (!m_serverPreferences) return;
    const bool connected = m_sameSession && (m_connection->dataReady());
    const bool writable = connected && !m_issuingRead && !m_readID && !writePending() && canWrite();
    m_serverPreferences->setWritable(writable && !m_serverSaveFailed);
    const bool queueEditable = writable && m_initial.has_value();
    const bool connectionEditable = writable && m_initialConnections && m_initialConnections->isEditable();
    bool speedEditable = false;
    for (size_t section = 0; section < m_speedSections.size(); ++section)
    {
        const bool sectionEditable = writable && speedSectionAvailable(m_initialSpeedLimits, section);
        m_speedSections.at(section)->setEnabled(sectionEditable
            || (writable && m_serverPreferences->hasEditableFieldsWithin(m_speedSections.at(section))));
        m_speedLimits.at(section * 2)->setEnabled(sectionEditable);
        m_speedLimits.at(section * 2 + 1)->setEnabled(sectionEditable);
        speedEditable |= sectionEditable;
    }
    const auto &profile = m_connection->profile();
    m_sharing->setInactiveSeedingTimeSupported(profile && profile->supports(Feature::InactiveSeedingLimit));
    m_sharing->setMatchingModeSupported(profile && profile->supports(Feature::SharingLimitMode));
    m_sharing->setWritable(writable && !m_serverSaveFailed);
    m_queue->setEnabled(queueEditable);
    m_slow->setEnabled(queueEditable && m_queue->isChecked()
        && m_initial->slowTorrents && m_initial->slowTorrents->isEditable());
    m_connectionLimits->setEnabled(connectionEditable);
    const auto updateLimit = [connectionEditable](QCheckBox *check, QSpinBox *spin)
    {
        spin->setEnabled(connectionEditable && check->isChecked());
    };
    updateLimit(m_maxConnectionsEnabled, m_maxConnections);
    updateLimit(m_maxConnectionsPerTorrentEnabled, m_maxConnectionsPerTorrent);
    updateLimit(m_maxUploadsEnabled, m_maxUploads);
    updateLimit(m_maxUploadsPerTorrentEnabled, m_maxUploadsPerTorrent);
    const bool busy = m_issuingRead || m_readID || writePending();
    const bool sharingEditsComplete = m_sharing->editsComplete() && m_serverPreferences->editsComplete();
    m_ui->UISettingsBox->setEnabled(!busy);
    const auto *themeManager = UIThemeManager::instance();
    const QString themePath = m_ui->customThemeFilePath->text().trimmed();
    m_reloadTheme->setEnabled(m_ui->checkUseCustomTheme->isChecked() && !themePath.isEmpty()
        && themeManager->useCustomTheme() && (themePath == themeManager->customThemePath()));
    const bool themeDraftDirty = m_themeDraftLoaded && (m_themeDraft != m_themeBaseline);
    m_ui->defaultThemeDraftStatus->setVisible(themeDraftDirty);
    if (themeDraftDirty)
    {
        m_ui->defaultThemeDraftStatus->setText(m_ui->checkUseCustomTheme->isChecked()
            ? tr("Your default UI theme edits are kept and Apply or OK saves them. "
                "They take effect when the custom UI theme is disabled.")
            : tr("Default UI theme edits are not saved until you choose Apply or OK."));
    }
    m_ui->systrayBox->setEnabled(!busy);
    m_ui->checkShowSystray->setEnabled(QSystemTrayIcon::isSystemTrayAvailable());
    m_ui->comboHideZero->setEnabled(m_ui->checkHideZero->isChecked());
    m_ui->connectionBarGroup->setEnabled(!busy);
    m_ui->statusBarGroup->setEnabled(!busy);
    const bool localChanged = localSettingsChanged();
    const bool serverChanged = m_serverSaveFailed || !sharingEditsComplete || !changedServerFields().isEmpty();
    if (localChanged && serverChanged)
        m_changes->setText(tr("Unsaved changes: client and server settings."));
    else if (localChanged)
        m_changes->setText(tr("Unsaved changes: client settings."));
    else if (serverChanged)
        m_changes->setText(tr("Unsaved changes: server settings."));
    m_changes->setVisible(!busy && (localChanged || serverChanged));
    const bool editsComplete = !m_sameSession || sharingEditsComplete || m_serverSaveFailed;
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(!busy && editsComplete
        && (queueEditable || connectionEditable || speedEditable || (writable && (m_sharing->hasEditableUnit()
            || (!m_serverSaveFailed && m_serverPreferences->hasEditableFields()))) || localChanged));
    m_buttons->button(QDialogButtonBox::Apply)->setEnabled(!busy && editsComplete
        && (localChanged || (writable && !m_serverSaveFailed && !changedServerFields().isEmpty())));
    m_buttons->button(QDialogButtonBox::Cancel)->setEnabled(!writePending());
    m_reload->setEnabled(connected && !m_issuingRead && !m_readID && !writePending());
}

void Remote::OptionsDialog::accept()
{
    saveSettings(true);
}

QJsonObject Remote::OptionsDialog::changedServerFields() const
{
    if (!m_sameSession)
        return {};
    QJsonObject patch = m_initial ? m_initial->changedFields(displayedValues()) : QJsonObject();
    if (m_initialConnections && m_initialConnections->isEditable())
    {
        const QJsonObject connectionPatch = m_initialConnections->changedFields(displayedConnections());
        for (auto it = connectionPatch.constBegin(); it != connectionPatch.constEnd(); ++it)
            patch.insert(it.key(), it.value());
    }
    const QJsonObject sharingPatch = m_sharing->changedFields();
    for (auto it = sharingPatch.constBegin(); it != sharingPatch.constEnd(); ++it)
        patch.insert(it.key(), it.value());
    const QJsonObject extraPatch = m_serverPreferences->changedFields();
    for (auto it = extraPatch.cbegin(); it != extraPatch.cend(); ++it)
        patch.insert(it.key(), it.value());
    for (size_t section = 0; section < m_speedSections.size(); ++section)
    {
        if (!speedSectionAvailable(m_initialSpeedLimits, section))
            continue;
        for (size_t i = section * 2; i < (section + 1) * 2; ++i)
        {
            if (m_speedLimits.at(i)->value() != m_initialDisplayedSpeedLimits.at(i))
                patch.insert(speedFields().at(i), m_speedLimits.at(i)->value() * 1024);
        }
    }
    return patch;
}

void Remote::OptionsDialog::saveSettings(const bool closeAfterSave)
{
    if (m_issuingRead || m_readID || writePending())
        return;
    if (m_serverSaveFailed)
    {
        if (localSettingsChanged())
        {
            if (applyLocalSettings())
            {
                m_status->setText(tr("Client settings saved. Server changes were not retried. "
                    "Reload before applying server settings again."));
                if (closeAfterSave)
                    QDialog::accept();
            }
            updateControls();
        }
        else
        {
            m_status->setText(tr("Reload the server settings before applying these changes again."));
        }
        return;
    }
    if (m_sameSession && (!m_sharing->editsComplete() || !m_serverPreferences->editsComplete()))
        return;
    const bool serverEditable = canWrite() && (m_initial || (m_initialConnections && m_initialConnections->isEditable())
        || speedSectionAvailable(m_initialSpeedLimits, 0) || speedSectionAvailable(m_initialSpeedLimits, 1)
        || m_sharing->hasEditableUnit() || m_serverPreferences->hasEditableFields());
    if (!serverEditable && !localSettingsChanged())
        return;
    m_closeAfterSave = closeAfterSave;
    m_submitted = serverEditable ? changedServerFields() : QJsonObject();
    if (m_submitted.isEmpty())
    {
        const bool localChanged = localSettingsChanged();
        const bool clientSaved = applyLocalSettings();
        if (localChanged && clientSaved)
            m_status->setText(tr("Client settings saved."));
        updateControls();
        if (closeAfterSave && clientSaved)
            QDialog::accept();
        return;
    }
    QJsonObject sharingPatch;
    for (auto it = m_submitted.constBegin(); it != m_submitted.constEnd(); ++it)
    {
        if (isSharingField(it.key()))
            sharingPatch.insert(it.key(), it.value());
    }
    if (!sharingPatch.isEmpty())
    {
        m_submittedSharingPolicy = m_sharing->policySnapshot();
        m_confirming = true;
        updateControls();
        QMessageBox confirmation(QMessageBox::Warning, tr("Review sharing changes"),
            m_sharing->confirmationText(sharingPatch), QMessageBox::Yes | QMessageBox::Cancel, this);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.setInformativeText(windowTitle());
        confirmation.setDefaultButton(QMessageBox::Cancel);
        confirmation.setEscapeButton(QMessageBox::Cancel);
        confirmation.button(QMessageBox::Yes)->setText(tr("Save changes"));
        const QMessageBox::StandardButton answer = static_cast<QMessageBox::StandardButton>(confirmation.exec());
        m_confirming = false;
        updateControls();
        if ((answer != QMessageBox::Yes) || !m_sameSession || !canWrite()
            || (m_sharing->policySnapshot() != m_submittedSharingPolicy)
            || (changedServerFields() != m_submitted))
        {
            if (m_sameSession && (answer != QMessageBox::Yes))
                m_status->setText(tr("Sharing changes were not saved. Your input is preserved."));
            updateControls();
            return;
        }
    }
    m_status->setText(tr("Saving settings on the remote server\u2026"));
    m_issuingWrite = true;
    updateControls();
    const quint64 id = m_connection->submit(Operation::SetPreferences,
        {{u"json"_s, QString::fromUtf8(QJsonDocument(m_submitted).toJson(QJsonDocument::Compact))}});
    m_issuingWrite = false;
    if (m_sameSession)
        m_writeID = id;
    updateControls();
}

void Remote::OptionsDialog::reject()
{
    if (!writePending())
        QDialog::reject();
}

void Remote::OptionsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    QTimer::singleShot(0, this, [this] { updateCategoryIcons(); });
    if (m_layoutInitialized)
        return;
    m_layoutInitialized = true;
    configureNavigation();
    if (const QScreen *currentScreen = screen())
    {
        const QRect available = currentScreen->availableGeometry();
        resize((std::min)(width(), available.width() * 9 / 10),
            (std::min)(height(), available.height() * 9 / 10));
    }
    const int navigationWidth = m_ui->tabSelection->minimumWidth();
    m_ui->hsplitter->setSizes({navigationWidth, m_ui->hsplitter->width() - navigationWidth});
}

bool Remote::OptionsDialog::focusNextPrevChild(const bool next)
{
    const bool moved = QDialog::focusNextPrevChild(next);
    QWidget *field = focusWidget();
    if (!moved || !field)
        return moved;
    while (field->parentWidget() && (field->parentWidget()->focusProxy() == field))
        field = field->parentWidget();
    for (QWidget *parent = field->parentWidget(); parent && (parent != this); parent = parent->parentWidget())
    {
        auto *scroll = qobject_cast<QScrollArea *>(parent);
        if (!scroll || !scroll->widget() || !scroll->widget()->isAncestorOf(field))
            continue;
        const QRect fieldRect(field->mapTo(scroll->widget(), QPoint()), field->size());
        scroll->ensureVisible(fieldRect.center().x(), fieldRect.center().y(),
            ((fieldRect.width() + 1) / 2) + 1, ((fieldRect.height() + 1) / 2) + 1);
        break;
    }
    return moved;
}

void Remote::OptionsDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (m_layoutInitialized && ((event->type() == QEvent::FontChange) || (event->type() == QEvent::StyleChange)))
        configureNavigation();
    if ((event->type() == QEvent::PaletteChange) || (event->type() == QEvent::ApplicationPaletteChange))
    {
        QTimer::singleShot(0, this, [this] { updateCategoryIcons(); });
    }
}

void Remote::OptionsDialog::closeEvent(QCloseEvent *event)
{
    if (writePending())
        event->ignore();
    else
        QDialog::closeEvent(event);
}

void Remote::OptionsDialog::invalidateSession()
{
    if (!m_sameSession)
        return;
    m_sameSession = false;
    m_initial.reset();
    m_initialConnections.reset();
    m_initialSpeedLimits = {};
    m_initialDisplayedSpeedLimits = {};
    m_readID = 0;
    m_writeID = 0;
    m_issuingRead = false;
    m_issuingWrite = false;
    m_verifying = false;
    m_serverSaveFailed = false;
    m_submitted = {};
    m_submittedSharingPolicy = {};
    m_closeAfterSave = false;
    m_sharing->clear(tr("The connection changed. Reopen settings for the current server."));
    m_status->setText(tr("The connection changed. Client interface changes are preserved and can still be saved. "
        "Reopen settings to edit the current server."));
    for (QMessageBox *confirmation : findChildren<QMessageBox *>(QString(), Qt::FindDirectChildrenOnly))
        confirmation->reject();
    updateControls();
    if (!localSettingsChanged())
        QDialog::reject();
}
