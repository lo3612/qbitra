// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "searchwidget.h"

#include <algorithm>
#include <utility>

#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include "connection.h"
#include "addtorrentdialog.h"
#include "localization.h"
#include "resourceoperations.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr int PAGE_SIZE = 100;
    constexpr int POLL_INTERVAL_MS = 2000;
    constexpr int PLUGIN_REFRESH_COUNT = 5;
    constexpr int RESULT_PLUGIN_ROLE = Qt::UserRole + 1;
    constexpr int PLUGIN_ENABLED_ROLE = Qt::UserRole + 1;

    void setupTable(QTableWidget *table, const QStringList &headers)
    {
        table->setColumnCount(static_cast<int>(headers.size()));
        table->setHorizontalHeaderLabels(headers);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setWordWrap(false);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    }

    QTableWidgetItem *selectedName(const QTableWidget *table)
    {
        const QModelIndexList rows = table->selectionModel()->selectedRows(0);
        return rows.isEmpty() ? nullptr : table->item(rows.first().row(), 0);
    }

    void addField(QHBoxLayout *layout, const QString &label, QWidget *field)
    {
        auto *caption = new QLabel(label);
        caption->setBuddy(field);
        layout->addWidget(caption);
        layout->addWidget(field);
    }

    bool isPluginCommand(const Remote::Operation operation)
    {
        return (operation == Remote::Operation::SearchInstallPlugin) || (operation == Remote::Operation::SearchUninstallPlugin)
            || (operation == Remote::Operation::SearchEnablePlugin) || (operation == Remote::Operation::SearchUpdatePlugins);
    }
}

