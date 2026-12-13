// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
#include "serverpreferenceseditor.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QGroupBox>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSet>
#include <QTableWidget>
#include <QTimeEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <QTreeView>
#include <QStandardItemModel>
#include <QPushButton>
#include <QInputDialog>
#include <QMessageBox>
#include <QApplication>
#include <QClipboard>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QStackedWidget>
#include <QVersionNumber>
#include "connection.h"
#include "optionspathplaceholder.h"
#include "sensitiveinfo.h"
#include "serverpreferences.h"
#include "torrentoptionlabels.h"
using namespace Qt::Literals::StringLiterals;

namespace
{
    QString interfaceValue(const QComboBox &combo)
    {
        return (combo.currentIndex() >= 0) && (combo.currentText() == combo.itemText(combo.currentIndex()))
            ? combo.currentData().toString() : combo.currentText();
    }

    void selectInterfaceValue(QComboBox &combo, const QString &value, const QString &fallbackName = {})
    {
        int index = combo.findData(value);
        if (index < 0)
        {
            index = combo.count();
            combo.addItem(fallbackName.isEmpty() ? value : fallbackName, value);
        }
        combo.setCurrentIndex(index);
    }
}

Remote::ServerPreferencesEditor::ServerPreferencesEditor(QWidget *owner, Connection *connection,
    QVBoxLayout *advancedLayout, std::function<void()> changed)
    : QObject(owner), m_owner(owner), m_connection(connection), m_table(new QTableWidget(owner)), m_changed(std::move(changed))
{
    m_loading = true;
    m_table->setObjectName(u"remoteAdvancedPreferences"_s);
    m_table->setColumnCount(2);
    m_table->setHorizontalHeaderLabels({tr("Setting"), tr("Server value")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setSortingEnabled(false);
    advancedLayout->addWidget(m_table, 1);
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (!m_buildInfoID || id != m_buildInfoID)
            return;
        m_buildInfoID = 0;
        const QVersionNumber version = QVersionNumber::fromString(value.toObject().value(u"libtorrent"_s).toString());
        m_libtorrent2 = version >= QVersionNumber(2, 0);
        m_libtorrent21 = version >= QVersionNumber(2, 1);
        if (auto *combo = m_table->findChild<QComboBox *>(u"serverPreference_disk_io_type"_s);
            combo && m_libtorrent21 && combo->findData(4) < 0)
            combo->addItem(tr("Pread/pwrite"), 4);
        if (auto *combo = m_table->findChild<QComboBox *>(u"serverPreference_disk_io_write_mode"_s);
            combo && m_libtorrent2 && combo->findData(2) < 0)
            combo->addItem(tr("Write-through"), 2);
    });
    connect(connection, &Connection::sessionReset, this, [this] { m_buildInfoID = 0; });
    if (connection->profile() && connection->profile()->endpoint(Operation::BuildInfo))
        m_buildInfoID = connection->readResource(Operation::BuildInfo);
    const std::pair<const char *, const char *> direct[] {
        {"checkPreallocateAll", "preallocate_all"}, {"checkAppendqB", "incomplete_files_ext"},
        {"checkUnwantedFolder", "use_unwanted_folder"}, {"comboSavingMode", "auto_tmm_enabled"},
        {"checkUseCategoryPaths", "use_category_paths_in_manual_mode"}, {"textSavePath", "save_path"},
        {"checkUseDownloadPath", "temp_path_enabled"}, {"textDownloadPath", "temp_path"},
        {"backupDirCheckBox", "torrent_files_backup_enabled"}, {"backupDirPathEdit", "torrent_files_backup_dir"},
        {"finishedBackupDirCheckBox", "torrent_files_finished_backup_dir_enabled"},
        {"finishedBackupDirPathEdit", "torrent_files_finished_backup_dir"}, {"removeBackupTorrentFileCheckBox", "remove_torrent_file_backup"},
        {"groupExcludedFileNames", "excluded_file_names_enabled"}, {"textExcludedFileNames", "excluded_file_names"},
        {"groupBoxRunOnAdded", "autorun_on_torrent_added_enabled"}, {"lineEditRunOnAdded", "autorun_on_torrent_added_program"},
        {"groupBoxRunOnFinished", "autorun_enabled"}, {"lineEditRunOnFinished", "autorun_program"},
        {"spinPort", "listen_port"}, {"checkUPnP", "upnp"}, {"comboProtocol", "bittorrent_protocol"},
        {"textProxyIP", "proxy_ip"}, {"spinProxyPort", "proxy_port"}, {"checkProxyAuth", "proxy_auth_enabled"},
        {"textProxyUsername", "proxy_username"}, {"textProxyPassword", "proxy_password"},
        {"checkProxyHostnameLookup", "proxy_hostname_lookup"}, {"checkProxyBitTorrent", "proxy_bittorrent"},
        {"checkProxyPeerConnections", "proxy_peer_connections"}, {"checkProxyRSS", "proxy_rss"}, {"checkProxyMisc", "proxy_misc"},
        {"checkIPFilter", "ip_filter_enabled"}, {"textFilterPath", "ip_filter_path"}, {"checkIpFilterTrackers", "ip_filter_trackers"},
        {"checkLimituTPConnections", "limit_utp_rate"}, {"checkLimitTransportOverhead", "limit_tcp_overhead"},
        {"checkLimitLocalPeerRate", "limit_lan_peers"}, {"groupBoxSchedule", "scheduler_enabled"},
        {"comboBoxScheduleDays", "scheduler_days"}, {"checkDHT", "dht"}, {"checkPeX", "pex"}, {"checkLSD", "lsd"},
        {"comboEncryption", "encryption"}, {"checkAnonymousMode", "anonymous_mode"},
        {"spinBoxMaxActiveCheckingTorrents", "max_active_checking_torrents"}, {"checkEnableAddTrackers", "add_trackers_enabled"},
        {"textTrackers", "add_trackers"}, {"checkAddTrackersFromURL", "add_trackers_from_url_enabled"}, {"textTrackersURL", "add_trackers_url"},
        {"checkRSSEnable", "rss_processing_enabled"}, {"spinRSSRefreshInterval", "rss_refresh_interval"},
        {"spinRSSFetchDelay", "rss_fetch_delay"}, {"spinRSSMaxArticlesPerFeed", "rss_max_articles_per_feed"},
        {"checkRSSAutoDownloaderEnable", "rss_auto_downloading_enabled"},
        {"groupMailNotification", "mail_notification_enabled"}, {"senderEmailTxt", "mail_notification_sender"},
        {"lineEditDestEmail", "mail_notification_email"}, {"lineEditSMTPServer", "mail_notification_smtp"},
        {"groupMailNotifAuth", "mail_notification_auth_enabled"}, {"mailNotifUsername", "mail_notification_username"},
        {"mailNotifPassword", "mail_notification_password"},
        {"textWebUIAddress", "web_ui_address"}, {"spinWebUIPort", "web_ui_port"},
        {"checkWebUIUPnP", "web_ui_upnp"}, {"checkWebUIHttps", "use_https"},
        {"textWebUIHttpsCert", "web_ui_https_cert_path"}, {"textWebUIHttpsKey", "web_ui_https_key_path"},
        {"textWebUIUsername", "web_ui_username"}, {"textWebUIPassword", "web_ui_password"},
        {"checkBypassLocalAuth", "bypass_local_auth"}, {"checkBypassAuthSubnetWhitelist", "bypass_auth_subnet_whitelist_enabled"},
        {"spinBanCounter", "web_ui_max_auth_fail_count"}, {"spinBanDuration", "web_ui_ban_duration"},
        {"spinSessionTimeout", "web_ui_session_timeout"}, {"spinBoxWebUISessionsCountLimit", "web_ui_sessions_count_limit"},
        {"groupAltWebUI", "alternative_webui_enabled"}, {"textWebUIRootFolder", "alternative_webui_path"},
        {"checkClickjacking", "web_ui_clickjacking_protection_enabled"}, {"checkCSRFProtection", "web_ui_csrf_protection_enabled"},
        {"checkSecureCookie", "web_ui_secure_cookie_enabled"}, {"groupHostHeaderValidation", "web_ui_host_header_validation_enabled"},
        {"textServerDomains", "web_ui_domain_list"}, {"groupWebUIAddCustomHTTPHeaders", "web_ui_use_custom_http_headers_enabled"},
        {"textWebUICustomHTTPHeaders", "web_ui_custom_http_headers"}, {"groupEnableReverseProxySupport", "web_ui_reverse_proxy_enabled"},
        {"textTrustedReverseProxiesList", "web_ui_reverse_proxies_list"}
    };
    for (const auto &[name, key] : direct)
        bind(QString::fromLatin1(name), QString::fromLatin1(key));
    bindListButton(u"banListButton"_s, u"banned_IPs"_s, tr("Enter one IP address per line."));
    bindListButton(u"IPSubnetWhitelistButton"_s, u"bypass_auth_subnet_whitelist"_s,
        tr("Enter one subnet per line, for example 192.0.2.0/24."));
    if (auto *reloadFilter = m_owner->findChild<QToolButton *>(u"IpFilterRefreshBtn"_s))
    {
        reloadFilter->setEnabled(false);
        reloadFilter->setToolTip(tr("Reloading an unchanged IP filter file requires access to qBittorrent on the server."));
    }
    if (auto *group = m_owner->findChild<QGroupBox *>(u"checkWebUI"_s)) group->setCheckable(false);
    const std::pair<QString, QStringList> numericChoices[] {
        {u"comboProtocol"_s, {tr("TCP and µTP"), tr("TCP"), tr("µTP")}},
        {u"comboEncryption"_s, {tr("Prefer encryption"), tr("Require encryption"), tr("Disable encryption")}},
        {u"comboBoxScheduleDays"_s, {tr("Every day"), tr("Weekdays"), tr("Weekends"), tr("Monday"), tr("Tuesday"),
            tr("Wednesday"), tr("Thursday"), tr("Friday"), tr("Saturday"), tr("Sunday")}},
        {u"comboSavingMode"_s, {tr("Manual"), tr("Automatic")}},
        {u"comboTorrentCategoryChanged"_s, {tr("Relocate torrent"), tr("Switch to manual mode")}},
        {u"comboCategoryChanged"_s, {tr("Relocate torrent"), tr("Switch to manual mode")}},
        {u"comboCategoryDefaultPathChanged"_s, {tr("Relocate torrent"), tr("Switch to manual mode")}}
    };
    for (const auto &[name, labels] : numericChoices)
        if (auto *combo = m_owner->findChild<QComboBox *>(name)) { combo->clear(); combo->addItems(labels); }
    bind(u"comboTorrentCategoryChanged"_s, u"torrent_changed_tmm_enabled"_s, {}, true);
    bind(u"comboCategoryChanged"_s, u"category_changed_tmm_enabled"_s, {}, true);
    bind(u"comboCategoryDefaultPathChanged"_s, u"save_path_changed_tmm_enabled"_s, {}, true);
    bind(u"comboProxyType"_s, u"proxy_type"_s, {u"None"_s, u"SOCKS4"_s, u"SOCKS5"_s, u"HTTP"_s});
    bind(u"comboSMTPEncryption"_s, u"mail_notification_encryption_type"_s, {u"None"_s, u"STARTTLS"_s, u"SMTPS"_s});
    bind(u"contentLayoutComboBox"_s, u"torrent_content_layout"_s, {u"Original"_s, u"Subfolder"_s, u"NoSubfolder"_s});
    bind(u"stopConditionComboBox"_s, u"torrent_stop_condition"_s, {u"None"_s, u"MetadataReceived"_s, u"FilesChecked"_s});
    bind(u"checkAddToQueueTop"_s, u"add_to_top_of_queue"_s);
    bind(u"checkAddStopped"_s, u"add_stopped_enabled"_s);
    bind(u"checkMergeTrackers"_s, u"merge_trackers"_s);
    bind(u"timeEditScheduleFrom"_s, u"schedule_from_hour"_s);
    bind(u"timeEditScheduleTo"_s, u"schedule_to_hour"_s);
    for (auto &binding : m_bindings)
    {
        if (binding.key == u"schedule_from_hour") binding.minuteKey = u"schedule_from_min"_s;
        if (binding.key == u"schedule_to_hour") binding.minuteKey = u"schedule_to_min"_s;
    }
    m_loading = false;
    m_watchedView = m_owner->findChild<QTreeView *>(u"scanFoldersView"_s);
    if (m_watchedView)
    {
        m_watchedModel = new QStandardItemModel(this);
        m_watchedModel->setHorizontalHeaderLabels({tr("Watched folder on server"), tr("Save destination")});
        m_watchedView->setModel(m_watchedModel);
        m_watchedView->header()->setSectionResizeMode(QHeaderView::Stretch);
        m_watchedView->setEditTriggers(QAbstractItemView::NoEditTriggers);
        for (const auto &name : {u"addWatchedFolderButton"_s, u"editWatchedFolderButton"_s, u"removeWatchedFolderButton"_s})
            m_watchButtons.append(m_owner->findChild<QPushButton *>(name));
        if (m_watchButtons[0]) connect(m_watchButtons[0], &QPushButton::clicked, this, [this] { editWatchedFolder(false); });
        if (m_watchButtons[1]) connect(m_watchButtons[1], &QPushButton::clicked, this, [this] { editWatchedFolder(true); });
        if (m_watchButtons[2]) connect(m_watchButtons[2], &QPushButton::clicked, this, [this]
        {
            if (!m_watchButtons[2]->isEnabled()) return;
            const QString path = m_watchedView->currentIndex().siblingAtColumn(0).data().toString();
            if (!path.isEmpty()) { m_watchedFolders.remove(path); rebuildWatchedFolders(); m_changed(); }
        });
    }
    m_apiKey = m_owner->findChild<QLineEdit *>(u"textWebUIAPIKey"_s);
    for (const auto &name : {u"btnWebUIAPIKeyRotate"_s, u"btnWebUIAPIKeyDelete"_s, u"btnWebUIAPIKeyCopy"_s})
        m_keyButtons.append(m_owner->findChild<QPushButton *>(name));
    if (m_apiKey) { m_apiKey->setReadOnly(true); m_apiKey->setEchoMode(QLineEdit::Password); }
    if (m_keyButtons[2]) connect(m_keyButtons[2], &QPushButton::clicked, this, [this]
    { if (m_apiKey && !m_apiKey->text().isEmpty()) QApplication::clipboard()->setText(m_apiKey->text()); });
    if (m_keyButtons[0]) connect(m_keyButtons[0], &QPushButton::clicked, this, [this]
    {
        if (!m_keyButtons[0]->isEnabled()) return;
        if (QMessageBox::question(m_owner, tr("Generate server API key"), tr("Replace the server API key? Clients using its previous key will need the new key.")) != QMessageBox::Yes
            || !m_keyButtons[0]->isEnabled()) return;
        m_keyRequest = m_connection->postResource(Operation::RotateAPIKey);
        m_changed();
    });
    if (m_keyButtons[1]) connect(m_keyButtons[1], &QPushButton::clicked, this, [this]
    {
        if (!m_keyButtons[1]->isEnabled()) return;
        if (QMessageBox::question(m_owner, tr("Delete server API key"), tr("Delete the server API key? Clients using it will need to sign in again.")) != QMessageBox::Yes
            || !m_keyButtons[1]->isEnabled()) return;
        m_keyDeletion = m_connection->submit(Operation::DeleteAPIKey, {});
        m_changed();
    });
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (!m_keyRequest || id != m_keyRequest) return;
        m_keyRequest = 0;
        const auto key = value.toObject().value(u"apiKey"_s);
        if (m_apiKey && key.isString() && !key.toString().isEmpty()) m_apiKey->setText(key.toString());
        if (m_apiKey) m_apiKey->setToolTip(tr("Reconnect with the new key to verify access."));
        m_changed();
    });
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    { if (m_keyDeletion && id == m_keyDeletion) { m_keyDeletion = 0; if (m_apiKey) m_apiKey->clear(); m_changed(); } });
    const auto failed = [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if ((!m_keyRequest || id != m_keyRequest) && (!m_keyDeletion || id != m_keyDeletion)) return;
        m_keyRequest = m_keyDeletion = 0;
        if (m_apiKey) m_apiKey->setToolTip(message);
        m_changed();
    };
    connect(connection, &Connection::resourceFailed, this, failed);
    connect(connection, &Connection::commandFailed, this, failed);
    connect(connection, &Connection::sessionReset, this, [this] { m_keyRequest = m_keyDeletion = 0; if (m_apiKey) m_apiKey->clear(); });
    m_testEmail = m_owner->findChild<QPushButton *>(u"sendTestEmail"_s);
    if (m_testEmail)
    {
        connect(m_testEmail, &QPushButton::clicked, this, [this]
        {
            if (!m_testEmail->isEnabled() || m_emailRequest)
                return;
            m_emailRequest = m_connection->submit(Operation::SendTestEmail, {});
            m_changed();
        });
    }
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_emailRequest || (id != m_emailRequest))
            return;
        m_emailRequest = 0;
        m_changed();
        QMessageBox::information(m_owner, tr("Send test email"),
            tr("The server attempted to send a test email. Check your inbox or the server execution log."));
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &)
    {
        if (!m_emailRequest || (id != m_emailRequest))
            return;
        m_emailRequest = 0;
        m_changed();
        QMessageBox::warning(m_owner, tr("Send test email"), tr("Could not request a test email from the server."));
    });
    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state == Connection::State::Connected)
            return;
        m_emailRequest = m_interfaceRequest = m_addressRequest = 0;
    });
    connect(connection, &Connection::sessionReset, this, [this]
    {
        m_emailRequest = m_interfaceRequest = m_addressRequest = 0;
    });
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (m_interfaceRequest && (id == m_interfaceRequest))
        {
            m_interfaceRequest = 0;
            if (!m_networkInterface || !value.isArray())
                return;
            const QString selected = interfaceValue(*m_networkInterface);
            const QSignalBlocker blocker(m_networkInterface);
            while (m_networkInterface->count() > 1)
                m_networkInterface->removeItem(1);
            for (const auto &item : value.toArray())
            {
                const auto interface = item.toObject();
                const QString name = interface.value(u"name"_s).toString();
                const QString identifier = interface.value(u"value"_s).toString();
                if (!identifier.isEmpty() && (m_networkInterface->findData(identifier) < 0))
                    m_networkInterface->addItem(name.isEmpty() ? identifier : name, identifier);
            }
            const bool isSaved = selected == m_baseline.value(u"current_network_interface"_s).toString();
            selectInterfaceValue(*m_networkInterface, selected,
                isSaved ? m_baseline.value(u"current_interface_name"_s).toString() : QString());
        }
        if (m_addressRequest && (id == m_addressRequest))
        {
            m_addressRequest = 0;
            if (!m_networkAddress || !value.isArray()
                || (m_networkInterface && (m_requestedInterface != interfaceValue(*m_networkInterface))))
                return;
            const QString selected = interfaceValue(*m_networkAddress);
            const QSignalBlocker blocker(m_networkAddress);
            while (m_networkAddress->count() > 3)
                m_networkAddress->removeItem(3);
            for (const auto &item : value.toArray())
            {
                const QString address = item.toString();
                if (!address.isEmpty() && (m_networkAddress->findData(address) < 0))
                    m_networkAddress->addItem(address, address);
            }
            selectInterfaceValue(*m_networkAddress, selected);
        }
    });
    connect(connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &)
    {
        if (m_interfaceRequest && (id == m_interfaceRequest))
            m_interfaceRequest = 0;
        if (m_addressRequest && (id == m_addressRequest))
            m_addressRequest = 0;
    });
    QSet<QWidget *> managed;
    for (const auto &binding : m_bindings) { managed.insert(binding.control); managed.insert(binding.widget); }
    for (const auto &button : m_watchButtons) managed.insert(button);
    for (const auto &button : m_keyButtons) managed.insert(button);
    managed.insert(m_apiKey);
    managed.insert(m_testEmail);
    const QStringList existingControls {u"checkEnableQueueing"_s, u"spinMaxActiveDownloads"_s, u"spinMaxActiveUploads"_s,
        u"spinMaxActiveTorrents"_s, u"checkIgnoreSlowTorrentsForQueueing"_s, u"spinDownloadRateForSlowTorrents"_s,
        u"spinUploadRateForSlowTorrents"_s, u"spinSlowTorrentsInactivityTimer"_s, u"checkMaxConnections"_s,
        u"spinMaxConnec"_s, u"checkMaxConnectionsPerTorrent"_s, u"spinMaxConnecPerTorrent"_s,
        u"checkMaxUploads"_s, u"spinMaxUploads"_s, u"checkMaxUploadsPerTorrent"_s, u"spinMaxUploadsPerTorrent"_s,
        u"spinUploadLimit"_s, u"spinDownloadLimit"_s, u"spinUploadLimitAlt"_s, u"spinDownloadLimitAlt"_s,
        u"checkWebUI"_s};
    if (auto *pages = m_owner->findChild<QStackedWidget *>(u"tabOption"_s))
        for (int page = 0; page < pages->count(); ++page)
        {
            const QString pageName = pages->widget(page)->objectName();
            // Local client pages own no server preference bindings.
            if ((pageName == u"tabAppearancePage"_s) || (pageName == u"tabBehaviorPage"_s))
                continue;
            for (auto *widget : pages->widget(page)->findChildren<QWidget *>())
            {
                if (managed.contains(widget) || existingControls.contains(widget->objectName()) || widget->objectName().startsWith(u"sharing")) continue;
                bool managedParent = false;
                for (auto *parent = widget->parentWidget(); parent; parent = parent->parentWidget())
                    if ((managed.contains(parent) || existingControls.contains(parent->objectName()))
                        && (qobject_cast<QAbstractSpinBox *>(parent) || qobject_cast<QComboBox *>(parent)))
                    { managedParent = true; break; }
                if (managedParent) continue;
                const auto *group = qobject_cast<QGroupBox *>(widget);
                if (qobject_cast<QLineEdit *>(widget) || qobject_cast<QComboBox *>(widget) || qobject_cast<QSpinBox *>(widget)
                    || qobject_cast<QCheckBox *>(widget) || qobject_cast<QPlainTextEdit *>(widget) || qobject_cast<QPushButton *>(widget)
                    || (group && group->isCheckable()))
                {
                    widget->setEnabled(false);
                    widget->setToolTip(tr("This setting is unavailable on this server."));
                }
            }
        }
}

