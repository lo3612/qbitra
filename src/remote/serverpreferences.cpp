// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Writable fields verified against qBittorrent release-5.3.0 appcontroller.cpp.
#include "serverpreferences.h"

#include <cmath>

#include <QCoreApplication>
#include <QJsonObject>

using namespace Qt::Literals::StringLiterals;

const QList<Remote::ServerPreferenceSpec> &Remote::serverPreferenceSpecs()
{
    static const QList<ServerPreferenceSpec> specs {
        {u"scan_dirs"_s, u"Watched folders and save destinations"_s, QJsonValue::Object},
        {u"proxy_port"_s, u"Proxy port"_s, QJsonValue::Double},
        {u"web_ui_port"_s, u"Web UI port"_s, QJsonValue::Double},
        {u"schedule_from_hour"_s, u"Schedule start hour"_s, QJsonValue::Double},
        {u"schedule_from_min"_s, u"Schedule start minute"_s, QJsonValue::Double},
        {u"schedule_to_hour"_s, u"Schedule end hour"_s, QJsonValue::Double},
        {u"schedule_to_min"_s, u"Schedule end minute"_s, QJsonValue::Double},
        {u"locale"_s, QString::fromLatin1(QT_TRANSLATE_NOOP("ServerPreferences", "Server interface language")), QJsonValue::String},
        {u"store_search_jobs"_s, QString::fromLatin1(QT_TRANSLATE_NOOP("ServerPreferences", "Save search tabs on the server")), QJsonValue::Bool},
        {u"store_search_job_results"_s, QString::fromLatin1(QT_TRANSLATE_NOOP("ServerPreferences", "Also save search results on the server")), QJsonValue::Bool},
        {u"status_bar_external_ip"_s, u"Show external IP in server status bar"_s, QJsonValue::Bool},
        {u"performance_warning"_s, u"Performance Warning Enabled"_s, QJsonValue::Bool},
        {u"confirm_torrent_deletion"_s, u"Confirm Torrent Deletion"_s, QJsonValue::Bool},
        {u"file_log_enabled"_s, u"File Logger Enabled"_s, QJsonValue::Bool},
        {u"file_log_path"_s, u"File Logger Path"_s, QJsonValue::String},
        {u"file_log_backup_enabled"_s, u"File Logger Backup"_s, QJsonValue::Bool},
        {u"file_log_max_size"_s, u"File Logger Max Size"_s, QJsonValue::Double},
        {u"file_log_delete_old"_s, u"File Logger Delete Old"_s, QJsonValue::Bool},
        {u"file_log_age"_s, u"Log file retention period"_s, QJsonValue::Double},
        {u"file_log_age_type"_s, u"Log file retention unit"_s, QJsonValue::Double},
        {u"delete_torrent_content_files"_s, u"Delete downloaded files by default"_s, QJsonValue::Bool},
        {u"torrent_content_layout"_s, u"Torrent Content Layout"_s, QJsonValue::String},
        {u"add_to_top_of_queue"_s, u"Add Torrent To Queue Top"_s, QJsonValue::Bool},
        {u"add_stopped_enabled"_s, u"Add Torrent Stopped"_s, QJsonValue::Bool},
        {u"torrent_stop_condition"_s, u"Torrent Stop Condition"_s, QJsonValue::String},
        {u"merge_trackers"_s, u"Merge Trackers Enabled"_s, QJsonValue::Bool},
        {u"auto_delete_mode"_s, u"Torrent file auto-deletion mode"_s, QJsonValue::Double},
        {u"preallocate_all"_s, u"Preallocation Enabled"_s, QJsonValue::Bool},
        {u"incomplete_files_ext"_s, u"Append .!qB extension to incomplete files"_s, QJsonValue::Bool},
        {u"use_unwanted_folder"_s, u"Unwanted Folder Enabled"_s, QJsonValue::Bool},
        {u"auto_tmm_enabled"_s, u"Automatic torrent management by default"_s, QJsonValue::Bool},
        {u"torrent_changed_tmm_enabled"_s, u"Relocate torrent when category changes"_s, QJsonValue::Bool},
        {u"save_path_changed_tmm_enabled"_s, u"Relocate torrent when default save path changes"_s, QJsonValue::Bool},
        {u"category_changed_tmm_enabled"_s, u"Relocate torrent when category save path changes"_s, QJsonValue::Bool},
        {u"save_path"_s, u"Save Path"_s, QJsonValue::String},
        {u"temp_path_enabled"_s, u"Use a separate folder for incomplete downloads"_s, QJsonValue::Bool},
        {u"temp_path"_s, u"Download Path"_s, QJsonValue::String},
        {u"use_category_paths_in_manual_mode"_s, u"Use Category Paths In Manual Mode"_s, QJsonValue::Bool},
        {u"torrent_files_backup_enabled"_s, u"Torrent File Backup Enabled"_s, QJsonValue::Bool},
        {u"torrent_files_backup_dir"_s, u"Torrent Backup Directory"_s, QJsonValue::String},
        {u"torrent_files_finished_backup_dir_enabled"_s, u"Finished Torrent Backup Directory Enabled"_s, QJsonValue::Bool},
        {u"torrent_files_finished_backup_dir"_s, u"Finished Torrent Backup Directory"_s, QJsonValue::String},
        {u"remove_torrent_file_backup"_s, u"Remove Torrent File Backup"_s, QJsonValue::Bool},
        {u"excluded_file_names_enabled"_s, u"Excluded File Names Enabled"_s, QJsonValue::Bool},
        {u"excluded_file_names"_s, u"Excluded File Names"_s, QJsonValue::String},
        {u"mail_notification_enabled"_s, u"Mail Notification Enabled"_s, QJsonValue::Bool},
        {u"mail_notification_sender"_s, u"Mail Notification Sender"_s, QJsonValue::String},
        {u"mail_notification_email"_s, u"Mail Notification Email"_s, QJsonValue::String},
        {u"mail_notification_smtp"_s, u"Mail Notification SMTP"_s, QJsonValue::String},
        {u"mail_notification_encryption_type"_s, u"Mail Notification SMTP Encryption Type"_s, QJsonValue::String},
        {u"mail_notification_auth_enabled"_s, u"Mail Notification SMTP Auth"_s, QJsonValue::Bool},
        {u"mail_notification_username"_s, u"Mail Notification SMTP Username"_s, QJsonValue::String},
        {u"mail_notification_password"_s, u"Mail Notification SMTP Password"_s, QJsonValue::String},
        {u"autorun_on_torrent_added_enabled"_s, u"Auto Run On Torrent Added Enabled"_s, QJsonValue::Bool},
        {u"autorun_on_torrent_added_program"_s, u"Auto Run On Torrent Added Program"_s, QJsonValue::String},
        {u"autorun_enabled"_s, u"Auto Run On Torrent Finished Enabled"_s, QJsonValue::Bool},
        {u"autorun_program"_s, u"Auto Run On Torrent Finished Program"_s, QJsonValue::String},
        {u"listen_port"_s, u"Incoming connections port"_s, QJsonValue::Double},
        {u"ssl_enabled"_s, u"SSL Enabled"_s, QJsonValue::Bool},
        {u"ssl_listen_port"_s, u"SSL Port"_s, QJsonValue::Double},
        {u"upnp"_s, u"Use UPnP / NAT-PMP port forwarding"_s, QJsonValue::Bool},
        {u"max_connec"_s, u"Max Connections"_s, QJsonValue::Double},
        {u"max_connec_per_torrent"_s, u"Max Connections Per Torrent"_s, QJsonValue::Double},
        {u"max_uploads"_s, u"Max Uploads"_s, QJsonValue::Double},
        {u"max_uploads_per_torrent"_s, u"Max Uploads Per Torrent"_s, QJsonValue::Double},
        {u"i2p_enabled"_s, u"I2P Enabled"_s, QJsonValue::Bool},
        {u"i2p_address"_s, u"I2P Address"_s, QJsonValue::String},
        {u"i2p_port"_s, u"I2P Port"_s, QJsonValue::Double},
        {u"i2p_mixed_mode"_s, u"I2P Mixed Mode"_s, QJsonValue::Bool},
        {u"i2p_pex_enabled"_s, u"Enable I2P PeX"_s, QJsonValue::Bool},
        {u"i2p_inbound_quantity"_s, u"I2P Inbound Quantity"_s, QJsonValue::Double},
        {u"i2p_outbound_quantity"_s, u"I2P Outbound Quantity"_s, QJsonValue::Double},
        {u"i2p_inbound_length"_s, u"I2P Inbound Length"_s, QJsonValue::Double},
        {u"i2p_outbound_length"_s, u"I2P Outbound Length"_s, QJsonValue::Double},
        {u"i2p_inbound_length_variance"_s, u"I2P Inbound Length Variance"_s, QJsonValue::Double},
        {u"i2p_outbound_length_variance"_s, u"I2P Outbound Length Variance"_s, QJsonValue::Double},
        {u"proxy_type"_s, u"Proxy type"_s, QJsonValue::String},
        {u"proxy_ip"_s, u"Proxy host"_s, QJsonValue::String},
        {u"proxy_auth_enabled"_s, u"Proxy authentication"_s, QJsonValue::Bool},
        {u"proxy_username"_s, u"Proxy username"_s, QJsonValue::String},
        {u"proxy_password"_s, u"Proxy password"_s, QJsonValue::String},
        {u"proxy_hostname_lookup"_s, u"Resolve hostnames through proxy"_s, QJsonValue::Bool},
        {u"proxy_bittorrent"_s, u"Use Proxy For BT"_s, QJsonValue::Bool},
        {u"proxy_peer_connections"_s, u"Proxy Peer Connections Enabled"_s, QJsonValue::Bool},
        {u"proxy_rss"_s, u"Use Proxy For RSS"_s, QJsonValue::Bool},
        {u"proxy_misc"_s, u"Use Proxy For General Purposes"_s, QJsonValue::Bool},
        {u"ip_filter_enabled"_s, u"IP Filtering Enabled"_s, QJsonValue::Bool},
        {u"ip_filter_path"_s, u"IP Filter File"_s, QJsonValue::String},
        {u"ip_filter_trackers"_s, u"Apply IP filter to trackers"_s, QJsonValue::Bool},
        {u"banned_IPs"_s, u"Banned IPs"_s, QJsonValue::String},
        {u"dl_limit"_s, u"Global Download Speed Limit"_s, QJsonValue::Double},
        {u"up_limit"_s, u"Global Upload Speed Limit"_s, QJsonValue::Double},
        {u"alt_dl_limit"_s, u"Alt Global Download Speed Limit"_s, QJsonValue::Double},
        {u"alt_up_limit"_s, u"Alt Global Upload Speed Limit"_s, QJsonValue::Double},
        {u"bittorrent_protocol"_s, u"BitTorrent protocol"_s, QJsonValue::Double},
        {u"limit_utp_rate"_s, u"Limit µTP rate"_s, QJsonValue::Bool},
        {u"limit_tcp_overhead"_s, u"Include Overhead In Limits"_s, QJsonValue::Bool},
        {u"limit_lan_peers"_s, u"Apply rate limits to peers on LAN"_s, QJsonValue::Bool},
        {u"scheduler_enabled"_s, u"Bandwidth Scheduler Enabled"_s, QJsonValue::Bool},
        {u"scheduler_days"_s, u"Scheduler Days"_s, QJsonValue::Double},
        {u"dht"_s, u"DHT Enabled"_s, QJsonValue::Bool},
        {u"pex"_s, u"Enable PeX"_s, QJsonValue::Bool},
        {u"lsd"_s, u"LSD Enabled"_s, QJsonValue::Bool},
        {u"encryption"_s, u"Encryption"_s, QJsonValue::Double},
        {u"anonymous_mode"_s, u"Anonymous Mode Enabled"_s, QJsonValue::Bool},
        {u"max_active_checking_torrents"_s, u"Max Active Checking Torrents"_s, QJsonValue::Double},
        {u"queueing_enabled"_s, u"Queueing System Enabled"_s, QJsonValue::Bool},
        {u"max_active_downloads"_s, u"Max Active Downloads"_s, QJsonValue::Double},
        {u"max_active_torrents"_s, u"Max Active Torrents"_s, QJsonValue::Double},
        {u"max_active_uploads"_s, u"Max Active Uploads"_s, QJsonValue::Double},
        {u"dont_count_slow_torrents"_s, u"Ignore Slow Torrents For Queueing"_s, QJsonValue::Bool},
        {u"slow_torrent_dl_rate_threshold"_s, u"Download Rate For Slow Torrents"_s, QJsonValue::Double},
        {u"slow_torrent_ul_rate_threshold"_s, u"Upload Rate For Slow Torrents"_s, QJsonValue::Double},
        {u"slow_torrent_inactive_timer"_s, u"Slow Torrents Inactivity Timer"_s, QJsonValue::Double},
        {u"max_seeding_time"_s, u"Maximum seeding time (minutes)"_s, QJsonValue::Double},
        {u"max_inactive_seeding_time"_s, u"Maximum inactive seeding time (minutes)"_s, QJsonValue::Double},
        {u"share_limits_mode"_s, u"Share limit matching mode"_s, QJsonValue::String},
        {u"max_ratio_act"_s, u"Action when share limits are reached"_s, QJsonValue::Double},
        {u"add_trackers_enabled"_s, u"Add Trackers Enabled"_s, QJsonValue::Bool},
        {u"add_trackers"_s, u"Additional Trackers"_s, QJsonValue::String},
        {u"add_trackers_from_url_enabled"_s, u"Add Trackers From URL Enabled"_s, QJsonValue::Bool},
        {u"add_trackers_url"_s, u"Additional Trackers URL"_s, QJsonValue::String},
        {u"web_ui_domain_list"_s, u"Server Domains"_s, QJsonValue::String},
        {u"web_ui_address"_s, u"Web UI Address"_s, QJsonValue::String},
        {u"web_ui_upnp"_s, u"UPnP for Web UI port"_s, QJsonValue::Bool},
        {u"use_https"_s, u"Web UI HTTPS Enabled"_s, QJsonValue::Bool},
        {u"web_ui_https_cert_path"_s, u"Web UI HTTPS Certificate Path"_s, QJsonValue::String},
        {u"web_ui_https_key_path"_s, u"Web UI HTTPS Key Path"_s, QJsonValue::String},
        {u"web_ui_username"_s, u"Web UI Username"_s, QJsonValue::String},
        {u"web_ui_password"_s, u"Web UI Password"_s, QJsonValue::String},
        {u"bypass_local_auth"_s, u"Bypass authentication for localhost"_s, QJsonValue::Bool},
        {u"bypass_auth_subnet_whitelist_enabled"_s, u"Bypass authentication for whitelisted subnets"_s, QJsonValue::Bool},
        {u"bypass_auth_subnet_whitelist"_s, u"Subnets that bypass authentication"_s, QJsonValue::String},
        {u"web_ui_max_auth_fail_count"_s, u"Web UI Max Auth Fail Count"_s, QJsonValue::Double},
        {u"web_ui_ban_duration"_s, u"Web UI Ban Duration"_s, QJsonValue::Double},
        {u"web_ui_session_timeout"_s, u"Web UI Session Timeout"_s, QJsonValue::Double},
        {u"web_ui_sessions_count_limit"_s, u"Web UI Sessions Count Limit"_s, QJsonValue::Double},
        {u"alternative_webui_enabled"_s, u"Alt Web UI Enabled"_s, QJsonValue::Bool},
        {u"alternative_webui_path"_s, u"Web UI Root Folder"_s, QJsonValue::String},
        {u"web_ui_clickjacking_protection_enabled"_s, u"Web UI Clickjacking Protection Enabled"_s, QJsonValue::Bool},
        {u"web_ui_csrf_protection_enabled"_s, u"Enable Web UI CSRF protection"_s, QJsonValue::Bool},
        {u"web_ui_secure_cookie_enabled"_s, u"Web UI Secure Cookie Enabled"_s, QJsonValue::Bool},
        {u"web_ui_host_header_validation_enabled"_s, u"Web UI Host Header Validation Enabled"_s, QJsonValue::Bool},
        {u"web_ui_use_custom_http_headers_enabled"_s, u"Web UI Custom HTTP Headers Enabled"_s, QJsonValue::Bool},
        {u"web_ui_custom_http_headers"_s, u"Web UI Custom HTTP Headers"_s, QJsonValue::String},
        {u"web_ui_reverse_proxy_enabled"_s, u"Web UI Reverse Proxy Support Enabled"_s, QJsonValue::Bool},
        {u"web_ui_reverse_proxies_list"_s, u"Web UI Trusted Reverse Proxies List"_s, QJsonValue::String},
        {u"dyndns_enabled"_s, u"Dynamic DNS Enabled"_s, QJsonValue::Bool},
        {u"dyndns_service"_s, u"Dynamic DNS Service"_s, QJsonValue::Double},
        {u"dyndns_username"_s, u"Dynamic DNS Username"_s, QJsonValue::String},
        {u"dyndns_password"_s, u"Dynamic DNS Password"_s, QJsonValue::String},
        {u"dyndns_domain"_s, u"Dynamic DNS domain name"_s, QJsonValue::String},
        {u"rss_refresh_interval"_s, u"RSS refresh interval (minutes)"_s, QJsonValue::Double},
        {u"rss_fetch_delay"_s, u"RSS request delay (seconds)"_s, QJsonValue::Double},
        {u"rss_max_articles_per_feed"_s, u"Maximum articles per RSS feed"_s, QJsonValue::Double},
        {u"rss_processing_enabled"_s, u"Enable RSS fetching"_s, QJsonValue::Bool},
        {u"rss_auto_downloading_enabled"_s, u"Enable RSS automatic downloading"_s, QJsonValue::Bool},
        {u"rss_download_repack_proper_episodes"_s, u"Download Repacks"_s, QJsonValue::Bool},
        {u"rss_smart_episode_filters"_s, u"Smart Episode Filters"_s, QJsonValue::String},
        {u"resume_data_storage_type"_s, u"Resume Data Storage Type"_s, QJsonValue::String},
        {u"torrent_content_remove_option"_s, u"Torrent Content Remove Option"_s, QJsonValue::String},
        {u"memory_working_set_limit"_s, u"Memory Working Set Limit"_s, QJsonValue::Double},
        {u"current_network_interface"_s, u"Network Interface"_s, QJsonValue::String},
        {u"current_interface_address"_s, u"Network Interface Address"_s, QJsonValue::String},
        {u"save_resume_data_interval"_s, u"Save Resume Data Interval"_s, QJsonValue::Double},
        {u"save_statistics_interval"_s, u"Save Statistics Interval"_s, QJsonValue::Double},
        {u"torrent_file_size_limit"_s, u"Torrent File Size Limit"_s, QJsonValue::Double},
        {u"confirm_torrent_recheck"_s, u"Confirm Torrent Recheck"_s, QJsonValue::Bool},
        {u"recheck_completed_torrents"_s, u"Recheck completed torrents"_s, QJsonValue::Bool},
        {u"app_instance_name"_s, u"Instance Name"_s, QJsonValue::String},
        {u"refresh_interval"_s, u"Refresh Interval"_s, QJsonValue::Double},
        {u"resolve_peer_host_names"_s, u"Resolve peer hostnames"_s, QJsonValue::Bool},
        {u"resolve_peer_countries"_s, u"Resolve peer countries"_s, QJsonValue::Bool},
        {u"reannounce_when_address_changed"_s, u"Reannounce When Address Changed Enabled"_s, QJsonValue::Bool},
        {u"embedded_tracker_port"_s, u"Tracker Port"_s, QJsonValue::Double},
        {u"embedded_tracker_port_forwarding"_s, u"Tracker Port Forwarding Enabled"_s, QJsonValue::Bool},
        {u"enable_embedded_tracker"_s, u"Tracker Enabled"_s, QJsonValue::Bool},
        {u"mark_of_the_web"_s, u"Mark Of The Web Enabled"_s, QJsonValue::Bool},
        {u"ignore_ssl_errors"_s, u"Ignore SSL Errors"_s, QJsonValue::Bool},
        {u"python_executable_path"_s, u"Python Executable Path"_s, QJsonValue::String},
        {u"start_paused"_s, u"Start Paused"_s, QJsonValue::Bool},
        {u"shutdown_timeout"_s, u"Shutdown Timeout"_s, QJsonValue::Double},
        {u"bdecode_depth_limit"_s, u"Bdecode Depth Limit"_s, QJsonValue::Double},
        {u"bdecode_token_limit"_s, u"Bdecode Token Limit"_s, QJsonValue::Double},
        {u"async_io_threads"_s, u"Asynchronous I/O Threads"_s, QJsonValue::Double},
        {u"hashing_threads"_s, u"Hashing Threads"_s, QJsonValue::Double},
        {u"file_pool_size"_s, u"File Pool Size"_s, QJsonValue::Double},
        {u"checking_memory_use"_s, u"Checking Mem Usage"_s, QJsonValue::Double},
        {u"disk_cache"_s, u"Disk Cache Size"_s, QJsonValue::Double},
        {u"disk_cache_ttl"_s, u"Disk Cache TTL"_s, QJsonValue::Double},
        {u"disk_queue_size"_s, u"Disk Queue Size"_s, QJsonValue::Double},
        {u"disk_io_type"_s, u"Disk I/O Type"_s, QJsonValue::Double},
        {u"disk_io_read_mode"_s, u"Disk I/O Read Mode"_s, QJsonValue::Double},
        {u"disk_io_write_mode"_s, u"Disk I/O Write Mode"_s, QJsonValue::Double},
        {u"enable_coalesce_read_write"_s, u"Coalesce Read Write Enabled"_s, QJsonValue::Bool},
        {u"enable_piece_extent_affinity"_s, u"Piece Extent Affinity"_s, QJsonValue::Bool},
        {u"enable_upload_suggestions"_s, u"Suggest Mode"_s, QJsonValue::Bool},
        {u"send_buffer_watermark"_s, u"Send Buffer Watermark"_s, QJsonValue::Double},
        {u"send_buffer_low_watermark"_s, u"Send Buffer Low Watermark"_s, QJsonValue::Double},
        {u"send_buffer_watermark_factor"_s, u"Send Buffer Watermark Factor"_s, QJsonValue::Double},
        {u"connection_speed"_s, u"Connection Speed"_s, QJsonValue::Double},
        {u"seeding_outgoing_connections"_s, u"Seeding Outgoing Connections"_s, QJsonValue::Bool},
        {u"socket_send_buffer_size"_s, u"Socket Send Buffer Size"_s, QJsonValue::Double},
        {u"socket_receive_buffer_size"_s, u"Socket Receive Buffer Size"_s, QJsonValue::Double},
        {u"socket_backlog_size"_s, u"Socket Backlog Size"_s, QJsonValue::Double},
        {u"outgoing_ports_min"_s, u"Outgoing Ports Min"_s, QJsonValue::Double},
        {u"outgoing_ports_max"_s, u"Outgoing Ports Max"_s, QJsonValue::Double},
        {u"upnp_lease_duration"_s, u"UPnP lease duration"_s, QJsonValue::Double},
        {u"peer_tos"_s, u"Peer DSCP"_s, QJsonValue::Double},
        {u"utp_tcp_mixed_mode"_s, u"TCP and µTP mixed mode"_s, QJsonValue::Double},
        {u"hostname_cache_ttl"_s, u"Hostname Cache TTL"_s, QJsonValue::Double},
        {u"idn_support_enabled"_s, u"IDN Support Enabled"_s, QJsonValue::Bool},
        {u"enable_multi_connections_from_same_ip"_s, u"Allow multiple connections from the same IP"_s, QJsonValue::Bool},
        {u"enable_multi_connections_from_same_peer_id"_s, u"Multi Connections Per Peer ID Enabled"_s, QJsonValue::Bool},
        {u"validate_https_tracker_certificate"_s, u"Validate HTTPS Tracker Certificate"_s, QJsonValue::Bool},
        {u"ssrf_mitigation"_s, u"SSRF Mitigation Enabled"_s, QJsonValue::Bool},
        {u"block_peers_on_privileged_ports"_s, u"Block Peers On Privileged Ports"_s, QJsonValue::Bool},
        {u"upload_slots_behavior"_s, u"Choking Algorithm"_s, QJsonValue::Double},
        {u"upload_choking_algorithm"_s, u"Seed Choking Algorithm"_s, QJsonValue::Double},
        {u"announce_to_all_trackers"_s, u"Announce To All Trackers"_s, QJsonValue::Bool},
        {u"announce_to_all_tiers"_s, u"Announce To All Tiers"_s, QJsonValue::Bool},
        {u"announce_ip"_s, u"Announce IP"_s, QJsonValue::String},
        {u"announce_port"_s, u"Announce Port"_s, QJsonValue::Double},
        {u"max_concurrent_http_announces"_s, u"Max Concurrent HTTP Announces"_s, QJsonValue::Double},
        {u"stop_tracker_timeout"_s, u"Stop Tracker Timeout"_s, QJsonValue::Double},
        {u"peer_turnover"_s, u"Peer Turnover"_s, QJsonValue::Double},
        {u"peer_turnover_cutoff"_s, u"Peer Turnover Cutoff"_s, QJsonValue::Double},
        {u"peer_turnover_interval"_s, u"Peer Turnover Interval"_s, QJsonValue::Double},
        {u"request_queue_size"_s, u"Request Queue Size"_s, QJsonValue::Double},
        {u"max_outstanding_block_requests"_s, u"Max Outstanding Block Requests"_s, QJsonValue::Double},
        {u"dht_bootstrap_nodes"_s, u"DHT Bootstrap Nodes"_s, QJsonValue::String},
        {u"webtorrent_stun_server"_s, u"Web Torrent STUN Server"_s, QJsonValue::String},
    };
    return specs;
}
bool Remote::validServerPreference(const QString &key, const QJsonValue &value)
{
    for (const auto &spec : serverPreferenceSpecs())
    {
        if (spec.key != key) continue;
        if (key == u"proxy_type")
            return value.isString() ? QStringList {u"None"_s, u"SOCKS4"_s, u"SOCKS5"_s, u"HTTP"_s}.contains(value.toString())
                : value.isDouble() && value.toDouble() == value.toInt() && value.toInt() >= -1 && value.toInt() <= 5;
        if (key == u"mail_notification_encryption_type")
            return value.isString() ? QStringList {u"None"_s, u"STARTTLS"_s, u"SMTPS"_s}.contains(value.toString())
                : value.isDouble() && value.toDouble() == value.toInt() && value.toInt() >= 0 && value.toInt() <= 2;
        if (value.type() != spec.type) return false;
        if (key == u"scan_dirs")
        {
            const auto directories = value.toObject();
            const auto absolute = [](const QString &path) { return !path.contains(QChar::Null) && (path.startsWith(u'/')
                || path.startsWith(u"\\\\") || (path.size() >= 3 && path[1] == u':' && (path[2] == u'/' || path[2] == u'\\'))); };
            for (auto it = directories.cbegin(); it != directories.cend(); ++it)
                if (!absolute(it.key()) || !(it.value().isString() ? absolute(it.value().toString())
                    : it.value().isDouble() && (it.value().toDouble() == 0 || it.value().toDouble() == 1))) return false;
            return true;
        }
        if (key == u"torrent_content_layout") return QStringList {u"Original"_s, u"Subfolder"_s, u"NoSubfolder"_s}.contains(value.toString());
        if (key == u"torrent_stop_condition") return QStringList {u"None"_s, u"MetadataReceived"_s, u"FilesChecked"_s}.contains(value.toString());
        if (key == u"resume_data_storage_type") return QStringList {u"Legacy"_s, u"SQLite"_s}.contains(value.toString());
        if (key == u"share_limits_mode") return QStringList {u"MatchAny"_s, u"MatchAll"_s}.contains(value.toString());
        if (value.isDouble())
        {
            const double number = value.toDouble();
            if (!std::isfinite(number) || std::floor(number) != number) return false;
            if (key == u"disk_io_type") return number >= 0 && number <= 4;
            if (key == u"disk_io_read_mode" || key == u"utp_tcp_mixed_mode" || key == u"upload_slots_behavior") return number >= 0 && number <= 1;
            if (key == u"disk_io_write_mode" || key == u"bittorrent_protocol" || key == u"encryption" || key == u"upload_choking_algorithm") return number >= 0 && number <= 2;
            if (key == u"scheduler_days") return number >= 0 && number <= 9;
            if (key == u"file_log_age_type" || key == u"auto_delete_mode") return number >= 0 && number <= 2;
            if (key == u"dyndns_service") return number >= -1 && number <= 1;
            if ((key == u"listen_port") || (key == u"proxy_port") || (key == u"web_ui_port"))
                return (number >= 0) && (number <= 65535);
            if (key.endsWith(u"_hour")) return (number >= 0) && (number < 24);
            if (key.endsWith(u"_min")) return (number >= 0) && (number < 60);
            return (number >= -2147483648.0) && (number <= 9007199254740991.0);
        }
        if (value.isString()) return !value.toString().contains(QChar::Null);
        return true;
    }
    return false;
}

