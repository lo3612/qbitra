// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "webapisupportwidget.h"

#include <algorithm>
#include <utility>

#include <QCollator>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStringList>
#include <QTextBrowser>
#include <QTextOption>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "apicompatibilitycatalog.h"
#include "qbitra_upstream.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    enum Column
    {
        FunctionColumn,
        RouteColumn,
        RequirementColumn,
        UseColumn,
        ColumnCount
    };

    enum ItemRole
    {
        SearchRole = Qt::UserRole,
        DetailsRole
    };

    QString endpoint(const std::optional<Remote::APIProfile> &profile, const std::optional<Remote::Operation> operation)
    {
        return (profile && operation) ? profile->endpoint(*operation).value_or(QString()) : QString();
    }
}

Remote::WebAPISupportWidget::WebAPISupportWidget(QWidget *parent)
    : QWidget(parent)
    , m_filter {new QLineEdit(this)}
    , m_count {new QLabel(this)}
    , m_table {new QTreeWidget(this)}
    , m_details {new QTextBrowser(this)}
{
    setObjectName(u"webAPISupport"_s);
    auto *layout = new QVBoxLayout(this);

    auto *summary = new QLabel(this);
    summary->setObjectName(u"webAPISupportSummary"_s);
    summary->setWordWrap(true);
    summary->setTextFormat(Qt::PlainText);
    summary->setText(tr("Stable reference: qBittorrent %1 / WebAPI %2.")
        .arg(QStringLiteral(QBITRA_REFERENCE_VERSION), QStringLiteral(QBITRA_REFERENCE_WEBAPI))
        + u'\n' + tr("Legacy: 3.2.x–3.3.x (integer API 2–15) and 4.0.0–4.0.4 (15–17) offer basic management. Modern: 4.1+ / WebAPI 2.x, with per-operation requirements.")
        + u'\n' + tr("WebAPI 2.17.0 is not validated. Reading optional engineFullName does not imply support for new endpoints or authentication."));
    layout->addWidget(summary);

    auto *filterRow = new QHBoxLayout;
    auto *filterLabel = new QLabel(tr("&Filter:"), this);
    filterLabel->setBuddy(m_filter);
    filterRow->addWidget(filterLabel);
    m_filter->setObjectName(u"webAPISupportFilter"_s);
    m_filter->setPlaceholderText(tr("Endpoint, feature, or version"));
    m_filter->setClearButtonEnabled(true);
    filterRow->addWidget(m_filter, 1);
    m_count->setTextFormat(Qt::PlainText);
    filterRow->addWidget(m_count);
    layout->addLayout(filterRow);

    m_table->setObjectName(u"webAPISupportTable"_s);
    m_table->setAccessibleName(tr("WebAPI support list"));
    m_table->setColumnCount(ColumnCount);
    m_table->setHeaderLabels({tr("Function"), tr("Reference route"), tr("Client requirement"), tr("Client use")});
    m_table->setRootIsDecorated(false);
    m_table->setUniformRowHeights(true);
    m_table->setAllColumnsShowFocus(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setTextElideMode(Qt::ElideMiddle);
    m_table->header()->setSectionsMovable(false);
    m_table->header()->setStretchLastSection(false);
    m_table->header()->setSectionResizeMode(FunctionColumn, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(RouteColumn, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(RequirementColumn, QHeaderView::Stretch);
    m_table->header()->setSectionResizeMode(UseColumn, QHeaderView::ResizeToContents);

    m_details->setObjectName(u"webAPISupportDetails"_s);
    m_details->setAccessibleName(tr("Selected WebAPI entry and compatibility notes"));
    m_details->setOpenLinks(false);
    m_details->setOpenExternalLinks(false);
    m_details->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_details->setTabChangesFocus(true);
    m_details->setFocusPolicy(Qt::StrongFocus);
    m_details->setLineWrapMode(QTextEdit::WidgetWidth);
    m_details->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(m_table);
    splitter->addWidget(m_details);
    splitter->setChildrenCollapsible(false);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);

    auto *liveNote = new QLabel(tr("For your connection, see Help > Server capabilities."), this);
    liveNote->setTextFormat(Qt::PlainText);
    liveNote->setWordWrap(true);
    layout->addWidget(liveNote);

    setFocusProxy(m_filter);
    setTabOrder(m_filter, m_table);
    setTabOrder(m_table, m_details);
    connect(m_filter, &QLineEdit::textChanged, this, &WebAPISupportWidget::filterRows);
    connect(m_table, &QTreeWidget::currentItemChanged, this, &WebAPISupportWidget::updateDetails);
    populateTable();
    filterRows();
}

void Remote::WebAPISupportWidget::populateTable()
{
    const auto reference = APIProfile::fromVersions(QStringLiteral(QBITRA_REFERENCE_VERSION),
        QStringLiteral(QBITRA_REFERENCE_WEBAPI));
    constexpr int firstLegacyAPI = 2;
    constexpr int lastLegacyAPI = 17;
    QList<std::optional<APIProfile>> legacyProfiles;
    for (int api = firstLegacyAPI; api <= lastLegacyAPI; ++api)
    {
        // Evaluate the client's integer API gates, not a release-to-API mapping.
        const QString application = (api <= 15) ? u"3.3.16"_s : u"4.0.4"_s;
        legacyProfiles.append(APIProfile::fromVersions(application, QString::number(api)));
    }
    const auto olderV2 = APIProfile::fromVersions(u"4.6.7"_s, u"2.9.2"_s);

    // Include the workflow vocabulary used in the live capabilities view as search aliases.
    QHash<Operation, QStringList> featureKeywords;
    for (const auto &feature : serverCapabilityCatalog())
    {
        if (feature.operation)
            featureKeywords[*feature.operation] << feature.name << feature.description;
    }

    const auto addRow = [&](const APICapabilityEntry &entry, const QString &use, const QStringList &related = {})
    {
        const QString referencePath = endpoint(reference, entry.operation);
        QStringList keywords {entry.category, entry.name, entry.requirement, entry.description, use, referencePath};
        keywords.append(related);
        const QString title = u"%1 — %2"_s.arg(entry.category, entry.name);
        QStringList details {title, tr("%1 · Requirement: %2").arg(use, entry.requirement)};
        if (entry.operation)
        {
            const auto routeText = [this, &entry](const std::optional<APIProfile> &profile, const QString &path)
            {
                if (path.isEmpty())
                    return tr("No route");
                if ((entry.feature && !profile->supports(*entry.feature))
                    || (entry.legacyFeature && (profile->family() == APIFamily::Legacy)
                        && !profile->supportsLegacy(*entry.legacyFeature)))
                    return tr("%1 (feature not enabled)").arg(path);
                return path;
            };
            details << tr("Reference route: %1").arg(routeText(reference, referencePath));
            int rangeStart = firstLegacyAPI;
            QString previousText;
            const auto appendRange = [&](const int end)
            {
                const QString versions = (rangeStart == end) ? QString::number(end)
                    : u"%1–%2"_s.arg(rangeStart).arg(end);
                const QString line = tr("Legacy API %1: %2").arg(versions, previousText);
                details << line;
                keywords << line;
            };
            for (int api = firstLegacyAPI; api <= lastLegacyAPI; ++api)
            {
                const auto &profile = legacyProfiles.at(api - firstLegacyAPI);
                const QString path = endpoint(profile, entry.operation);
                const QString text = routeText(profile, path);
                if ((api > firstLegacyAPI) && (text != previousText))
                {
                    appendRange(api - 1);
                    rangeStart = api;
                }
                previousText = text;
                keywords << path;
            }
            appendRange(lastLegacyAPI);

            const QString oldPath = endpoint(olderV2, entry.operation);
            if (!oldPath.isEmpty() && (oldPath != referencePath))
            {
                const QString alias = tr("qBittorrent 4.x WebAPI alias: %1").arg(routeText(olderV2, oldPath));
                details << alias;
                keywords << alias;
            }
        }
        details << QString() << entry.description;

        auto *item = new QTreeWidgetItem(m_table, {entry.name, referencePath, entry.requirement, use});
        item->setToolTip(FunctionColumn, title);
        item->setToolTip(RouteColumn, referencePath);
        item->setToolTip(RequirementColumn, entry.requirement);
        item->setToolTip(UseColumn, use);
        item->setData(FunctionColumn, SearchRole, keywords.join(u'\n'));
        item->setData(FunctionColumn, DetailsRole, details.join(u'\n'));
    };

    const QCollator collator;
    const auto sortedBefore = [&collator](const auto &first, const auto &second)
    {
        const int categoryOrder = collator.compare(first.category, second.category);
        return (categoryOrder != 0) ? (categoryOrder < 0) : (collator.compare(first.name, second.name) < 0);
    };
    auto endpoints = apiEndpointCatalog();
    std::stable_sort(endpoints.begin(), endpoints.end(), sortedBefore);
    auto parameters = apiParameterCatalog();
    std::stable_sort(parameters.begin(), parameters.end(), sortedBefore);

    QHash<Operation, QList<const APICapabilityEntry *>> parametersByOperation;
    for (const auto &parameter : std::as_const(parameters))
    {
        if (parameter.operation)
            parametersByOperation[*parameter.operation].append(&parameter);
    }
    const QString parameterUse = tr("Parameter / response");
    for (const auto &entry : std::as_const(endpoints))
    {
        QString use;
        switch (entry.usage)
        {
        case APIEndpointUsage::UserFacing: use = tr("GUI"); break;
        case APIEndpointUsage::Internal: use = tr("Internal"); break;
        case APIEndpointUsage::DeclaredOnly: use = tr("Not used"); break;
        }
        addRow({entry.category, entry.name, {}, entry.requirement, entry.description, entry.operation, std::nullopt},
            use, featureKeywords.value(entry.operation));
        const auto related = parametersByOperation.take(entry.operation);
        for (const auto *parameter : related)
            addRow(*parameter, parameterUse);
    }
    for (const auto &parameter : std::as_const(parameters))
    {
        if (!parameter.operation || parametersByOperation.contains(*parameter.operation))
            addRow(parameter, parameterUse);
    }
}

void Remote::WebAPISupportWidget::filterRows()
{
    const QSignalBlocker blocker(m_table);
    const QString query = m_filter->text().trimmed();
    QTreeWidgetItem *first = nullptr;
    int visible = 0;
    const int total = m_table->topLevelItemCount();
    for (int i = 0; i < total; ++i)
    {
        auto *item = m_table->topLevelItem(i);
        const bool matches = query.isEmpty() || item->data(FunctionColumn, SearchRole).toString().contains(query, Qt::CaseInsensitive);
        item->setHidden(!matches);
        if (matches)
        {
            if (!first)
                first = item;
            ++visible;
        }
    }
    m_count->setText(u"%1 / %2"_s.arg(visible).arg(total));
    const QString countDescription = tr("%L1 of %L2 entries shown").arg(visible).arg(total);
    m_count->setAccessibleName(countDescription);
    m_count->setToolTip(countDescription);
    if (!m_table->currentItem() || m_table->currentItem()->isHidden())
        m_table->setCurrentItem(first);
    updateDetails();
}

void Remote::WebAPISupportWidget::updateDetails()
{
    const auto *item = m_table->currentItem();
    const QString selection = (item && !item->isHidden()) ? item->data(FunctionColumn, DetailsRole).toString()
        : tr("No matching entries. Clear or change the filter.");
    m_details->setPlainText(selection + u"\n\n"_s
        + tr("This offline guide makes no requests. Version gates are not test results; permissions, server settings and installed plugins can limit availability.")
        + u"\n\n"_s + tr("Automated fixtures cover selected protocol boundaries, not every real release. The 5.3.1 live smoke was partial: 11 checks passed, 2 did not pass and 2 groups were unverified. See the upstream reference notes for details; do not interpret these results as full compatibility."));
}