void Remote::ServerPreferencesEditor::rebuildWatchedFolders()
{
    if (!m_watchedModel) return;
    m_watchedModel->removeRows(0, m_watchedModel->rowCount());
    for (auto it = m_watchedFolders.cbegin(); it != m_watchedFolders.cend(); ++it)
    {
        const QString destination = it.value().isString() ? it.value().toString()
            : it.value().toInt() == 0 ? tr("Watched folder") : tr("Server default");
        m_watchedModel->appendRow({new QStandardItem(it.key()), new QStandardItem(destination)});
    }
}

void Remote::ServerPreferencesEditor::editWatchedFolder(const bool existing)
{
    if (!m_watchedView || m_watchButtons.isEmpty() || !m_watchButtons[0]->isEnabled()) return;
    const QString original = existing ? m_watchedView->currentIndex().siblingAtColumn(0).data().toString() : QString();
    if (existing && !m_watchedFolders.contains(original)) return;
    QDialog dialog(m_owner);
    dialog.setWindowTitle(existing ? tr("Edit watched server folder") : tr("Add watched server folder"));
    auto *layout = new QFormLayout(&dialog);
    auto *path = new QLineEdit(original, &dialog);
    auto *mode = new QComboBox(&dialog);
    mode->addItems({tr("Watched folder"), tr("Server default"), tr("Custom save path")});
    const auto destination = m_watchedFolders.value(original);
    mode->setCurrentIndex(destination.isString() ? 2 : destination.toInt());
    auto *save = new QLineEdit(destination.toString(), &dialog);
    layout->addRow(tr("Watched path on server:"), path);
    layout->addRow(tr("Save destination:"), mode);
    layout->addRow(tr("Custom server save path:"), save);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(m_connection, &Connection::sessionReset, &dialog, &QDialog::reject);
    connect(mode, &QComboBox::currentIndexChanged, &dialog, [mode, save] { save->setEnabled(mode->currentIndex() == 2); });
    save->setEnabled(mode->currentIndex() == 2);
    if (dialog.exec() != QDialog::Accepted || !m_watchButtons[0]->isEnabled()) return;
    const QString newPath = path->text().trimmed();
    if (newPath != original && m_watchedFolders.contains(newPath)) return;
    auto folders = m_watchedFolders;
    if (existing) folders.remove(original);
    folders.insert(newPath, mode->currentIndex() == 2 ? QJsonValue(save->text().trimmed()) : QJsonValue(mode->currentIndex()));
    if (!validServerPreference(u"scan_dirs"_s, folders))
    { QMessageBox::warning(m_owner, tr("Invalid server path"), tr("Enter absolute watched and save paths on the server.")); return; }
    m_watchedFolders = folders; rebuildWatchedFolders(); m_changed();
}