Remote::SearchWidget::SearchWidget(Connection *connection, QWidget *parent)
    : QWidget(parent)
    , m_connection {connection}
    , m_pattern {new QLineEdit(this)}
    , m_pluginFilter {new QComboBox(this)}
    , m_category {new QComboBox(this)}
    , m_start {new QPushButton(tr("Search"), this)}
    , m_managePlugins {new QPushButton(tr("Search plugins…"), this)}
    , m_history {new QComboBox(this)}
    , m_refresh {new QPushButton(tr("Refresh"), this)}
    , m_stop {new QPushButton(tr("Stop search"), this)}
    , m_delete {new QPushButton(tr("Delete search"), this)}
    , m_results {new QTableWidget(this)}
    , m_progress {new QProgressBar(this)}
    , m_add {new QPushButton(tr("Add selected result on server"), this)}
    , m_previous {new QPushButton(tr("Previous page"), this)}
    , m_next {new QPushButton(tr("Next page"), this)}
    , m_pageInfo {new QLabel(this)}
    , m_feedback {new QLabel(this)}
    , m_pluginDialog {new QDialog(this)}
    , m_pluginTable {new QTableWidget(m_pluginDialog)}
    , m_pluginProgress {new QProgressBar(m_pluginDialog)}
    , m_pluginSource {new QLineEdit(m_pluginDialog)}
    , m_installPlugin {new QPushButton(tr("Install"), m_pluginDialog)}
    , m_enablePlugin {new QPushButton(tr("Enable"), m_pluginDialog)}
    , m_uninstallPlugin {new QPushButton(tr("Uninstall"), m_pluginDialog)}
    , m_updatePlugins {new QPushButton(tr("Check for updates"), m_pluginDialog)}
    , m_refreshPlugins {new QPushButton(tr("Refresh"), m_pluginDialog)}
    , m_pluginFeedback {new QLabel(m_pluginDialog)}
{
    setObjectName(u"remoteSearchWidget"_s);
    m_pattern->setObjectName(u"remoteSearchPattern"_s);
    m_history->setObjectName(u"remoteSearchHistory"_s);
    m_results->setObjectName(u"remoteSearchResults"_s);
    m_progress->setObjectName(u"remoteSearchProgress"_s);
    m_progress->setRange(0, 0);
    m_progress->setTextVisible(false);
    m_progress->setAccessibleName(tr("Search activity"));
    m_progress->hide();
    m_history->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_history->setMinimumContentsLength(20);
    m_history->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_history->setPlaceholderText(tr("No searches"));
    m_feedback->setObjectName(u"remoteSearchFeedback"_s);
    m_feedback->setTextFormat(Qt::PlainText);
    m_feedback->setWordWrap(true);

    auto *searchBar = new QHBoxLayout;
    addField(searchBar, tr("&Search terms"), m_pattern);
    searchBar->setStretchFactor(m_pattern, 1);
    addField(searchBar, tr("&Category"), m_category);
    addField(searchBar, tr("&Plugin"), m_pluginFilter);
    searchBar->addWidget(m_start);
    searchBar->addWidget(m_managePlugins);

    auto *historyBar = new QHBoxLayout;
    addField(historyBar, tr("Search &history"), m_history);
    historyBar->addWidget(m_refresh);
    historyBar->addWidget(m_stop);
    historyBar->addWidget(m_delete);

    setupTable(m_results, {tr("Name"), tr("Size"), tr("Seeds"), tr("Leechers"), tr("Plugin"), tr("Published")});
    auto *resultsBar = new QHBoxLayout;
    resultsBar->addWidget(m_add);
    resultsBar->addStretch();
    resultsBar->addWidget(m_pageInfo);
    resultsBar->addWidget(m_previous);
    resultsBar->addWidget(m_next);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(searchBar);
    layout->addLayout(historyBar);
    layout->addWidget(m_results, 1);
    layout->addLayout(resultsBar);
    layout->addWidget(m_progress);
    layout->addWidget(m_feedback);

    m_pluginDialog->setWindowTitle(tr("Search plugins on the server"));
    m_pluginDialog->resize(680, 360);
    m_pluginSource->setPlaceholderText(tr("HTTP or HTTPS plugin URL"));
    m_pluginFeedback->setObjectName(u"remoteSearchPluginFeedback"_s);
    m_pluginFeedback->setTextFormat(Qt::PlainText);
    m_pluginFeedback->setWordWrap(true);
    m_pluginProgress->setObjectName(u"remoteSearchPluginProgress"_s);
    m_pluginProgress->setRange(0, 0);
    m_pluginProgress->setTextVisible(false);
    m_pluginProgress->setAccessibleName(tr("Search plugin activity"));
    m_pluginProgress->hide();
    setupTable(m_pluginTable, {tr("Name"), tr("Version"), tr("Status")});
    auto *sourceBar = new QHBoxLayout;
    addField(sourceBar, tr("&Plugin source"), m_pluginSource);
    sourceBar->setStretchFactor(m_pluginSource, 1);
    sourceBar->addWidget(m_installPlugin);
    auto *pluginBar = new QHBoxLayout;
    pluginBar->addWidget(m_enablePlugin);
    pluginBar->addWidget(m_uninstallPlugin);
    pluginBar->addWidget(m_updatePlugins);
    pluginBar->addWidget(m_refreshPlugins);
    pluginBar->addStretch();
    auto *closePlugins = new QPushButton(tr("Close"), m_pluginDialog);
    pluginBar->addWidget(closePlugins);
    auto *pluginLayout = new QVBoxLayout(m_pluginDialog);
    pluginLayout->addWidget(m_pluginTable, 1);
    pluginLayout->addWidget(m_pluginProgress);
    pluginLayout->addLayout(sourceBar);
    pluginLayout->addLayout(pluginBar);
    pluginLayout->addWidget(m_pluginFeedback);

    connect(m_start, &QPushButton::clicked, this, &SearchWidget::startSearch);
    connect(m_pattern, &QLineEdit::returnPressed, this, &SearchWidget::startSearch);
    connect(m_pattern, &QLineEdit::textChanged, this, &SearchWidget::updateControls);
    connect(m_pluginFilter, &QComboBox::currentIndexChanged, this, &SearchWidget::rebuildCategories);
    connect(m_history, &QComboBox::currentIndexChanged, this, [this] { selectPage(0); });
    connect(m_refresh, &QPushButton::clicked, this, &SearchWidget::refresh);
    connect(m_stop, &QPushButton::clicked, this, [this]
    {
        submit(Operation::SearchStop, {{u"id"_s, QString::number(currentJobID())}});
    });
    connect(m_delete, &QPushButton::clicked, this, [this]
    {
        submit(Operation::SearchDelete, {{u"id"_s, QString::number(currentJobID())}});
    });
    connect(m_results, &QTableWidget::itemSelectionChanged, this, &SearchWidget::updateControls);
    connect(m_add, &QPushButton::clicked, this, &SearchWidget::addResult);
    connect(m_previous, &QPushButton::clicked, this, [this] { selectPage(m_offset - PAGE_SIZE); });
    connect(m_next, &QPushButton::clicked, this, [this] { selectPage(m_offset + PAGE_SIZE); });

    connect(m_managePlugins, &QPushButton::clicked, this, [this]
    {
        m_pluginDialog->show();
        m_pluginDialog->raise();
        m_pluginDialog->activateWindow();
        readPlugins();
    });
    connect(closePlugins, &QPushButton::clicked, m_pluginDialog, &QDialog::close);
    connect(m_pluginTable, &QTableWidget::itemSelectionChanged, this, &SearchWidget::updateControls);
    connect(m_pluginSource, &QLineEdit::textChanged, this, &SearchWidget::updateControls);
    connect(m_refreshPlugins, &QPushButton::clicked, this, &SearchWidget::readPlugins);
    connect(m_installPlugin, &QPushButton::clicked, this, [this]
    {
        submit(Operation::SearchInstallPlugin, {{u"sources"_s, m_pluginSource->text().trimmed()}});
    });
    connect(m_enablePlugin, &QPushButton::clicked, this, [this]
    {
        if (const auto *item = selectedName(m_pluginTable))
        {
            submit(Operation::SearchEnablePlugin, {{u"names"_s, item->data(Qt::UserRole).toString()},
                {u"enable"_s, item->data(PLUGIN_ENABLED_ROLE).toBool() ? u"false"_s : u"true"_s}});
        }
    });
    connect(m_uninstallPlugin, &QPushButton::clicked, this, [this]
    {
        if (const auto *item = selectedName(m_pluginTable))
            submit(Operation::SearchUninstallPlugin, {{u"names"_s, item->data(Qt::UserRole).toString()}});
    });
    connect(m_updatePlugins, &QPushButton::clicked, this, [this] { submit(Operation::SearchUpdatePlugins); });

    connect(connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            invalidateRequests();
        else if (isVisible() || m_pluginDialog->isVisible())
            refresh();
        updateControls();
    });
    connect(connection, &Connection::sessionReset, this, &SearchWidget::resetSession);
    connect(connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (id == m_statusRequest)
        {
            m_statusRequest = 0;
            receiveStatus(value);
        }
        else if (id == m_resultsRequest)
        {
            m_resultsRequest = 0;
            receiveResults(value);
        }
        else if (id == m_pluginsRequest)
        {
            m_pluginsRequest = 0;
            receivePlugins(value);
        }
        else if (id == m_startRequest)
        {
            m_startRequest = 0;
            m_preferredJobID = value.toObject().value(u"id"_s).toInt();
            m_feedback->setText((m_preferredJobID > 0) ? tr("Search started on the server.")
                : tr("The server returned an invalid search ID."));
            m_statusRequest = 0;
            m_resultsRequest = 0;
            readStatus();
        }
        else
            return;
        updateControls();
    });
    connect(connection, &Connection::resourceFailed, this,
        [this](const quint64 id, Connection::Failure, const QString &message) { failRequest(id, message); });
    connect(connection, &Connection::commandFinished, this, &SearchWidget::finishCommand);
    connect(connection, &Connection::commandFailed, this,
        [this](const quint64 id, Connection::Failure, const QString &message) { failRequest(id, message); });

    m_timer.setInterval(POLL_INTERVAL_MS);
    connect(&m_timer, &QTimer::timeout, this, [this]
    {
        if (isVisible() && std::ranges::any_of(m_jobs, &Job::running))
            readStatus();
        if (m_pluginRefreshes && !m_pluginsRequest && supports(Operation::SearchPlugins))
        {
            --m_pluginRefreshes;
            ++m_pluginWaitAttempts;
            updatePluginFeedback();
            readPlugins();
        }
    });
    m_timer.start();
    updateControls();
}

