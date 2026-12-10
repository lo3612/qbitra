// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "rssrulesdialog.h"

#include <algorithm>
#include <limits>
#include <utility>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QShowEvent>
#include <QSpinBox>
#include <QStringList>
#include <QTabWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVariant>
#include <QVBoxLayout>

#include "connection.h"
#include "localization.h"
#include "torrentoptionlabels.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool validRuleName(const QString &name)
    {
        return !name.trimmed().isEmpty() && !name.contains(QChar::Null) && !name.contains(u'\r') && !name.contains(u'\n');
    }

    bool validRules(const QJsonValue &value)
    {
        if (!value.isObject() || (value.toObject().size() > 10000))
            return false;
        const QJsonObject rules = value.toObject();
        for (auto it = rules.begin(); it != rules.end(); ++it)
        {
            if (!validRuleName(it.key()) || !it.value().isObject())
                return false;
            const QJsonObject rule = it.value().toObject();
            for (const QString &key : {u"enabled"_s, u"useRegex"_s, u"smartFilter"_s})
            {
                if (rule.contains(key) && !rule.value(key).isBool())
                    return false;
            }
            for (const QString &key : {u"mustContain"_s, u"mustNotContain"_s, u"episodeFilter"_s, u"lastMatch"_s})
            {
                if (rule.contains(key) && !rule.value(key).isString())
                    return false;
            }
            if (rule.contains(u"torrentParams"_s) && !rule.value(u"torrentParams"_s).isObject())
                return false;
            const QJsonValue feeds = rule.value(u"affectedFeeds"_s);
            if (!feeds.isUndefined() && !feeds.isArray() && !feeds.isString())
                return false;
            if (feeds.isArray())
            {
                for (const QJsonValue &feed : feeds.toArray())
                {
                    if (!feed.isString())
                        return false;
                }
            }
        }
        return true;
    }

    QStringList feedURLs(const QJsonValue &value)
    {
        QStringList result;
        if (value.isString())
            return value.toString().isEmpty() ? QStringList() : QStringList {value.toString()};
        for (const QJsonValue &feed : value.toArray())
            result.append(feed.toString());
        return result;
    }

    QStringList jsonStrings(const QJsonValue &value)
    {
        QStringList result;
        for (const auto &entry : value.toArray())
            result.append(entry.toString());
        return result;
    }

    const QMap<QString, QString> TORRENT_LEGACY_KEYS {
        {u"category"_s, u"assignedCategory"_s}, {u"save_path"_s, u"savePath"_s},
        {u"stopped"_s, u"addPaused"_s}, {u"content_layout"_s, u"torrentContentLayout"_s}
    };

    QJsonObject torrentParams(const QJsonObject &rule)
    {
        const QJsonValue nested = rule.value(u"torrentParams"_s);
        if (nested.isObject())
            return nested.toObject();

        QJsonObject result;
        for (auto key = TORRENT_LEGACY_KEYS.cbegin(); key != TORRENT_LEGACY_KEYS.cend(); ++key)
        {
            if (rule.contains(key.value()))
                result.insert(key.key(), rule.value(key.value()));
        }
        if (!result.value(u"save_path"_s).toString().isEmpty())
            result.insert(u"use_auto_tmm"_s, false);
        return result;
    }

    void applyPatch(QJsonObject &target, const QJsonObject &patch)
    {
        for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
            target.insert(it.key(), it.value());
    }

    bool matchesTorrentPatch(const QJsonObject &actual, const QJsonObject &patch)
    {
        for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
        {
            const QJsonValue found = actual.value(it.key());
            if (it.key() == u"tags")
            {
                QStringList actualTags = jsonStrings(found);
                QStringList expectedTags = jsonStrings(it.value());
                actualTags.sort();
                expectedTags.sort();
                if (actualTags != expectedTags)
                    return false;
            }
            else if (it.value().isNull())
            {
                // qBittorrent omits unset optional torrent parameters.
                if (!found.isUndefined() && !found.isNull()
                    && !((it.key() == u"content_layout") && found.isString() && found.toString().isEmpty()))
                    return false;
            }
            else if (found != it.value())
                return false;
        }
        return true;
    }
}