void Remote::ServerPreferencesEditor::bind(const QString &name, const QString &key, const QStringList &strings, const bool inverted)
{
    QWidget *control = m_owner->findChild<QWidget *>(name);
    if (!control) return;
    QWidget *widget = control;
    if (auto *path = control->findChild<QLineEdit *>(u"remotePathValue"_s, Qt::FindDirectChildrenOnly))
    {
        static_cast<OptionsPathPlaceholder *>(control)->bindConnection(m_connection);
        widget = path;
    }
    if (auto *combo = qobject_cast<QComboBox *>(widget); combo && !strings.isEmpty())
    {
        combo->clear();
        for (const auto &text : strings)
        {
            const QString label = key == u"torrent_content_layout" ? contentLayoutText(text)
                : key == u"torrent_stop_condition" ? stopConditionText(text)
                : text == u"None" ? tr("None") : text;
            combo->addItem(label, text);
        }
    }
    m_bindings.append({key, widget, control, strings, {}, inverted});
    observe(widget);
}

void Remote::ServerPreferencesEditor::observe(QWidget *widget)
{
    const auto changed = [this] { if (!m_loading) m_changed(); };
    if (auto *edit = qobject_cast<QLineEdit *>(widget)) connect(edit, &QLineEdit::textChanged, this, changed);
    else if (auto *edit = qobject_cast<QPlainTextEdit *>(widget)) connect(edit, &QPlainTextEdit::textChanged, this, changed);
    else if (auto *check = qobject_cast<QCheckBox *>(widget)) connect(check, &QCheckBox::toggled, this, changed);
    else if (auto *group = qobject_cast<QGroupBox *>(widget)) connect(group, &QGroupBox::toggled, this, changed);
    else if (auto *spin = qobject_cast<QSpinBox *>(widget)) connect(spin, &QSpinBox::valueChanged, this, changed);
    else if (auto *combo = qobject_cast<QComboBox *>(widget))
    {
        connect(combo, &QComboBox::currentIndexChanged, this, changed);
        if (combo->isEditable())
            connect(combo, &QComboBox::editTextChanged, this, changed);
    }
    else if (auto *time = qobject_cast<QTimeEdit *>(widget)) connect(time, &QTimeEdit::timeChanged, this, changed);
}