void Remote::SearchWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void Remote::SearchWidget::refresh()
{
    readStatus();
    readPlugins();
    updateControls();
}

void Remote::SearchWidget::updatePluginFeedback()
{
    if (!m_pluginWaitLimit || (m_pluginWaitCommand == Operation {}))
        return;
    if (m_pluginWaitAttempts >= m_pluginWaitLimit)
    {
        m_pluginFeedback->setText(tr("The server accepted the plugin request, but the change could not be confirmed after %1 refreshes.")
            .arg(m_pluginWaitLimit));
        return;
    }
    m_pluginFeedback->setText(tr("Waiting for the server to refresh the plugin list (%1/%2)…")
        .arg(m_pluginWaitAttempts).arg(m_pluginWaitLimit));
}

void Remote::SearchWidget::beginPluginWait(const QJsonArray &plugins)
{
    m_pluginWaitSnapshot = plugins;
    m_pluginWaitAttempts = 0;
    m_pluginWaitLimit = PLUGIN_REFRESH_COUNT;
    m_pluginRefreshes = PLUGIN_REFRESH_COUNT;
    updatePluginFeedback();
}

void Remote::SearchWidget::finishPluginWait(const bool confirmed)
{
    if (!m_pluginWaitLimit)
        return;
    m_pluginFeedback->setText(confirmed
        ? tr("The server refreshed the plugin list and confirmed the change.")
        : tr("The server accepted the plugin request, but the change could not be confirmed after %1 refreshes.")
            .arg(m_pluginWaitLimit));
    m_pluginRefreshes = 0;
    m_pluginWaitAttempts = 0;
    m_pluginWaitLimit = 0;
    m_pluginWaitCommand = Operation {};
    m_pluginWaitSnapshot = {};
}