Remote::RSSRulesDialog::RSSRulesDialog(Connection *connection, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_list {new QListWidget(this)}
    , m_status {new QLabel(this)}
    , m_lastMatch {new QLabel(this)}
    , m_add {new QPushButton(tr("Add…"), this)}
    , m_edit {new QPushButton(tr("Edit…"), this)}
    , m_restoreDraft {new QPushButton(tr("Restore draft…"), this)}
    , m_rename {new QPushButton(tr("Rename…"), this)}
    , m_remove {new QPushButton(tr("Delete"), this)}
    , m_clone {new QPushButton(tr("Clone…"), this)}
    , m_import {new QPushButton(tr("Import rules…"), this)}
    , m_export {new QPushButton(tr("Export rules…"), this)}
    , m_preview {new QPushButton(tr("Matching articles…"), this)}
    , m_reload {new QPushButton(tr("Reload"), this)}
{
    setObjectName(u"remoteRSSRulesDialog"_s);
    setWindowTitle(tr("RSS Downloader"));
    resize(620, 420);
    m_list->setObjectName(u"rssRulesList"_s);
    m_status->setObjectName(u"rssRulesStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_add->setObjectName(u"rssRuleAdd"_s);
    m_edit->setObjectName(u"rssRuleEdit"_s);
    m_restoreDraft->setObjectName(u"rssRuleRestoreDraft"_s);
    m_rename->setObjectName(u"rssRuleRename"_s);
    m_remove->setObjectName(u"rssRuleDelete"_s);
    m_clone->setObjectName(u"rssRuleClone"_s);
    m_import->setObjectName(u"rssRulesImport"_s);
    m_export->setObjectName(u"rssRulesExport"_s);
    m_preview->setObjectName(u"rssRuleMatchingArticles"_s);
    m_lastMatch->setObjectName(u"rssRuleLastMatch"_s);
    m_lastMatch->setTextFormat(Qt::PlainText);
    m_reload->setObjectName(u"rssRulesReload"_s);
    auto *layout = new QVBoxLayout(this);
    auto *notice = new QLabel(tr("Enabled rules can automatically add matching torrents on the server."), this);
    notice->setWordWrap(true);
    notice->setTextFormat(Qt::PlainText);
    layout->addWidget(notice);
    auto *body = new QHBoxLayout;
    body->addWidget(m_list, 1);
    auto *actions = new QVBoxLayout;
    for (QPushButton *button : {m_add, m_edit, m_restoreDraft, m_rename, m_clone, m_remove, m_preview})
        actions->addWidget(button);
    actions->addStretch();
    for (QPushButton *button : {m_import, m_export, m_reload})
        actions->addWidget(button);
    body->addLayout(actions);
    layout->addLayout(body, 1);
    layout->addWidget(m_lastMatch);
    layout->addWidget(m_status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_add, &QPushButton::clicked, this, [this] { editRule(EditMode::Add); });
    connect(m_edit, &QPushButton::clicked, this, [this] { editRule(EditMode::Existing); });
    connect(m_restoreDraft, &QPushButton::clicked, this, [this] { editRule(EditMode::Draft); });
    connect(m_rename, &QPushButton::clicked, this, &RSSRulesDialog::renameRule);
    connect(m_remove, &QPushButton::clicked, this, &RSSRulesDialog::removeRule);
    connect(m_clone, &QPushButton::clicked, this, &RSSRulesDialog::cloneRule);
    connect(m_import, &QPushButton::clicked, this, &RSSRulesDialog::importRules);
    connect(m_export, &QPushButton::clicked, this, &RSSRulesDialog::exportRules);
    connect(m_preview, &QPushButton::clicked, this, &RSSRulesDialog::previewMatches);
    connect(m_reload, &QPushButton::clicked, this, &RSSRulesDialog::refresh);
    connect(m_list, &QListWidget::currentRowChanged, this, &RSSRulesDialog::updateControls);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { editRule(EditMode::Existing); });
    connect(m_connection, &Connection::sessionReset, this, &RSSRulesDialog::invalidateSession);
    connect(m_connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            invalidateSession();
        updateControls();
    });
    connect(m_connection, &Connection::resourceReceived, this, [this](const quint64 id, const QJsonValue &value, int)
    {
        if (!m_readID || (id != m_readID))
            return;
        m_readID = 0;
        if (m_readOperation == Operation::RSSMatchingArticles)
        {
            if (isVisible())
                showMatches(value);
            updateControls();
            return;
        }
        if (!validRules(value))
        {
            m_preparingSave = false;
            m_requiresReload = true;
            m_status->setText(tr("The server returned invalid RSS rules. Reload before making changes."));
        }
        else
        {
            if (m_preparingSave)
            {
                completeSave(value.toObject());
                return;
            }
            const bool confirmed = !m_confirming || verify(value.toObject());
            m_rules = value.toObject();
            m_loaded = true;
            m_requiresReload = !confirmed;
            rebuildRules();
            if (!confirmed)
                m_status->setText(tr("The server did not confirm the rule change. Reload and review its state before trying again."));
            else if (m_confirming)
            {
                m_status->setText(tr("The rule change was confirmed by the server."));
                if (m_verification == Verification::Set)
                    m_draft.reset();
            }
            else
                m_status->setText(tr("Loaded %1 rules from the server.").arg(m_rules.size()));
        }
        m_confirming = false;
        m_verification = Verification::None;
        updateControls();
    });
    connect(m_connection, &Connection::binaryResourceReceived, this, [this](const quint64 id, const QByteArray &data)
    {
        if (!m_readID || (id != m_readID) || (m_readOperation != Operation::RSSExportRules))
            return;
        m_readID = 0;
        const QJsonDocument document = QJsonDocument::fromJson(data);
        if (!document.isObject() || !validRules(document.object()))
            m_status->setText(tr("The server returned an invalid RSS rules file."));
        else
        {
            QSaveFile file(m_exportPath);
            if (!file.open(QIODevice::WriteOnly) || (file.write(data) != data.size()) || !file.commit())
                m_status->setText(tr("Unable to save RSS rules: %1").arg(file.errorString()));
            else
                m_status->setText(tr("RSS rules saved to %1.").arg(m_exportPath));
        }
        m_exportPath.clear();
        updateControls();
    });
    connect(m_connection, &Connection::resourceFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_readID || (id != m_readID))
            return;
        m_readID = 0;
        m_preparingSave = false;
        if (m_readOperation == Operation::RSSRules)
        {
            m_confirming = false;
            m_requiresReload = true;
            m_status->setText(tr("Unable to read RSS rules: %1 Reload before making changes.").arg(message));
        }
        else if (m_readOperation == Operation::RSSExportRules)
        {
            m_exportPath.clear();
            m_status->setText(tr("Unable to export RSS rules: %1").arg(message));
        }
        else
            m_status->setText(tr("Unable to read matching RSS articles: %1").arg(message));
        updateControls();
    });
    connect(m_connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_writeID || (id != m_writeID))
            return;
        m_writeID = 0;
        m_confirming = true;
        refresh();
    });
    connect(m_connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_writeID || (id != m_writeID))
            return;
        m_writeID = 0;
        m_confirming = false;
        m_requiresReload = true;
        m_status->setText(tr("Rule change failed: %1 The command was not retried. Reload before making changes.").arg(message));
        updateControls();
    });
    updateControls();
}

bool Remote::RSSRulesDialog::available() const
{
    return (m_connection->state() == Connection::State::Connected) && m_connection->profile()
        && m_connection->profile()->supports(Feature::RSS);
}

bool Remote::RSSRulesDialog::busy() const
{
    return (m_readID != 0) || (m_writeID != 0);
}