void Remote::ServerPreferencesEditor::bindListButton(const QString &name, const QString &key, const QString &instructions)
{
    auto *button = m_owner->findChild<QPushButton *>(name);
    if (!button)
        return;
    auto *draft = new QPlainTextEdit(m_owner);
    draft->hide();
    m_bindings.append({key, draft, button, {}, {}, false});
    observe(draft);
    connect(button, &QPushButton::clicked, this, [this, button, draft, instructions]
    {
        bool accepted = false;
        const QString title = QString(button->text()).remove(u'&').remove(u"..."_s);
        const QString text = QInputDialog::getMultiLineText(m_owner, title, instructions, draft->toPlainText(), &accepted);
        if (accepted && button->isEnabled())
            draft->setPlainText(text);
    });
}

void Remote::ServerPreferencesEditor::requestInterfaceAddresses()
{
    if (m_loading || !m_networkInterface || !m_networkAddress)
        return;
    const QString selected = interfaceValue(*m_networkInterface);
    if (selected == m_requestedInterface)
        return;
    m_requestedInterface = selected;
    m_addressRequest = 0;
    {
        const QSignalBlocker blocker(m_networkAddress);
        while (m_networkAddress->count() > 3)
            m_networkAddress->removeItem(3);
        const bool isSaved = selected == m_baseline.value(u"current_network_interface"_s).toString();
        selectInterfaceValue(*m_networkAddress, isSaved ? m_baseline.value(u"current_interface_address"_s).toString() : QString());
    }
    if ((m_connection->state() == Connection::State::Connected)
        && m_connection->profile() && m_connection->profile()->endpoint(Operation::NetworkInterfaceAddressList))
        m_addressRequest = m_connection->readResource(Operation::NetworkInterfaceAddressList, {{u"iface"_s, selected}});
    m_changed();
}