bool Remote::SearchWidget::pluginChangeConfirmed() const
{
    return m_pluginWaitLimit && (m_plugins != m_pluginWaitSnapshot);
}

void Remote::SearchWidget::refreshFormattedValues()
{
    // Re-read the current page so cached result rows use the new locale.
    if (m_resultsLoaded && currentJob())
        selectPage(m_offset);
    else
        m_results->viewport()->update();
}

void Remote::SearchWidget::readStatus()
{
    if (!m_statusRequest && !m_resultsRequest && supports(Operation::SearchStatus))
    {
        m_feedback->setText(tr("Reading search history…"));
        m_statusRequest = m_connection->readResource(Operation::SearchStatus);
    }
}

void Remote::SearchWidget::readResults()
{
    Job *job = currentJob();
    if (!job || !m_statusLoaded || m_statusRequest || m_resultsRequest || !supports(Operation::SearchResults))
        return;

    const int rows = m_results->rowCount();
    if ((rows >= PAGE_SIZE) || (m_resultsLoaded && ((m_offset + rows) >= job->total)))
        return;

    m_feedback->setText(tr("Reading search results…"));
    m_resultsRequest = m_connection->readResource(Operation::SearchResults, {
        {u"id"_s, QString::number(job->id)}, {u"offset"_s, QString::number(m_offset + rows)},
        {u"limit"_s, QString::number(PAGE_SIZE - rows)}});
}

void Remote::SearchWidget::readPlugins()
{
    if (!m_pluginsRequest && supports(Operation::SearchPlugins))
    {
        m_pluginFeedback->setText(m_pluginWaitLimit ? tr("Refreshing the server plugin list…")
            : tr("Reading the server plugin list…"));
        m_pluginsRequest = m_connection->readResource(Operation::SearchPlugins);
    }
}

void Remote::SearchWidget::receiveStatus(const QJsonValue &value)
{
    if (!value.isArray())
    {
        m_feedback->setText(tr("The server returned invalid search history."));
        return;
    }

    QList<Job> jobs;
    const QJsonArray status = value.toArray();
    for (auto it = status.constEnd(); it != status.constBegin();)
    {
        const QJsonObject entry = (*--it).toObject();
        const QString state = entry.value(u"status"_s).toString();
        const int id = entry.value(u"id"_s).toInt();
        if ((id > 0) && ((state == u"Running") || (state == u"Stopped")))
        {
            const int total = std::max(0, entry.value(u"total"_s).toInt());
            jobs.append({id, entry.value(u"pattern"_s).toString(), total, state == u"Running"});
        }
    }

    const int current = currentJobID();
    const Job *oldJob = currentJob();
    const int oldTotal = oldJob ? oldJob->total : 0;
    const int selected = m_preferredJobID ? std::exchange(m_preferredJobID, 0) : current;
    const bool historyChanged = !std::ranges::equal(m_jobs, jobs, {}, &Job::id, &Job::id);
    m_jobs = std::move(jobs);
    m_statusLoaded = true;
    if (historyChanged || (selected != current))
    {
        const QSignalBlocker blocker(m_history);
        if (historyChanged)
        {
            m_history->clear();
            for (const Job &job : std::as_const(m_jobs))
                m_history->addItem(job.pattern.isEmpty() ? tr("Search %1").arg(job.id) : job.pattern, job.id);
        }
        int index = m_history->findData(selected);
        if ((index < 0) && !m_jobs.isEmpty())
            index = 0;
        m_history->setCurrentIndex(index);
    }

    const Job *job = currentJob();
    if ((currentJobID() != current) || (job && (job->total < oldTotal)))
        selectPage(0);
    else
        readResults();
}