QString Remote::RSSRulesDialog::selectedName() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void Remote::RSSRulesDialog::updateControls()
{
    const bool ready = available() && m_loaded && !busy() && !m_requiresReload;
    const bool selected = !selectedName().isEmpty() && m_rules.contains(selectedName());
    m_add->setEnabled(ready);
    m_restoreDraft->setVisible(m_draft.has_value());
    m_restoreDraft->setEnabled(ready && m_draft.has_value());
    for (QPushButton *button : {m_edit, m_rename, m_remove})
        button->setEnabled(ready && selected);
    m_clone->setEnabled(ready && selected && m_connection->profile()->endpoint(Operation::RSSCloneRule));
    m_import->setEnabled(ready && m_connection->profile()->endpoint(Operation::RSSImportRules));
    m_export->setEnabled(ready && m_connection->profile()->endpoint(Operation::RSSExportRules));
    m_preview->setEnabled(ready && selected && m_connection->profile()->endpoint(Operation::RSSMatchingArticles));
    m_lastMatch->setVisible(selected);
    if (selected)
    {
        const QString lastMatch = m_rules.value(selectedName()).toObject().value(u"lastMatch"_s).toString();
        const QDateTime date = QDateTime::fromString(lastMatch, Qt::RFC2822Date);
        m_lastMatch->setText(date.isValid()
            ? tr("Last match: %1").arg(Remote::numberDateLocale().toString(date.toLocalTime(), QLocale::ShortFormat))
            : tr("Last match: Unknown"));
    }
    m_reload->setEnabled(available() && !busy());
    if (!available())
        m_status->setText(tr("Connect to a server with RSS WebAPI support to manage its rules."));
}

void Remote::RSSRulesDialog::invalidateSession()
{
    m_preparingSave = false;
    m_savePatch = {};
    m_saveBaseline = {};
    m_saveName.clear();
    ++m_generation;
    m_readID = 0;
    m_writeID = 0;
    m_confirming = false;
    m_requiresReload = false;
    m_loaded = false;
    m_rules = {};
    m_draft.reset();
    m_exportPath.clear();
    m_previewName.clear();
    m_list->clear();
    updateControls();
    for (QDialog *dialog : findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly))
        dialog->reject();
    reject();
}

void Remote::RSSRulesDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!busy())
        refresh();
}

void Remote::RSSRulesDialog::refresh()
{
    if (!available() || busy())
        return;
    m_status->setText(m_confirming ? tr("Reading RSS rules to confirm the change…") : tr("Reading RSS rules…"));
    read(Operation::RSSRules);
}

void Remote::RSSRulesDialog::read(const Operation operation, const QMap<QString, QString> &parameters)
{
    m_readOperation = operation;
    m_readID = (operation == Operation::RSSExportRules)
        ? m_connection->readBinaryResource(operation, parameters)
        : m_connection->readResource(operation, parameters);
    updateControls();
}

void Remote::RSSRulesDialog::rebuildRules()
{
    const QString selected = (m_confirming && ((m_verification == Verification::Clone) || (m_verification == Verification::Rename)))
        ? m_expectedNewName : selectedName();
    m_list->clear();
    for (auto it = m_rules.begin(); it != m_rules.end(); ++it)
    {
        auto *item = new QListWidgetItem(it.key(), m_list);
        item->setData(Qt::UserRole, it.key());
        item->setToolTip(it.value().toObject().value(u"enabled"_s).toBool() ? tr("Enabled on the remote server") : tr("Disabled on the remote server"));
        if (it.key() == selected)
            m_list->setCurrentItem(item);
    }
    if (!m_list->currentItem() && (m_list->count() > 0))
        m_list->setCurrentRow(0);
}