QJsonValue Remote::ServerPreferencesEditor::value(const Binding &binding) const
{
    if (!binding.widget) return QJsonValue::Undefined;
    const auto original = m_baseline.value(binding.key);
    if (auto *check = qobject_cast<QCheckBox *>(binding.widget)) return check->isChecked();
    if (auto *group = qobject_cast<QGroupBox *>(binding.widget)) return group->isChecked();
    if (auto *spin = qobject_cast<QSpinBox *>(binding.widget)) return spin->value();
    if (auto *time = qobject_cast<QTimeEdit *>(binding.widget)) return time->time().hour();
    if (auto *combo = qobject_cast<QComboBox *>(binding.widget))
    {
        if (combo->property("serverInterface").toBool())
            return interfaceValue(*combo);
        if (combo->property("serverEnum").toBool())
            return QJsonValue::fromVariant(combo->currentData());
        if (!binding.strings.isEmpty())
        {
            if (original.isDouble() && binding.key == u"proxy_type")
            {
                const int mapped[] {0, 5, 2, 1};
                int result = mapped[combo->currentIndex()];
                const auto *auth = m_owner->findChild<QCheckBox *>(u"checkProxyAuth"_s);
                if (auth && auth->isChecked() && (result == 1 || result == 2)) result += 2;
                return result;
            }
            if (original.isDouble() && binding.key == u"mail_notification_encryption_type") return combo->currentIndex();
            return combo->currentData().toString();
        }
        if (original.isBool()) return binding.inverted ? combo->currentIndex() == 0 : combo->currentIndex() != 0;
        return combo->currentIndex();
    }
    QString text;
    if (auto *edit = qobject_cast<QLineEdit *>(binding.widget)) text = edit->text();
    else if (auto *edit = qobject_cast<QPlainTextEdit *>(binding.widget)) text = edit->toPlainText();
    else return QJsonValue::Undefined;
    if (original.isDouble())
    {
        bool ok = false;
        const double number = text.toDouble(&ok);
        return ok ? QJsonValue(number) : QJsonValue(QJsonValue::Undefined);
    }
    if (original.isObject() || original.isArray())
    {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(text.toUtf8(), &error);
        if (error.error != QJsonParseError::NoError) return QJsonValue::Undefined;
        return document.isObject() ? QJsonValue(document.object()) : QJsonValue(document.array());
    }
    return text;
}