void Remote::SearchWidget::receiveResults(const QJsonValue &value)
{
    Job *job = currentJob();
    if (!job)
        return;

    const QJsonObject response = value.toObject();
    const QString state = response.value(u"status"_s).toString();
    const int total = response.value(u"total"_s).toInt(-1);
    const QJsonValue results = response.value(u"results"_s);
    const QJsonArray rows = results.toArray();
    const int firstRow = m_results->rowCount();
    if (!results.isArray() || ((state != u"Running") && (state != u"Stopped")) || (total < (m_offset + firstRow))
        || (rows.size() != std::min(PAGE_SIZE - firstRow, total - m_offset - firstRow)))
    {
        m_feedback->setText(tr("The server returned invalid search results."));
        return;
    }

    job->running = state == u"Running";
    job->total = total;
    m_resultsLoaded = true;
    const QLocale locale = Remote::numberDateLocale();
    const auto countText = [&locale](const QJsonValue &count)
    {
        const qint64 number = count.toInteger(-1);
        return (number >= 0) ? locale.toString(number) : u"—"_s;
    };
    m_results->setRowCount(firstRow + static_cast<int>(rows.size()));
    for (int index = 0; index < rows.size(); ++index)
    {
        const int row = firstRow + index;
        const QJsonObject result = rows.at(index).toObject();
        const QString plugin = result.value(u"engineName"_s).toString();
        const QString pluginDisplay = result.value(u"engineFullName"_s).toString().trimmed().isEmpty()
            ? plugin : result.value(u"engineFullName"_s).toString();
        auto *name = new QTableWidgetItem(result.value(u"fileName"_s).toString());
        name->setToolTip(u"<span>%1</span>"_s.arg(name->text().toHtmlEscaped()));
        name->setData(Qt::UserRole, result.value(u"fileUrl"_s).toString());
        name->setData(RESULT_PLUGIN_ROLE, plugin);
        m_results->setItem(row, 0, name);
        const qint64 size = result.value(u"fileSize"_s).toInteger(-1);
        m_results->setItem(row, 1, new QTableWidgetItem((size >= 0) ? locale.formattedDataSize(size) : u"—"_s));
        m_results->setItem(row, 2, new QTableWidgetItem(countText(result.value(u"nbSeeders"_s))));
        m_results->setItem(row, 3, new QTableWidgetItem(countText(result.value(u"nbLeechers"_s))));
        m_results->setItem(row, 4, new QTableWidgetItem(pluginDisplay));
        const qint64 published = result.value(u"pubDate"_s).toInteger();
        const QDateTime date = (published > 0) ? QDateTime::fromSecsSinceEpoch(published).toLocalTime() : QDateTime {};
        m_results->setItem(row, 5, new QTableWidgetItem(date.isValid() ? locale.toString(date, QLocale::ShortFormat) : u"—"_s));
    }
}