void Remote::RSSRulesDialog::editRule(const EditMode mode)
{
    if (!available() || busy() || !m_loaded || m_requiresReload)
        return;
    if ((mode == EditMode::Draft) && !m_draft)
        return;
    const bool existing = (mode == EditMode::Existing) || ((mode == EditMode::Draft)
        && !m_draft->originalName.isEmpty() && m_rules.contains(m_draft->originalName));
    const QString originalName = existing
        ? ((mode == EditMode::Draft) ? m_draft->originalName : selectedName()) : QString();
    if (existing && (!m_rules.contains(originalName) || originalName.isEmpty()))
        return;
    const quint64 generation = m_generation;
    const QJsonObject baseline = existing ? m_rules.value(originalName).toObject() : QJsonObject();
    QJsonObject initial = baseline;
    QJsonObject params = torrentParams(baseline);
    const bool useDraft = m_draft && ((mode == EditMode::Draft) || (m_draft->originalName == originalName));
    if (useDraft)
    {
        if (existing)
        {
            applyPatch(initial, m_draft->patch);
            applyPatch(params, m_draft->patch.value(u"torrentParams"_s).toObject());
        }
        else
        {
            initial = m_draft->definition;
            params = torrentParams(initial);
        }
    }
    const bool expanded = m_connection->profile()->endpoint(Operation::RSSSetFeedRefreshInterval).has_value()
        || baseline.value(u"torrentParams"_s).isObject() || (useDraft && m_draft->expanded);
    QDialog dialog(this);
    dialog.setObjectName(u"remoteRSSRuleEditor"_s);
    dialog.setWindowTitle(existing ? tr("Edit RSS rule") : tr("Add RSS rule"));
    dialog.resize(620, 550);
    auto *layout = new QVBoxLayout(&dialog);
    auto *tabs = new QTabWidget(&dialog);
    layout->addWidget(tabs, 1);
    if ((mode == EditMode::Draft) && !existing)
    {
        auto *notice = new QLabel(tr("Review this draft and choose an unused name to create a rule. Nothing is sent until you save and confirm."), &dialog);
        notice->setWordWrap(true);
        notice->setTextFormat(Qt::PlainText);
        layout->insertWidget(0, notice);
    }
    auto *filtersPage = new QWidget(tabs);
    auto *form = new QFormLayout(filtersPage);
    tabs->addTab(filtersPage, tr("Filters"));
    auto *torrentPage = new QWidget(tabs);
    auto *torrentForm = new QFormLayout(torrentPage);
    tabs->addTab(torrentPage, tr("Torrent settings"));
    auto *name = new QLineEdit(useDraft ? m_draft->name : originalName, &dialog);
    name->setObjectName(u"rssRuleName"_s);
    name->setReadOnly(existing);
    auto *enabled = new QCheckBox(tr("Enable automatic downloads on the server"), &dialog);
    enabled->setObjectName(u"rssRuleEnabled"_s);
    enabled->setChecked(initial.value(u"enabled"_s).toBool());
    auto *regex = new QCheckBox(tr("Use regular expressions"), &dialog);
    regex->setObjectName(u"rssRuleUseRegex"_s);
    regex->setChecked(initial.value(u"useRegex"_s).toBool());
    auto *mustContain = new QLineEdit(initial.value(u"mustContain"_s).toString(), &dialog);
    mustContain->setObjectName(u"rssRuleMustContain"_s);
    auto *mustNotContain = new QLineEdit(initial.value(u"mustNotContain"_s).toString(), &dialog);
    mustNotContain->setObjectName(u"rssRuleMustNotContain"_s);
    auto *episodes = new QLineEdit(initial.value(u"episodeFilter"_s).toString(), &dialog);
    episodes->setObjectName(u"rssRuleEpisodeFilter"_s);
    auto *feeds = new QPlainTextEdit(feedURLs(initial.value(u"affectedFeeds"_s)).join(u'\n'), &dialog);
    feeds->setObjectName(u"rssRuleAffectedFeeds"_s);
    feeds->setPlaceholderText(tr("One subscribed feed URL per line"));
    auto *smart = new QCheckBox(tr("Use smart episode filter"), &dialog);
    smart->setObjectName(u"rssRuleSmartFilter"_s);
    smart->setChecked(initial.value(u"smartFilter"_s).toBool());
    auto *ignoreDays = new QSpinBox(&dialog);
    ignoreDays->setObjectName(u"rssRuleIgnoreDays"_s);
    ignoreDays->setRange(0, (std::numeric_limits<int>::max)());
    ignoreDays->setValue(initial.value(u"ignoreDays"_s).toInt());
    auto *priority = new QSpinBox(&dialog);
    priority->setObjectName(u"rssRulePriority"_s);
    priority->setRange((std::numeric_limits<int>::min)(), (std::numeric_limits<int>::max)());
    priority->setValue(initial.value(u"priority"_s).toInt());
    form->addRow(tr("Rule name:"), name);
    form->addRow(enabled);
    form->addRow(regex);
    form->addRow(tr("Must contain:"), mustContain);
    form->addRow(tr("Must not contain:"), mustNotContain);
    form->addRow(tr("Episode filter:"), episodes);
    form->addRow(smart);
    form->addRow(tr("Ignore subsequent matches for days:"), ignoreDays);
    form->addRow(tr("Rule priority:"), priority);
    form->addRow(tr("Apply to feeds:"), feeds);

    const auto textField = [&params](QFormLayout *target, const QString &label, const QString &key, const QString &name)
    {
        auto *field = new QLineEdit(params.value(key).toString(), target->parentWidget());
        field->setObjectName(name);
        target->addRow(label, field);
        return field;
    };
    const auto choiceField = [&params](QFormLayout *target, const QString &label, const QString &key, const QString &name,
        const QList<std::pair<QString, QVariant>> &choices, const QVariant &fallback = {})
    {
        auto *field = new QComboBox(target->parentWidget());
        field->setObjectName(name);
        for (const auto &[text, data] : choices)
            field->addItem(text, data);
        const QJsonValue stored = params.value(key);
        const QVariant current = (stored.isUndefined() || stored.isNull()) ? fallback : stored.toVariant();
        int index = current.isValid() ? field->findData(current) : 0;
        if ((index < 0) && !current.toString().isEmpty())
        {
            index = field->count();
            field->addItem(current.toString(), current);
        }
        field->setCurrentIndex((std::max)(0, index));
        target->addRow(label, field);
        return field;
    };

    const QString serverDefault = tr("Use server default");
    const QString inherited = tr("Default");
    const QList<std::pair<QString, QVariant>> booleanChoices {{serverDefault, {}}, {tr("Yes"), true}, {tr("No"), false}};
    auto *category = textField(torrentForm, tr("Category:"), u"category"_s, u"rssRuleCategory"_s);
    auto *savePath = textField(torrentForm, tr("Save path on server:"), u"save_path"_s, u"rssRuleSavePath"_s);
    savePath->setPlaceholderText(serverDefault);
    auto *paused = choiceField(torrentForm, tr("Initial state:"), u"stopped"_s, u"rssRuleAddState"_s,
        {{serverDefault, {}}, {tr("Add stopped"), true}, {tr("Start downloading"), false}});
    auto *contentLayout = choiceField(torrentForm, tr("Content layout:"), u"content_layout"_s, u"rssRuleContentLayout"_s,
        {{serverDefault, {}}, {contentLayoutText(u"Original"), u"Original"_s}, {contentLayoutText(u"Subfolder"), u"Subfolder"_s},
            {contentLayoutText(u"NoSubfolder"), u"NoSubfolder"_s}});

    QMap<QString, QLineEdit *> textFields {{u"save_path"_s, savePath}, {u"category"_s, category}};
    QMap<QString, QComboBox *> choices {{u"stopped"_s, paused}, {u"content_layout"_s, contentLayout}};
    QMap<QString, QSpinBox *> limits;
    QDoubleSpinBox *ratio = nullptr;
    QCheckBox *seedMode = nullptr;
    QLineEdit *tags = nullptr;
    QComboBox *management = nullptr;
    if (expanded)
    {
        tags = new QLineEdit(jsonStrings(params.value(u"tags"_s)).join(u", "_s), torrentPage);
        tags->setObjectName(u"rssRuleTags"_s);
        tags->setPlaceholderText(tr("Separate tags with commas"));
        torrentForm->insertRow(1, tr("Tags:"), tags);
        management = choiceField(torrentForm, tr("Torrent management:"), u"use_auto_tmm"_s, u"rssRuleManagementMode"_s,
            {{serverDefault, {}}, {tr("Manual"), false}, {tr("Automatic"), true}});
        choices.insert(u"use_auto_tmm"_s, management);
        const auto useDownloadPath = choiceField(torrentForm, tr("Use temporary download path:"), u"use_download_path"_s,
            u"rssRuleUseDownloadPath"_s, booleanChoices);
        auto *downloadPath = textField(torrentForm, tr("Temporary download path on server:"), u"download_path"_s, u"rssRuleDownloadPath"_s);
        downloadPath->setPlaceholderText(serverDefault);
        choices.insert(u"use_download_path"_s, useDownloadPath);
        textFields.insert(u"download_path"_s, downloadPath);
        choices.insert(u"stop_condition"_s, choiceField(torrentForm, tr("Stop condition:"), u"stop_condition"_s, u"rssRuleStopCondition"_s,
            {{serverDefault, {}}, {stopConditionText(u"None"), u"None"_s}, {stopConditionText(u"MetadataReceived"), u"MetadataReceived"_s},
                {stopConditionText(u"FilesChecked"), u"FilesChecked"_s}}));
        choices.insert(u"add_to_top_of_queue"_s, choiceField(torrentForm, tr("Add to top of queue:"), u"add_to_top_of_queue"_s,
            u"rssRuleQueueTop"_s, booleanChoices));
        choices.insert(u"operating_mode"_s, choiceField(torrentForm, tr("Start mode:"), u"operating_mode"_s,
            u"rssRuleOperatingMode"_s, {{tr("Normal"), u"AutoManaged"_s}, {tr("Force start"), u"Forced"_s}}, u"AutoManaged"_s));
        seedMode = new QCheckBox(tr("Seed mode (skip file checking)"), torrentPage);
        seedMode->setObjectName(u"rssRuleSeedMode"_s);
        seedMode->setChecked(params.value(u"seed_mode"_s).toBool(params.value(u"skip_checking"_s).toBool()));
        torrentForm->addRow(seedMode);
        const auto updatePaths = [management, savePath, useDownloadPath, downloadPath]
        {
            const bool manualPaths = !management->currentData().toBool();
            savePath->setEnabled(manualPaths);
            useDownloadPath->setEnabled(manualPaths);
            downloadPath->setEnabled(manualPaths && (useDownloadPath->currentData() != QVariant(false)));
        };
        connect(management, &QComboBox::currentIndexChanged, &dialog, updatePaths);
        connect(useDownloadPath, &QComboBox::currentIndexChanged, &dialog, updatePaths);
        updatePaths();

        auto *limitsPage = new QWidget(tabs);
        auto *limitsForm = new QFormLayout(limitsPage);
        tabs->addTab(limitsPage, tr("Limits"));
        const auto limitField = [&params, &limits, limitsForm, limitsPage](const QString &label, const QString &key,
            const QString &suffix, const int minimum)
        {
            auto *field = new QSpinBox(limitsPage);
            field->setRange(minimum, (std::numeric_limits<int>::max)());
            field->setSuffix(suffix);
            field->setValue(params.value(key).toInt(minimum));
            limitsForm->addRow(label, field);
            limits.insert(key, field);
        };
        limitField(tr("Upload limit:"), u"upload_limit"_s, tr(" B/s"), -1);
        limitField(tr("Download limit:"), u"download_limit"_s, tr(" B/s"), -1);
        ratio = new QDoubleSpinBox(limitsPage);
        ratio->setRange(-2, (std::numeric_limits<int>::max)());
        ratio->setDecimals(3);
        ratio->setValue(params.value(u"ratio_limit"_s).toDouble(-2));
        limitsForm->addRow(tr("Share ratio limit:"), ratio);
        limitField(tr("Seeding time limit:"), u"seeding_time_limit"_s, tr(" min"), -2);
        limitField(tr("Inactive seeding time limit:"), u"inactive_seeding_time_limit"_s, tr(" min"), -2);
        choices.insert(u"share_limits_mode"_s, choiceField(limitsForm, tr("Combine share limits:"), u"share_limits_mode"_s, {},
            {{inherited, u"Default"_s}, {tr("Match any"), u"MatchAny"_s}, {tr("Match all"), u"MatchAll"_s}}, u"Default"_s));
        choices.insert(u"share_limit_action"_s, choiceField(limitsForm, tr("Share limit action:"), u"share_limit_action"_s, {},
            {{inherited, u"Default"_s}, {tr("Stop"), u"Stop"_s}, {tr("Remove"), u"Remove"_s}, {tr("Remove with content"), u"RemoveWithContent"_s},
                {tr("Enable super seeding"), u"EnableSuperSeeding"_s}}, u"Default"_s));
        auto *hint = new QLabel(tr("For share limits, −2 uses the default and −1 means unlimited. For transfer limits, −1 uses the default."), limitsPage);
        hint->setWordWrap(true);
        limitsForm->addRow(hint);
    }
    const auto readTorrentFields = [&]
    {
        QJsonObject result;
        for (auto it = textFields.cbegin(); it != textFields.cend(); ++it)
            result.insert(it.key(), it.value()->text());
        for (auto it = choices.cbegin(); it != choices.cend(); ++it)
        {
            const QVariant data = it.value()->currentData();
            result.insert(it.key(), data.isValid() ? QJsonValue::fromVariant(data) : QJsonValue(QJsonValue::Null));
        }
        if (expanded)
        {
            QStringList values;
            for (const QString &tag : tags->text().split(u',', Qt::SkipEmptyParts))
            {
                if (!tag.trimmed().isEmpty())
                    values.append(tag.trimmed());
            }
            values.removeDuplicates();
            result.insert(u"tags"_s, QJsonArray::fromStringList(values));
            result.insert(u"seed_mode"_s, seedMode->isChecked());
            result.insert(u"ratio_limit"_s, ratio->value());
            for (auto it = limits.cbegin(); it != limits.cend(); ++it)
                result.insert(it.key(), it.value()->value());
        }
        return result;
    };
    const QJsonObject initialTorrentFields = readTorrentFields();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    buttons->button(QDialogButtonBox::Save)->setAutoDefault(false);
    layout->addWidget(buttons);
    const auto update = [&]
    {
        bool valid = validRuleName(name->text()) && (existing || !m_rules.contains(name->text()));
        if (regex->isChecked())
            valid = valid && QRegularExpression(mustContain->text()).isValid() && QRegularExpression(mustNotContain->text()).isValid();
        for (const QString &line : feeds->toPlainText().split(u'\n', Qt::SkipEmptyParts))
        {
            const QUrl url(line.trimmed(), QUrl::StrictMode);
            valid = valid && url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty()
                && ((url.scheme() == u"http") || (url.scheme() == u"https"));
        }
        buttons->button(QDialogButtonBox::Save)->setEnabled(valid && (generation == m_generation) && available());
    };
    for (QLineEdit *edit : {name, mustContain, mustNotContain})
        connect(edit, &QLineEdit::textChanged, &dialog, update);
    connect(regex, &QCheckBox::toggled, &dialog, update);
    connect(feeds, &QPlainTextEdit::textChanged, &dialog, update);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    if ((dialog.exec() != QDialog::Accepted) || (generation != m_generation) || !available() || busy())
        return;
    const QString ruleName = name->text();
    if (!validRuleName(ruleName) || (!existing && m_rules.contains(ruleName)))
        return;
    QJsonArray affectedFeeds;
    QStringList uniqueFeeds;
    for (const QString &line : feeds->toPlainText().split(u'\n', Qt::SkipEmptyParts))
    {
        const QString url = line.trimmed();
        if (!uniqueFeeds.contains(url))
        {
            uniqueFeeds.append(url);
            affectedFeeds.append(url);
        }
    }
    QJsonObject fields {{u"enabled"_s, enabled->isChecked()}, {u"useRegex"_s, regex->isChecked()},
        {u"mustContain"_s, mustContain->text()}, {u"mustNotContain"_s, mustNotContain->text()},
        {u"episodeFilter"_s, episodes->text()}, {u"affectedFeeds"_s, affectedFeeds}};
    QJsonObject originalFields {{u"enabled"_s, baseline.value(u"enabled"_s).toBool()},
        {u"useRegex"_s, baseline.value(u"useRegex"_s).toBool()},
        {u"mustContain"_s, baseline.value(u"mustContain"_s).toString()},
        {u"mustNotContain"_s, baseline.value(u"mustNotContain"_s).toString()},
        {u"episodeFilter"_s, baseline.value(u"episodeFilter"_s).toString()}};
    fields.insert(u"smartFilter"_s, smart->isChecked()); fields.insert(u"ignoreDays"_s, ignoreDays->value()); fields.insert(u"priority"_s, priority->value());
    for (const auto &key : {u"smartFilter"_s, u"ignoreDays"_s, u"priority"_s})
        originalFields.insert(key, key == u"smartFilter" ? QJsonValue(baseline.value(key).toBool()) : QJsonValue(baseline.value(key).toInt()));
    QJsonObject patch;
    const QJsonObject currentTorrentFields = readTorrentFields();
    const QJsonObject draftTorrentFields = useDraft ? m_draft->patch.value(u"torrentParams"_s).toObject() : QJsonObject();
    QJsonObject torrentPatch = (useDraft && !existing) ? params : QJsonObject();
    for (auto it = currentTorrentFields.constBegin(); it != currentTorrentFields.constEnd(); ++it)
    {
        if ((it.value() != initialTorrentFields.value(it.key())) || draftTorrentFields.contains(it.key()))
            torrentPatch.insert(it.key(), it.value());
    }
    if (expanded && !torrentPatch.contains(u"use_auto_tmm"_s)
        && ((torrentPatch.contains(u"save_path"_s) && !savePath->text().isEmpty())
            || (torrentPatch.contains(u"download_path"_s) && !currentTorrentFields.value(u"download_path"_s).toString().isEmpty()))
        && !management->currentData().isValid())
    {
        torrentPatch.insert(u"use_auto_tmm"_s, false);
    }
    if (!torrentPatch.isEmpty())
        patch.insert(u"torrentParams"_s, torrentPatch);
    for (auto it = fields.begin(); it != fields.end(); ++it)
    {
        const bool unchangedFeeds = (it.key() == u"affectedFeeds")
            && (uniqueFeeds == feedURLs(baseline.value(it.key())));
        if (!existing || (!unchangedFeeds && ((it.key() == u"affectedFeeds") || (it.value() != originalFields.value(it.key())))))
        {
            patch.insert(it.key(), it.value());
        }
    }
    if (existing && patch.isEmpty())
        return;
    QJsonObject draftDefinition = fields;
    applyPatch(params, torrentPatch);
    draftDefinition.insert(u"torrentParams"_s, params);
    m_draft = RuleDraft {originalName, ruleName, patch, draftDefinition, expanded};
    updateControls();
    const auto result = QMessageBox::question(this, tr("Save remote RSS rule"),
        tr("Save rule \"%1\" on the remote server? An enabled rule can automatically download matching torrents.").arg(ruleName),
        QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
    if ((result != QMessageBox::Save) || (generation != m_generation) || !available() || busy())
        return;
    m_preparingSave = true;
    m_saveExisting = existing;
    m_saveExpanded = expanded;
    m_saveBaseline = baseline;
    m_savePatch = patch;
    m_saveName = ruleName;
    read(Operation::RSSRules);
    m_status->setText(tr("Checking the current RSS rule before saving…"));
}

void Remote::RSSRulesDialog::completeSave(const QJsonObject &rules)
{
    m_preparingSave = false;
    const auto configuration = [](QJsonObject rule)
    {
        rule.remove(u"lastMatch"_s);
        rule.remove(u"previouslyMatchedEpisodes"_s);
        return rule;
    };
    const QJsonObject latest = rules.value(m_saveName).toObject();
    const bool conflict = m_saveExisting
        ? (!rules.contains(m_saveName) || (configuration(latest) != configuration(m_saveBaseline)))
        : rules.contains(m_saveName);
    m_rules = rules;
    m_loaded = true;
    rebuildRules();
    if (conflict)
    {
        m_status->setText(tr("The RSS rule changed on the server while it was being edited. Use Restore draft to review your retained edits before saving."));
        updateControls();
        return;
    }
    // setRule replaces the complete rule, including server-owned matching history.
    // WebAPI has no conditional write: this narrows, but cannot close, the read/write race.
    QJsonObject definition = latest;
    QJsonObject fields = m_savePatch;
    const QJsonObject torrentPatch = fields.take(u"torrentParams"_s).toObject();
    applyPatch(definition, fields);
    if (!torrentPatch.isEmpty())
    {
        QJsonObject updated = torrentParams(latest);
        applyPatch(updated, torrentPatch);
        for (auto it = TORRENT_LEGACY_KEYS.cbegin(); it != TORRENT_LEGACY_KEYS.cend(); ++it)
        {
            if (torrentPatch.contains(it.key()) || (m_saveExpanded && !latest.contains(u"torrentParams"_s) && updated.contains(it.key())))
                definition.insert(it.value(), updated.value(it.key()));
        }
        if (m_saveExpanded)
            definition.insert(u"torrentParams"_s, updated);
    }
    submit(Operation::RSSSetRule, {{u"ruleName"_s, m_saveName},
        {u"ruleDef"_s, QString::fromUtf8(QJsonDocument(definition).toJson(QJsonDocument::Compact))}},
        Verification::Set, m_saveName, {}, m_savePatch);
}

void Remote::RSSRulesDialog::renameRule()
{
    const QString name = selectedName();
    if (!available() || busy() || !m_loaded || m_requiresReload || name.isEmpty() || !m_rules.contains(name))
        return;
    const quint64 generation = m_generation;
    QInputDialog dialog(this);
    dialog.setObjectName(u"remoteRSSRuleRenameDialog"_s);
    dialog.setWindowTitle(tr("Rename RSS rule"));
    dialog.setLabelText(tr("New rule name:"));
    dialog.setTextValue(name);
    if ((dialog.exec() != QDialog::Accepted) || (generation != m_generation) || !available() || busy())
        return;
    const QString newName = dialog.textValue();
    if (!validRuleName(newName) || (newName == name) || m_rules.contains(newName))
    {
        m_status->setText(tr("Choose a valid, unused rule name."));
        return;
    }
    submit(Operation::RSSRenameRule, {{u"ruleName"_s, name}, {u"newRuleName"_s, newName}}, Verification::Rename, name, newName);
}

void Remote::RSSRulesDialog::removeRule()
{
    const QString name = selectedName();
    if (!available() || busy() || !m_loaded || m_requiresReload || name.isEmpty() || !m_rules.contains(name))
        return;
    const quint64 generation = m_generation;
    const auto result = QMessageBox::question(this, tr("Delete RSS rule"),
        tr("Delete rule \"%1\" from the remote server?").arg(name), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if ((result != QMessageBox::Yes) || (generation != m_generation) || !available() || busy())
        return;
    submit(Operation::RSSRemoveRule, {{u"ruleName"_s, name}}, Verification::Remove, name);
}

void Remote::RSSRulesDialog::cloneRule()
{
    const QString sourceName = selectedName();
    if (!m_clone->isEnabled() || !m_rules.contains(sourceName))
        return;
    const quint64 generation = m_generation;
    QInputDialog dialog(this);
    dialog.setObjectName(u"remoteRSSRuleCloneDialog"_s);
    dialog.setWindowTitle(tr("Clone RSS rule"));
    dialog.setLabelText(tr("Name for the disabled copy:"));
    dialog.setTextValue(tr("%1 (copy)").arg(sourceName));
    if ((dialog.exec() != QDialog::Accepted) || (generation != m_generation) || !m_clone->isEnabled())
        return;
    const QString cloneName = dialog.textValue();
    if (!validRuleName(cloneName) || m_rules.contains(cloneName))
    {
        m_status->setText(tr("Choose a valid, unused rule name."));
        return;
    }
    submit(Operation::RSSCloneRule, {{u"sourceName"_s, sourceName}, {u"cloneName"_s, cloneName}},
        Verification::Clone, sourceName, cloneName);
}

void Remote::RSSRulesDialog::importRules()
{
    if (!m_import->isEnabled())
        return;
    const quint64 generation = m_generation;
    const QString path = QFileDialog::getOpenFileName(this, tr("Import RSS rules"), {}, tr("JSON files (*.json)"));
    if (path.isEmpty() || (generation != m_generation) || !m_import->isEnabled())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        m_status->setText(tr("Unable to read RSS rules: %1").arg(file.errorString()));
        return;
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
    {
        m_status->setText(tr("Unable to read RSS rules: %1").arg(file.errorString()));
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(bytes);
    const QJsonObject rules = document.object();
    if (!document.isObject() || !validRules(rules))
    {
        m_status->setText(tr("Choose a valid qBittorrent RSS rules JSON file."));
        return;
    }
    if (rules.isEmpty())
    {
        m_status->setText(tr("The file contains no RSS rules."));
        return;
    }
    QStringList conflicts;
    for (auto it = rules.constBegin(); it != rules.constEnd(); ++it)
    {
        if (m_rules.contains(it.key()))
            conflicts.append(it.key());
    }
    QMessageBox confirmation(QMessageBox::Question, tr("Import RSS rules"),
        tr("Import %n RSS rule(s) into the remote server? Same-name rules will be replaced. Enabled rules may start downloading automatically.",
            nullptr, static_cast<int>(rules.size())), QMessageBox::Yes | QMessageBox::Cancel, this);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::Cancel);
    if (!conflicts.isEmpty())
    {
        confirmation.setInformativeText(tr("%n rule name(s) already exist on the server.", nullptr,
            static_cast<int>(conflicts.size())));
        confirmation.setDetailedText(conflicts.join(u'\n'));
    }
    if ((confirmation.exec() != QMessageBox::Yes) || (generation != m_generation) || !m_import->isEnabled())
        return;
    submit(Operation::RSSImportRules, {}, Verification::Import, {}, {}, rules, bytes);
}

void Remote::RSSRulesDialog::exportRules()
{
    if (!m_export->isEnabled())
        return;
    const quint64 generation = m_generation;
    const QString path = QFileDialog::getSaveFileName(this, tr("Export RSS rules"), u"rss-downloader-rules.json"_s,
        tr("JSON files (*.json)"));
    if (path.isEmpty() || (generation != m_generation) || !m_export->isEnabled())
        return;
    m_exportPath = path;
    m_status->setText(tr("Exporting RSS rules…"));
    read(Operation::RSSExportRules);
}

void Remote::RSSRulesDialog::previewMatches()
{
    if (!m_preview->isEnabled())
        return;
    m_previewName = selectedName();
    m_status->setText(tr("Reading matching RSS articles…"));
    read(Operation::RSSMatchingArticles, {{u"ruleName"_s, m_previewName}});
}

void Remote::RSSRulesDialog::showMatches(const QJsonValue &value)
{
    const QJsonObject matches = value.toObject();
    bool valid = value.isObject();
    for (auto it = matches.constBegin(); valid && (it != matches.constEnd()); ++it)
    {
        const QJsonArray articles = it.value().toArray();
        valid = it.value().isArray() && std::all_of(articles.cbegin(), articles.cend(), [](const QJsonValue &article)
        {
            return article.isString();
        });
    }
    if (!valid)
    {
        m_status->setText(tr("The server returned invalid matching articles."));
        return;
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(u"remoteRSSMatchingArticlesDialog"_s);
    dialog->setWindowTitle(tr("Matching RSS articles"));
    dialog->resize(580, 360);
    auto *layout = new QVBoxLayout(dialog);
    auto *heading = new QLabel(tr("Matches for the saved rule “%1”").arg(m_previewName), dialog);
    heading->setTextFormat(Qt::PlainText);
    heading->setWordWrap(true);
    layout->addWidget(heading);
    if (matches.isEmpty())
    {
        layout->addWidget(new QLabel(tr("No matching articles."), dialog));
        layout->addStretch();
    }
    else
    {
        auto *list = new QTreeWidget(dialog);
        list->setObjectName(u"rssMatchingArticles"_s);
        list->setHeaderHidden(true);
        for (auto it = matches.constBegin(); it != matches.constEnd(); ++it)
        {
            auto *feed = new QTreeWidgetItem(list, {it.key()});
            for (const QJsonValue &title : it.value().toArray())
                new QTreeWidgetItem(feed, {title.toString()});
        }
        list->expandAll();
        layout->addWidget(list);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    m_status->clear();
    dialog->open();
}

void Remote::RSSRulesDialog::submit(const Operation operation, const QMap<QString, QString> &parameters,
    const Verification verification, const QString &name, const QString &newName, const QJsonObject &expectedPatch,
    const QByteArray &upload)
{
    if (!available() || busy() || m_requiresReload)
        return;
    m_verification = verification;
    m_expectedName = name;
    m_expectedNewName = newName;
    m_expectedPatch = expectedPatch;
    m_status->setText(tr("Sending RSS rule change to the server…"));
    m_writeID = (operation == Operation::RSSImportRules)
        ? m_connection->importRSSRules(upload) : m_connection->submit(operation, parameters);
    updateControls();
}

bool Remote::RSSRulesDialog::verify(const QJsonObject &rules) const
{
    switch (m_verification)
    {
    case Verification::Set:
    {
        if (!rules.value(m_expectedName).isObject())
            return false;
        const QJsonObject actual = rules.value(m_expectedName).toObject();
        for (auto it = m_expectedPatch.begin(); it != m_expectedPatch.end(); ++it)
        {
            if (it.key() == u"torrentParams")
            {
                if (!matchesTorrentPatch(torrentParams(actual), it.value().toObject()))
                    return false;
            }
            else if (actual.value(it.key()) != it.value())
                return false;
        }
        return true;
    }
    case Verification::Rename:
        return !rules.contains(m_expectedName) && rules.value(m_expectedNewName).isObject();
    case Verification::Remove:
        return !rules.contains(m_expectedName);
    case Verification::Clone:
    {
        const QJsonObject clone = rules.value(m_expectedNewName).toObject();
        return rules.contains(m_expectedName) && !clone.value(u"enabled"_s).toBool(true)
            && clone.value(u"lastMatch"_s).toString().isEmpty()
            && jsonStrings(clone.value(u"previouslyMatchedEpisodes"_s)).isEmpty();
    }
    case Verification::Import:
        for (auto it = m_expectedPatch.constBegin(); it != m_expectedPatch.constEnd(); ++it)
        {
            if (!rules.value(it.key()).isObject())
                return false;
            const QJsonObject actual = rules.value(it.key()).toObject();
            const QJsonObject expected = it.value().toObject();
            if (!matchesTorrentPatch(torrentParams(actual), torrentParams(expected)))
                return false;
            for (auto field = expected.constBegin(); field != expected.constEnd(); ++field)
            {
                // Match configuration, allowing server-owned history to advance and
                // legacy torrent parameters to be returned in their nested form.
                if ((field.key() == u"torrentParams") || (field.key() == u"lastMatch")
                    || (field.key() == u"previouslyMatchedEpisodes")
                    || TORRENT_LEGACY_KEYS.values().contains(field.key()))
                    continue;
                if (field.key() == u"affectedFeeds")
                {
                    QStringList found = feedURLs(actual.value(field.key()));
                    QStringList wanted = feedURLs(field.value());
                    found.sort();
                    wanted.sort();
                    if (found != wanted)
                        return false;
                }
                else if (actual.value(field.key()) != field.value())
                    return false;
            }
        }
        return true;
    case Verification::None:
        return true;
    }
    return false;
}