bool Remote::ServerPreferencesEditor::showValue(const Binding &binding, const QJsonValue &current)
{
    if (!binding.widget || !validServerPreference(binding.key, current)) return false;
    if (auto *check = qobject_cast<QCheckBox *>(binding.widget)) { if (!current.isBool()) return false; check->setChecked(current.toBool()); }
    else if (auto *group = qobject_cast<QGroupBox *>(binding.widget)) { if (!current.isBool() || !group->isCheckable()) return false; group->setChecked(current.toBool()); }
    else if (auto *spin = qobject_cast<QSpinBox *>(binding.widget))
    {
        if (!current.isDouble() || current.toDouble() < spin->minimum() || current.toDouble() > spin->maximum()) return false;
        spin->setValue(current.toInt());
    }
    else if (auto *time = qobject_cast<QTimeEdit *>(binding.widget))
    {
        const auto minute = m_baseline.value(binding.minuteKey);
        if (!minute.isDouble() || !validServerPreference(binding.minuteKey, minute)) return false;
        time->setTime(QTime(current.toInt(), minute.toInt()));
    }
    else if (auto *combo = qobject_cast<QComboBox *>(binding.widget))
    {
        int index = -1;
        if (!binding.strings.isEmpty())
        {
            if (current.isDouble() && binding.key == u"proxy_type")
            {
                const int proxy = current.toInt();
                index = proxy == -1 || proxy == 0 ? 0 : proxy == 5 ? 1 : proxy == 2 || proxy == 4 ? 2 : proxy == 1 || proxy == 3 ? 3 : -1;
            }
            else if (current.isDouble() && binding.key == u"mail_notification_encryption_type") index = current.toInt();
            else index = binding.strings.indexOf(current.toString());
        }
        else if (current.isBool()) index = (binding.inverted ? !current.toBool() : current.toBool()) ? 1 : 0;
        else if (current.isDouble()) index = current.toInt();
        if (index < 0 || index >= combo->count()) return false;
        combo->setCurrentIndex(index);
    }
    else if (auto *edit = qobject_cast<QLineEdit *>(binding.widget)) { if (!current.isString()) return false; edit->setText(current.toString()); }
    else if (auto *edit = qobject_cast<QPlainTextEdit *>(binding.widget)) { if (!current.isString()) return false; edit->setPlainText(current.toString()); }
    else return false;
    return true;
}