void Remote::SearchWidget::receivePlugins(const QJsonValue &value)
{
    if (!value.isArray())
    {
        m_pluginFeedback->setText(tr("The server returned an invalid plugin list."));
        return;
    }

    const bool wasLoaded = std::exchange(m_pluginsLoaded, true);
    const QJsonArray plugins = value.toArray();
    const bool changed = !wasLoaded || (m_plugins != plugins);
    const bool confirmed = m_pluginWaitLimit && (plugins != m_pluginWaitSnapshot);
    m_plugins = plugins;
    if (m_pluginWaitLimit && changed && confirmed)
        finishPluginWait(true);
    else if (m_pluginWaitLimit && (m_pluginRefreshes == 0))
        finishPluginWait(false);
    if (wasLoaded && !changed)
    {
        updatePluginFeedback();
        return;
    }

    const auto *selected = selectedName(m_pluginTable);
    const QString selectedName = selected ? selected->data(Qt::UserRole).toString() : QString {};
    const QString filter = m_pluginFilter->currentData().toString();
    const QSignalBlocker blockFilter(m_pluginFilter);
    const QSignalBlocker blockTable(m_pluginTable);
    m_pluginFilter->clear();
    m_pluginFilter->addItem(tr("Enabled plugins"), u"enabled"_s);
    m_pluginFilter->addItem(tr("All plugins"), u"all"_s);
    m_pluginTable->setRowCount(0);
    for (const QJsonValue &value : m_plugins)
    {
        const QJsonObject plugin = value.toObject();
        const QString id = plugin.value(u"name"_s).toString();
        if (id.isEmpty())
            continue;

        const QString displayName = plugin.value(u"fullName"_s).toString(id);
        const bool enabled = plugin.value(u"enabled"_s).toBool();
        if (enabled)
            m_pluginFilter->addItem(displayName, id);

        const int row = m_pluginTable->rowCount();
        auto *name = new QTableWidgetItem(displayName);
        name->setData(Qt::UserRole, id);
        name->setData(PLUGIN_ENABLED_ROLE, enabled);
        m_pluginTable->insertRow(row);
        m_pluginTable->setItem(row, 0, name);
        m_pluginTable->setItem(row, 1, new QTableWidgetItem(plugin.value(u"version"_s).toString()));
        m_pluginTable->setItem(row, 2, new QTableWidgetItem(enabled ? tr("Enabled") : tr("Disabled")));
        if (selectedName == id)
        {
            m_pluginTable->setCurrentCell(row, 0);
        }
    }
    const int index = m_pluginFilter->findData(filter);
    m_pluginFilter->setCurrentIndex((index < 0) ? 0 : index);
    rebuildCategories();
}

void Remote::SearchWidget::rebuildCategories()
{
    const QString selection = m_category->currentData().toString();
    const QString filter = m_pluginFilter->currentData().toString();
    QMap<QString, QString> categories;
    for (const QJsonValue &value : m_plugins)
    {
        const QJsonObject plugin = value.toObject();
        if ((filter != u"all") && ((filter == u"enabled") ? !plugin.value(u"enabled"_s).toBool()
            : (filter != plugin.value(u"name"_s).toString())))
        {
            continue;
        }

        const QJsonArray supported = plugin.value(u"supportedCategories"_s).toArray();
        for (const QJsonValue &entry : supported)
        {
            const QJsonObject category = entry.toObject();
            const QString id = category.value(u"id"_s).toString();
            if (!id.isEmpty() && (id != u"all"))
                categories.insert(id, category.value(u"name"_s).toString(id));
        }
    }
    m_category->clear();
    m_category->addItem(tr("All categories"), u"all"_s);
    for (auto it = categories.cbegin(); it != categories.cend(); ++it)
        m_category->addItem(it.value(), it.key());
    const int index = m_category->findData(selection);
    m_category->setCurrentIndex((index < 0) ? 0 : index);
    updateControls();
}

void Remote::SearchWidget::selectPage(const int offset)
{
    m_offset = offset;
    m_resultsRequest = 0;
    m_resultsLoaded = false;
    m_results->setRowCount(0);
    readResults();
    updateControls();
}

void Remote::SearchWidget::startSearch()
{
    if (!m_start->isEnabled())
        return;

    m_feedback->setText(tr("Starting search on the server…"));
    m_startRequest = m_connection->postResource(Operation::SearchStart, {
        {u"pattern"_s, m_pattern->text().trimmed()}, {u"category"_s, m_category->currentData().toString()},
        {u"plugins"_s, m_pluginFilter->currentData().toString()}});
    updateControls();
}

void Remote::SearchWidget::addResult()
{
    if (!m_add->isEnabled())
        return;

    const auto *result = selectedName(m_results);
    if (m_addDialog)
    {
        m_addDialog->showNormal();
        m_addDialog->raise();
        m_addDialog->activateWindow();
        return;
    }
    m_addDialog = new AddTorrentDialog(m_connection, AddTorrentDialog::Mode::URLs, this);
    m_addDialog->setAttribute(Qt::WA_DeleteOnClose);
    m_addDialog->setSearchSource(result->data(Qt::UserRole).toString(), result->data(RESULT_PLUGIN_ROLE).toString());
    connect(m_addDialog, &AddTorrentDialog::locateRequested, this, &SearchWidget::locateRequested);
    m_addDialog->show();
}