QWidget *Remote::ServerPreferencesEditor::makeEditor(const QString &key, const QJsonValue &current)
{
    QWidget *widget = nullptr;
    QStringList choices;
    QVariantList values;
    if (key == u"locale" && current.isString())
    {
        // Language IDs from the qBittorrent 5.3.0 WebUI translation resources.
        const auto codes = u"ar az@latin be bg bs ca cs da de el en en_AU en_GB eo es et eu fa fi fr gl he hi_IN hr hu "
            "hy id is it ja ka kk ko lt ltg lv_LV mn_MN ms_MY nb ne_NP nl oc pl pt_BR pt_PT ro ru sk sl sq sr sr@latin "
            "sv th tr uk uz@Latn vi zh_CN zh_HK zh_TW"_s.split(u' ');
        for (const QString &code : codes)
        {
            const QString language = QLocale(code.section(u'@', 0, 0)).nativeLanguageName();
            choices.append(language.isEmpty() ? code : u"%1 (%2)"_s.arg(language, code));
            values.append(code);
        }
    }
    else if (key == u"disk_io_type")
        choices = {tr("Default"), tr("Memory mapped files"), tr("POSIX-compliant"), tr("Simple pread/pwrite")};
    else if (key == u"disk_io_read_mode")
        choices = {tr("Disable OS cache"), tr("Enable OS cache")};
    else if (key == u"disk_io_write_mode")
    {
        choices = {tr("Disable OS cache"), tr("Enable OS cache")};
        if (m_libtorrent2 || current.toInt(-1) == 2)
            choices.append(tr("Write-through"));
    }
    else if (key == u"upload_slots_behavior")
        choices = {tr("Fixed slots"), tr("Upload rate based")};
    else if (key == u"upload_choking_algorithm")
        choices = {tr("Round-robin"), tr("Fastest upload"), tr("Anti-leech")};
    else if (key == u"utp_tcp_mixed_mode")
        choices = {tr("Prefer TCP"), tr("Peer proportional (throttles TCP)")};
    else if (key == u"file_log_age_type")
        choices = {tr("Days"), tr("Months"), tr("Years")};
    else if (key == u"auto_delete_mode")
        choices = {tr("Never"), tr("After successful addition"), tr("After any addition attempt")};
    else if (key == u"dyndns_service")
    {
        choices = {tr("None"), u"DynDNS"_s, u"No-IP"_s};
        values = {-1, 0, 1};
    }
    else if (key == u"resume_data_storage_type")
    {
        choices = {tr("Fastresume files"), tr("SQLite database (experimental)")};
        values = {u"Legacy"_s, u"SQLite"_s};
    }
    if (key == u"disk_io_type" && (m_libtorrent21 || current.toInt(-1) == 4))
        choices.append(tr("Pread/pwrite"));
    if (!choices.isEmpty())
    {
        auto *combo = new QComboBox(m_table);
        combo->setProperty("serverEnum", true);
        for (int i = 0; i < choices.size(); ++i)
            combo->addItem(choices.at(i), values.isEmpty() ? QVariant(i) : values.at(i));
        const int index = combo->findData(current.toVariant());
        if (index < 0)
            combo->addItem(tr("Unknown server value: %1").arg(current.toVariant().toString()), current.toVariant());
        combo->setCurrentIndex(index < 0 ? combo->count() - 1 : index);
        if (key == u"locale")
            combo->setToolTip(tr("Changes the interface language on the connected qBittorrent server."));
        widget = combo;
    }
    else if (current.isString() && (key == u"current_network_interface" || key == u"current_interface_address"))
    {
        auto *combo = new QComboBox(m_table);
        combo->setProperty("serverInterface", true);
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        if (key == u"current_network_interface")
        {
            m_networkInterface = combo;
            combo->addItem(tr("Any interface"), QString());
            selectInterfaceValue(*combo, current.toString(), m_baseline.value(u"current_interface_name"_s).toString());
            connect(combo, &QComboBox::activated, this, &ServerPreferencesEditor::requestInterfaceAddresses);
            connect(combo->lineEdit(), &QLineEdit::editingFinished, this, &ServerPreferencesEditor::requestInterfaceAddresses);
        }
        else
        {
            m_networkAddress = combo;
            combo->addItem(tr("All addresses"), QString());
            combo->addItem(tr("All IPv4 addresses"), u"0.0.0.0"_s);
            combo->addItem(tr("All IPv6 addresses"), u"::"_s);
            selectInterfaceValue(*combo, current.toString());
        }
        combo->setToolTip(tr("Enter an interface or address on the server."));
        widget = combo;
    }
    else if (current.isDouble() && std::floor(current.toDouble()) == current.toDouble()
        && current.toDouble() >= (std::numeric_limits<int>::min)()
        && current.toDouble() <= (std::numeric_limits<int>::max)())
    {
        auto *spin = new QSpinBox(m_table);
        spin->setRange((std::numeric_limits<int>::min)(), (std::numeric_limits<int>::max)());
        spin->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
        spin->setValue(current.toInt());
        widget = spin;
    }
    else if (current.isBool())
    {
        auto *check = new QCheckBox(m_table);
        check->setChecked(current.toBool());
        if (key == u"store_search_jobs")
            m_searchHistory = check;
        else if (key == u"store_search_job_results")
            m_searchResults = check;
        widget = check;
    }
    else if (current.isArray() || current.isObject())
    {
        auto *edit = new QPlainTextEdit(m_table);
        const auto document = current.isObject() ? QJsonDocument(current.toObject()) : QJsonDocument(current.toArray());
        edit->setPlainText(QString::fromUtf8(document.toJson(QJsonDocument::Indented)));
        edit->setTabChangesFocus(true); widget = edit;
    }
    else
    {
        auto *edit = new QLineEdit(m_table);
        edit->setText(current.isString() ? current.toString() : QString::number(current.toDouble(), 'g', 17));
        if (key.contains(u"password")) edit->setEchoMode(QLineEdit::Password);
        widget = edit;
    }
    widget->setObjectName(u"serverPreference_"_s + key);
    observe(widget);
    return widget;
}

void Remote::ServerPreferencesEditor::display(const QJsonObject &preferences)
{
    m_loading = true;
    m_baseline = preferences;
    m_initial = {};
    m_extra.clear();
    m_searchHistory = m_searchResults = nullptr;
    m_networkInterface = m_networkAddress = nullptr;
    m_interfaceRequest = m_addressRequest = 0;
    m_table->setRowCount(0);
    QSet<QString> native;
    m_watchedFolders = preferences.value(u"scan_dirs"_s).toObject();
    rebuildWatchedFolders();
    if (m_watchedView && validServerPreference(u"scan_dirs"_s, preferences.value(u"scan_dirs"_s)))
    { native.insert(u"scan_dirs"_s); m_initial.insert(u"scan_dirs"_s, m_watchedFolders); }
    if (m_apiKey) m_apiKey->setText(preferences.value(u"web_ui_api_key"_s).toString());
    if (auto *readOnlyTrackers = m_owner->findChild<QPlainTextEdit *>(u"textTrackersFromURL"_s))
        readOnlyTrackers->setPlainText(preferences.value(u"add_trackers_url_list"_s).toString());
    for (const auto &binding : m_bindings)
    {
        if (showValue(binding, preferences.value(binding.key)))
        {
            m_initial.insert(binding.key, value(binding));
            native.insert(binding.key);
            if (!binding.minuteKey.isEmpty())
            {
                native.insert(binding.minuteKey);
                m_initial.insert(binding.minuteKey, preferences.value(binding.minuteKey));
            }
        }
        else if (binding.key == u"web_ui_password" && preferences.value(u"web_ui_username"_s).isString())
        {
            if (auto *edit = qobject_cast<QLineEdit *>(binding.widget))
            {
                edit->clear(); edit->setEchoMode(QLineEdit::Password);
                edit->setPlaceholderText(tr("Enter a new password to change it"));
                m_initial.insert(binding.key, QString()); native.insert(binding.key);
            }
        }
        if (binding.control)
        {
            const QString hint = m_initial.contains(binding.key) ? QString()
                : !preferences.contains(binding.key)
                    ? tr("qBittorrent %1 does not provide this option.").arg(
                        redactSensitiveInfo(m_connection->applicationVersion()))
                    : tr("The server did not return a usable value.");
            binding.control->setToolTip(hint);
            for (QLabel *label : m_owner->findChildren<QLabel *>())
            {
                if (label->buddy() == binding.widget)
                    label->setToolTip(hint);
            }
        }
    }
    const QStringList reserved {u"queueing_enabled"_s, u"max_active_downloads"_s, u"max_active_uploads"_s, u"max_active_torrents"_s,
        u"dont_count_slow_torrents"_s, u"slow_torrent_dl_rate_threshold"_s, u"slow_torrent_ul_rate_threshold"_s, u"slow_torrent_inactive_timer"_s,
        u"max_connec"_s, u"max_connec_per_torrent"_s, u"max_uploads"_s, u"max_uploads_per_torrent"_s,
        u"up_limit"_s, u"dl_limit"_s, u"alt_up_limit"_s, u"alt_dl_limit"_s, u"max_ratio"_s, u"max_ratio_enabled"_s,
        u"max_seeding_time"_s, u"max_seeding_time_enabled"_s, u"max_inactive_seeding_time"_s, u"max_inactive_seeding_time_enabled"_s,
        u"max_ratio_act"_s, u"share_limits_mode"_s};
    for (const auto &spec : serverPreferenceSpecs())
    {
        if (native.contains(spec.key) || reserved.contains(spec.key) || !preferences.contains(spec.key)) continue;
        const auto current = preferences.value(spec.key);
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto *label = new QTableWidgetItem(QCoreApplication::translate("ServerPreferences", spec.label.toUtf8().constData()));
        label->setFlags(label->flags() & ~Qt::ItemIsEditable);
        m_table->setItem(row, 0, label);
        QWidget *widget = makeEditor(spec.key, current);
        m_table->setCellWidget(row, 1, widget);
        if (current.isObject() || current.isArray()) m_table->setRowHeight(row, 130);
        Binding binding {spec.key, widget, widget, {}, {}, false};
        m_extra.append(binding);
        if (validServerPreference(spec.key, current)) m_initial.insert(spec.key, value(binding));
    }
    m_loading = false;
    m_requestedInterface = preferences.value(u"current_network_interface"_s).toString();
    if ((m_connection->state() == Connection::State::Connected) && m_connection->profile())
    {
        if (m_networkInterface && m_connection->profile()->endpoint(Operation::NetworkInterfaceList))
            m_interfaceRequest = m_connection->readResource(Operation::NetworkInterfaceList);
        if (m_networkAddress && m_connection->profile()->endpoint(Operation::NetworkInterfaceAddressList))
            m_addressRequest = m_connection->readResource(Operation::NetworkInterfaceAddressList, {{u"iface"_s, m_requestedInterface}});
    }
}