void Remote::SearchWidget::submit(const Operation operation, const QMap<QString, QString> &parameters)
{
    if (m_commandRequest || !supports(operation))
        return;

    if (isPluginCommand(operation))
    {
        m_pluginFeedback->setText((operation == Operation::SearchInstallPlugin) ? tr("Submitting plugin installation…")
            : (operation == Operation::SearchUpdatePlugins) ? tr("Submitting plugin update…") : tr("Submitting plugin change…"));
    }
    else
        m_feedback->setText(tr("Waiting for the server to confirm the command…"));
    m_command = operation;
    m_commandRequest = m_connection->submit(operation, parameters);
    updateControls();
}

void Remote::SearchWidget::finishCommand(const quint64 id)
{
    if (id != m_commandRequest)
        return;

    m_commandRequest = 0;
    if (isPluginCommand(m_command))
    {
        const bool asynchronous = (m_command == Operation::SearchInstallPlugin) || (m_command == Operation::SearchUpdatePlugins);
        if (m_command == Operation::SearchInstallPlugin)
            m_pluginSource->clear();
        if (asynchronous)
        {
            m_pluginWaitCommand = m_command;
            beginPluginWait(m_plugins);
        }
        else
            m_pluginFeedback->setText(tr("Plugin settings updated on the server."));
        m_pluginsLoaded = false;
        m_pluginsRequest = 0;
        readPlugins();
    }
    else
    {
        m_statusLoaded = false;
        m_statusRequest = 0;
        m_resultsRequest = 0;
        readStatus();
    }
    updateControls();
}

void Remote::SearchWidget::failRequest(const quint64 id, const QString &message)
{
    QLabel *feedback = m_feedback;
    if (id == m_statusRequest)
    {
        m_statusRequest = 0;
        readResults();
    }
    else if (id == m_resultsRequest)
        m_resultsRequest = 0;
    else if (id == m_pluginsRequest)
    {
        m_pluginsRequest = 0;
        if (m_pluginDialog->isVisible())
            feedback = m_pluginFeedback;
    }
    else if (id == m_startRequest)
        m_startRequest = 0;
    else if (id == m_commandRequest)
    {
        m_commandRequest = 0;
        if (isPluginCommand(m_command))
        {
            feedback = m_pluginFeedback;
            m_pluginRefreshes = 0;
            m_pluginWaitAttempts = 0;
            m_pluginWaitLimit = 0;
            m_pluginWaitCommand = Operation {};
            m_pluginWaitSnapshot = {};
        }
    }
    else
        return;

    feedback->setText(message);
    updateControls();
}

void Remote::SearchWidget::invalidateRequests()
{
    m_statusRequest = m_resultsRequest = m_pluginsRequest = m_startRequest = m_commandRequest = 0;
    m_pluginRefreshes = 0;
    m_pluginWaitAttempts = 0;
    m_pluginWaitLimit = 0;
    m_pluginWaitCommand = Operation {};
    m_pluginWaitSnapshot = {};
    m_statusLoaded = m_pluginsLoaded = false;
    m_preferredJobID = 0;
}

void Remote::SearchWidget::resetSession()
{
    invalidateRequests();
    m_pluginRefreshes = 0;
    m_pluginWaitAttempts = 0;
    m_pluginWaitLimit = 0;
    m_pluginWaitCommand = Operation {};
    m_pluginWaitSnapshot = {};
    m_jobs.clear();
    m_plugins = {};
    {
        const QSignalBlocker history(m_history);
        const QSignalBlocker plugins(m_pluginFilter);
        const QSignalBlocker pluginTable(m_pluginTable);
        m_history->clear();
        m_pluginFilter->clear();
        m_pluginTable->setRowCount(0);
    }
    m_category->clear();
    m_pluginSource->clear();
    m_pattern->clear();
    m_feedback->clear();
    m_pluginFeedback->clear();
    m_pluginDialog->close();
    selectPage(0);
}

void Remote::SearchWidget::updateControls()
{
    const bool connected = m_connection->state() == Connection::State::Connected;
    const bool busy = m_statusRequest || m_resultsRequest || m_pluginsRequest || m_startRequest || m_commandRequest;
    m_progress->setVisible(busy && connected);
    m_pluginProgress->setVisible((m_pluginsRequest || (m_commandRequest && isPluginCommand(m_command)) || m_pluginWaitLimit) && connected);
    const bool canReadStatus = supports(Operation::SearchStatus);
    const bool canReadPlugins = supports(Operation::SearchPlugins);
    const bool havePlugins = m_pluginsLoaded && (m_pluginFilter->count() > 0) && !m_plugins.isEmpty();
    const bool canSearch = havePlugins && supports(Operation::SearchStart) && !m_startRequest;
    const bool matchingPlugins = (m_pluginFilter->currentData().toString() != u"enabled") || (m_pluginFilter->count() > 2);
    m_start->setEnabled(canSearch && matchingPlugins && !m_pattern->text().trimmed().isEmpty());
    m_pattern->setEnabled(supports(Operation::SearchStart));
    m_pluginFilter->setEnabled(canSearch);
    m_category->setEnabled(canSearch);
    m_managePlugins->setEnabled(canReadPlugins);
    m_refresh->setEnabled(canReadStatus || canReadPlugins);
    m_history->setEnabled(m_statusLoaded && !m_jobs.isEmpty());

    const Job *job = currentJob();
    const bool canUseJob = m_statusLoaded && job;
    m_stop->setEnabled(canUseJob && job->running && !m_commandRequest && supports(Operation::SearchStop));
    m_delete->setEnabled(canUseJob && !m_commandRequest && supports(Operation::SearchDelete));
    const auto *result = selectedName(m_results);
    m_add->setEnabled(canUseJob && result && !m_commandRequest && supports(Operation::SearchDownloadTorrent)
        && validResourceParameters(Operation::SearchDownloadTorrent, {
            {u"torrentUrl"_s, result->data(Qt::UserRole).toString()},
            {u"pluginName"_s, result->data(RESULT_PLUGIN_ROLE).toString()}}, *m_connection->profile()));
    m_previous->setEnabled(canUseJob && (m_offset > 0));
    m_next->setEnabled(canUseJob && ((job->total - m_offset) > PAGE_SIZE));

    if (!connected)
        m_pageInfo->setText(tr("Connect to a server to search."));
    else if (!canReadStatus)
        m_pageInfo->setText(tr("Search is unavailable on this server."));
    else if (job)
    {
        const QLocale locale = Remote::numberDateLocale();
        const int shown = m_results->rowCount();
        const QString count = shown ? tr("%1–%2 of %3 results").arg(locale.toString(m_offset + 1),
            locale.toString(m_offset + shown), locale.toString(job->total)) : tr("%Ln result(s)", nullptr, job->total);
        m_pageInfo->setText(tr("%1 · %2").arg(job->running ? tr("Running") : tr("Stopped"), count));
    }
    else if (havePlugins || !m_pluginsLoaded)
        m_pageInfo->clear();
    else
        m_pageInfo->setText(tr("Install a search plugin to start searching."));

    const auto *plugin = selectedName(m_pluginTable);
    m_pluginSource->setEnabled(supports(Operation::SearchInstallPlugin));
    m_installPlugin->setEnabled(!m_commandRequest && supports(Operation::SearchInstallPlugin)
        && validResourceParameters(Operation::SearchInstallPlugin, {{u"sources"_s, m_pluginSource->text().trimmed()}},
            *m_connection->profile()));
    m_enablePlugin->setEnabled(m_pluginsLoaded && plugin && !m_commandRequest && supports(Operation::SearchEnablePlugin));
    m_enablePlugin->setText((plugin && plugin->data(PLUGIN_ENABLED_ROLE).toBool()) ? tr("Disable") : tr("Enable"));
    m_uninstallPlugin->setEnabled(m_pluginsLoaded && plugin && !m_commandRequest && supports(Operation::SearchUninstallPlugin));
    m_updatePlugins->setEnabled(!m_commandRequest && supports(Operation::SearchUpdatePlugins));
    m_refreshPlugins->setEnabled(canReadPlugins && !m_pluginWaitLimit);
}

bool Remote::SearchWidget::supports(const Operation operation) const
{
    return (m_connection->state() == Connection::State::Connected) && m_connection->profile()
        && m_connection->profile()->endpoint(operation).has_value();
}

int Remote::SearchWidget::currentJobID() const
{
    return m_history->currentData().toInt();
}

Remote::SearchWidget::Job *Remote::SearchWidget::currentJob()
{
    const auto it = std::ranges::find(m_jobs, currentJobID(), &Job::id);
    return (it == m_jobs.end()) ? nullptr : &*it;
}