QJsonObject Remote::ServerPreferencesEditor::changedFields() const
{
    QJsonObject patch;
    if (m_initial.contains(u"scan_dirs"_s) && m_watchedFolders != m_initial.value(u"scan_dirs"_s).toObject())
        patch.insert(u"scan_dirs"_s, m_watchedFolders);
    for (const auto &binding : m_bindings + m_extra)
    {
        if (!m_initial.contains(binding.key)) continue;
        const auto current = value(binding);
        if (!current.isUndefined() && current != m_initial.value(binding.key)) patch.insert(binding.key, current);
        if (!binding.minuteKey.isEmpty())
        {
            if (auto *time = qobject_cast<QTimeEdit *>(binding.widget))
            {
                const int minute = time->time().minute();
                if (current != m_initial.value(binding.key) || minute != m_initial.value(binding.minuteKey).toInt())
                {
                    patch.insert(binding.key, current); patch.insert(binding.minuteKey, minute);
                }
            }
        }
    }
    if (m_baseline.value(u"proxy_type"_s).isDouble() && patch.contains(u"proxy_auth_enabled"_s))
        for (const auto &binding : m_bindings)
            if (binding.key == u"proxy_type" && m_initial.contains(binding.key)) patch.insert(binding.key, value(binding));
    return patch;
}

bool Remote::ServerPreferencesEditor::editsComplete() const
{
    if (m_initial.contains(u"scan_dirs"_s) && !validServerPreference(u"scan_dirs"_s, m_watchedFolders)) return false;
    for (const auto &binding : m_bindings + m_extra)
    {
        if (!m_initial.contains(binding.key)) continue;
        const auto current = value(binding);
        if (current == m_initial.value(binding.key)) continue;
        if (!validServerPreference(binding.key, current)) return false;
        if (binding.key == u"web_ui_password" && current.toString().size() < 6) return false;
    }
    return true;
}

void Remote::ServerPreferencesEditor::setWritable(const bool writable)
{
    for (const auto &binding : m_bindings + m_extra)
        if (binding.control) binding.control->setEnabled(writable && m_initial.contains(binding.key));
    for (const auto &button : m_watchButtons) if (button) button->setEnabled(writable && m_initial.contains(u"scan_dirs"_s));
    const bool keySupported = m_connection->profile() && m_connection->profile()->endpoint(Operation::RotateAPIKey);
    if (auto *group = m_owner->findChild<QGroupBox *>(u"groupWebUIAPIKey"_s)) group->setVisible(keySupported);
    for (const auto &button : m_keyButtons) if (button) button->setEnabled(writable && keySupported && !m_keyRequest && !m_keyDeletion);
    if (m_searchHistory && m_searchResults && !m_searchHistory->isChecked())
        m_searchResults->setEnabled(false);
    if (m_testEmail)
    {
        const bool supported = m_connection->profile() && m_connection->profile()->endpoint(Operation::SendTestEmail);
        const auto changes = changedFields();
        const auto keys = changes.keys();
        const bool mailEdited = std::any_of(keys.cbegin(), keys.cend(), [](const QString &key)
        {
            return key.startsWith(u"mail_notification_");
        });
        const bool canSend = m_baseline.value(u"mail_notification_enabled"_s).toBool() && !mailEdited;
        m_testEmail->setEnabled(writable && supported && canSend && !m_emailRequest);
        m_testEmail->setToolTip(supported
            ? tr("Apply the email notification settings first. The server sends the test using its saved settings.")
            : tr("This server does not support sending a test email."));
    }
}

bool Remote::ServerPreferencesEditor::hasEditableFields() const
{
    return !m_initial.isEmpty();
}

bool Remote::ServerPreferencesEditor::hasEditableFieldsWithin(const QWidget *container) const
{
    for (const auto &binding : m_bindings)
        if (binding.control && m_initial.contains(binding.key) && container->isAncestorOf(binding.control))
            return true;
    return false;
}
