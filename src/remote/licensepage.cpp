// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include "licensepage.h"
#include "legalcontent.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTextDocument>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <utility>

using namespace Qt::Literals::StringLiterals;

namespace
{
    QStringList licenseIds(const QString &expression)
    {
        QStringList result;
        static const QRegularExpression token(u"[A-Za-z0-9][A-Za-z0-9.+-]*"_s);
        auto matches = token.globalMatch(expression);
        while (matches.hasNext())
        {
            const QString id = matches.next().captured();
            if ((id != u"AND") && (id != u"OR") && (id != u"WITH") && !result.contains(id))
                result.append(id);
        }
        return result;
    }

    QString documentLink(const QString &path, const QString &label)
    {
        return u"<a href=\"qrc:/qbitra/legal/%1\">%2</a>"_s.arg(path.toHtmlEscaped(), label.toHtmlEscaped());
    }
}

Remote::LicensePage::LicensePage(QWidget *parent)
    : LicensePage(ReleaseSbom::embedded(), parent)
{
}

Remote::LicensePage::LicensePage(const ReleaseSbom &sbom, QWidget *parent)
    : LicensePage(sbom, {}, parent)
{
}

Remote::LicensePage::LicensePage(const ReleaseSbom &sbom, DocumentReader reader, QWidget *parent)
    : QWidget(parent)
    , m_sbom {sbom}
    , m_summary {new QTextBrowser(this)}
    , m_details {new QTextBrowser(this)}
    , m_components {new QTreeWidget(this)}
    , m_reader {new QTextBrowser(this)}
    , m_filter {new QLineEdit(this)}
    , m_documentReader {reader ? std::move(reader) : readLegalDocument}
    , m_documentFeedback {new QLabel(this)}
    , m_copyPath {new QPushButton(documentCopyActionText(DocumentCopyMode::ResourcePath), this)}
{
    for (auto *browser : {m_summary, m_details, m_reader})
        browser->setDocument(new LegalDocument(browser));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_components->setAccessibleName(tr("Release components"));
    m_components->setHeaderLabels({tr("Component"), tr("SPDX ID"), tr("Applicable license")});
    m_components->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_components->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_reader->setAccessibleName(tr("License full text"));
    m_reader->setObjectName(u"textBrowserLicense"_s);
    m_summary->setAccessibleName(tr("Release license summary and source code"));
    m_summary->setHtml(m_sbom.releaseLicenseSummary()
        + u"<p><a href=\"doc/distribution.md\">%1</a><br>"
          u"<a href=\"qbitra:credits/summary\">%2</a> · "
          u"<a href=\"qbitra:credits/third-party\">%3</a></p>"_s.arg(
            tr("Get corresponding source code").toHtmlEscaped(), tr("Authors and Credits").toHtmlEscaped(),
            tr("Third-party artwork and components").toHtmlEscaped()));
    m_summary->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
    m_summary->setMaximumHeight(fontMetrics().lineSpacing() * 6);
    m_details->setAccessibleName(tr("Component details and license links"));
    layout->addWidget(m_summary);
    m_filter->setAccessibleName(tr("Filter components by SPDX ID or license ID"));
    m_filter->setPlaceholderText(tr("Filter by SPDX ID or license ID"));
    layout->addWidget(m_filter);
    auto *splitter = new QSplitter(this);
    splitter->addWidget(m_components);
    auto *reading = new QSplitter(Qt::Vertical, splitter);
    reading->addWidget(m_details);
    reading->addWidget(m_reader);
    reading->setStretchFactor(0, 1);
    reading->setStretchFactor(1, 1);
    splitter->addWidget(reading);
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 3);
    layout->addWidget(splitter, 1);
    m_documentFeedback->setTextFormat(Qt::PlainText);
    m_documentFeedback->setWordWrap(true);
    m_documentFeedback->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_documentFeedback->setAccessibleName(tr("Document availability"));
    m_copyPath->setAccessibleName(documentCopyActionText(DocumentCopyMode::ResourcePath));
    layout->addWidget(m_documentFeedback);
    layout->addWidget(m_copyPath);
    m_feedback.attach(m_documentFeedback, m_copyPath);
    m_feedback.hide();
    connect(m_copyPath, &QPushButton::clicked, this, [this]
    {
        QGuiApplication::clipboard()->setText(m_resourcePath);
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &query)
    {
        QTreeWidgetItem *first = nullptr;
        for (int row = 0; row < m_components->topLevelItemCount(); ++row)
        {
            auto *group = m_components->topLevelItem(row);
            bool visible = false;
            for (int child = 0; child < group->childCount(); ++child)
            {
                auto *item = group->child(child);
                const ReleaseComponent component = m_sbom.component(item->text(1));
                const bool matches = item->text(1).contains(query, Qt::CaseInsensitive)
                    || item->text(2).contains(query, Qt::CaseInsensitive)
                    || component.licenseDeclared.contains(query, Qt::CaseInsensitive);
                item->setHidden(!matches);
                visible |= matches;
                if (matches && !first)
                    first = item;
            }
            group->setHidden(!visible);
        }
        if (!m_components->currentItem() || m_components->currentItem()->isHidden())
            m_components->setCurrentItem(first);
    });
    for (auto *browser : {m_summary, m_details, m_reader})
    {
        browser->setOpenLinks(false);
        browser->setOpenExternalLinks(false);
        connect(browser, &QTextBrowser::anchorClicked, this, [this, browser](const QUrl &url)
        {
            if (openLicense(url))
                return;
            emit documentLinkRequested(browser, url);
        });
    }
    connect(m_components, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item)
    {
        showComponent(item);
    });
    QHash<QString, QTreeWidgetItem *> groups;
    for (const ReleaseComponent &component : m_sbom.components())
    {
        if (!groups.contains(component.groupKey))
        {
            auto *item = new QTreeWidgetItem(m_components,
                {component.groupKey.isEmpty() ? tr("Other components") : component.group});
            item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
            groups.insert(component.groupKey, item);
        }
        auto *item = new QTreeWidgetItem(groups.value(component.groupKey),
            {component.name, component.id, component.licenseConcluded});
        item->setData(0, Qt::UserRole, component.id);
    }
    m_components->expandAll();
    resetSelection();
}

QList<QWidget *> Remote::LicensePage::keyboardControls() const
{
    QList<QWidget *> controls {m_summary, m_filter, m_components, m_details, m_reader};
    if (m_feedback.isVisible())
        controls.append(m_copyPath);
    return controls;
}

QTextBrowser *Remote::LicensePage::documentReader() const
{
    return m_reader;
}

void Remote::LicensePage::resetSelection()
{
    m_filter->clear();
    if (m_components->topLevelItemCount() && m_components->topLevelItem(0)->childCount())
    {
        auto *item = m_components->topLevelItem(0)->child(0);
        m_components->setCurrentItem(item);
        showComponent(item);
    }
    else
        showComponent(nullptr);
}

QString Remote::LicensePage::licenseLink(const QString &id) const
{
    const ReleaseLicense license = m_sbom.license(id);
    const QString label = tr("Full text: %1").arg(id);
    if (license.mapped && !license.documentPath.isEmpty())
        return documentLink(license.documentPath, label);
    if (license.hasExtractedText)
        return u"<a href=\"qbitra:license/%1\">%2</a>"_s.arg(id.toHtmlEscaped(), label.toHtmlEscaped());
    return documentLink(u"LICENSES/"_s + id + u".txt"_s, label);
}

bool Remote::LicensePage::openComponent(const QUrl &url)
{
    if (!url.isValid() || (url.scheme() != u"qbitra") || !url.authority().isEmpty()
        || (url.path(QUrl::FullyEncoded) != u"component") || url.hasFragment())
        return false;
    const auto query = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
    if ((query.size() != 1) || (query.first().first != u"spdx"))
        return false;
    const QString id = query.first().second;
    static const QRegularExpression spdxId(u"\\ASPDXRef-[A-Za-z0-9.-]+\\z"_s);
    if (!spdxId.match(id).hasMatch() || !m_sbom.containsComponent(id))
        return false;
    const auto matches = m_components->findItems(id, Qt::MatchExactly | Qt::MatchRecursive, 1);
    if (matches.isEmpty() || !matches.first()->parent())
        return false;
    m_filter->clear();
    auto *item = matches.first();
    item->parent()->setExpanded(true);
    m_components->setCurrentItem(item);
    m_components->scrollToItem(item);
    showComponent(item);
    return true;
}

bool Remote::LicensePage::openLicense(const QUrl &url)
{
    if (!url.isValid() || (url.scheme() != u"qbitra") || !url.authority().isEmpty()
        || !url.path().startsWith(u"license/") || url.hasQuery() || url.hasFragment())
        return false;
    const QString id = url.path().sliced(8);
    if (!m_sbom.containsLicense(id))
        return false;
    showLicense(id);
    return true;
}

void Remote::LicensePage::showLicense(const QString &id)
{
    if ((id == u"NOASSERTION") || (id == u"NONE"))
    {
        m_feedback.hide();
        m_reader->setPlainText(tr("No license assertion is made; consult the source information."));
        m_reader->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
        emit contentChanged();
        return;
    }
    const ReleaseLicense license = m_sbom.license(id);
    if (!license.mapped)
    {
        if (license.hasExtractedText)
        {
            m_reader->setPlainText(license.extractedText);
            m_reader->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/Qbitra.spdx.json"_s));
            m_feedback.hide();
            emit contentChanged();
            return;
        }
        const QString resource = u":/qbitra/legal/LICENSES/"_s + id + u".txt"_s;
        showUnavailable(resource, tr("No mapped document or extracted license text is available."));
        m_reader->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/Qbitra.spdx.json"_s));
        emit contentChanged();
        return;
    }
    const QString path = license.documentPath.isEmpty() ? (u"LICENSES/"_s + id + u".txt"_s)
        : license.documentPath;
    showDocument(QUrl(u"qrc:/qbitra/legal/"_s + path));
}

void Remote::LicensePage::showUnavailable(const QString &path, const QString &reason)
{
    m_resourcePath = path;
    const QString message = documentUnavailableMessage(path, reason);
    m_reader->setPlainText(message);
    m_feedback.show(message, DocumentCopyMode::ResourcePath);
}

void Remote::LicensePage::showDocument(const QUrl &url)
{
    const QString path = legalDocumentPath(m_reader->document()->baseUrl(), url);
    if (path.isEmpty())
    {
        emit documentLinkRequested(m_reader, url);
        return;
    }
    const LegalDocumentDisplay display = displayLegalDocument(m_reader, path, m_documentReader);
    m_resourcePath = display.resourcePath;
    if (!display.available)
        m_feedback.show(display.message, DocumentCopyMode::ResourcePath);
    else
        m_feedback.hide();
    if (url.hasFragment())
        m_reader->scrollToAnchor(url.fragment());
    emit contentChanged();
}

void Remote::LicensePage::showComponent(QTreeWidgetItem *item)
{
    m_feedback.hide();
    if (!item || !item->parent())
    {
        m_details->setPlainText(m_sbom.components().isEmpty()
            ? tr("No component information available: %1").arg(u":/qbitra/legal/Qbitra.spdx.json"_s)
            : tr("No matching components."));
        m_reader->setPlainText(tr("Select a component to read its license."));
        emit contentChanged();
        return;
    }
    const ReleaseComponent component = m_sbom.component(item->text(1));
    const QString id = component.id;
    const auto row = [](const QString &label, const QString &value)
    {
        return u"<p><b>%1:</b> %2</p>"_s.arg(label.toHtmlEscaped(), value.toHtmlEscaped());
    };
    QString html = u"<h3>%1</h3>"_s.arg(item->text(0).toHtmlEscaped())
        + u"<p>%1</p>"_s.arg(component.description.toHtmlEscaped())
        + row(tr("SPDX ID"), id) + row(tr("Applicable license (licenseConcluded)"), component.licenseConcluded)
        + u"<p><b>%1</b><br>"_s.arg(tr("Informal explanation (not legal text)").toHtmlEscaped());
    const QStringList applicable = licenseIds(component.licenseConcluded);
    for (const auto &license : applicable)
    {
        const QString explanation = m_sbom.license(license).explanation;
        html += (explanation.isEmpty() ? tr("License explanation unavailable: %1").arg(license)
            : license + u": "_s + explanation).toHtmlEscaped() + u"<br>"_s;
    }
    html += tr("AND requires all listed terms; OR offers alternatives. The original expression and English texts take precedence.").toHtmlEscaped() + u"</p>"_s
        + row(tr("Upstream declaration (licenseDeclared)"), component.licenseDeclared)
        + row(tr("Version"), component.version)
        + row(tr("Copyright"), component.copyright)
        + row(tr("Source"), component.downloadLocation)
        + row(tr("Source information"), component.sourceInfo);
    // 原始上游选项不冒充发行选择；有展示映射的未选项仍可阅读原文。
    const QStringList declared = licenseIds(component.licenseDeclared);
    for (const auto &license : declared)
    {
        const ReleaseLicense entry = m_sbom.license(license);
        if (!applicable.contains(license) && entry.mapped)
            html += u"<p>%1<br>%2</p>"_s.arg(
                QString(license + u": "_s + entry.explanation).toHtmlEscaped(),
                licenseLink(license));
    }
    for (const auto &license : applicable)
        if ((license != u"NOASSERTION") && (license != u"NONE"))
            html += u"<p>"_s + licenseLink(license) + u"</p>"_s;
    html += u"<p><b>%1</b></p>"_s.arg(tr("Source and attribution notices").toHtmlEscaped());
    for (const auto &path : component.documents)
        html += u"<p>"_s + documentLink(path, path) + u"</p>"_s;
    if (id == u"SPDXRef-Package-qBittorrent-Retained")
        html += u"<p><a href=\"qbitra:credits/acknowledgments\">%1</a><br>"
            u"<a href=\"qbitra:credits/translators\">%2</a></p>"_s.arg(
                tr("qBittorrent acknowledgments").toHtmlEscaped(), tr("qBittorrent translators").toHtmlEscaped());
    html += u"<p><b>%1</b></p>"_s.arg(tr("All license documents").toHtmlEscaped());
    for (const ReleaseLicense &license : m_sbom.licenses())
        html += licenseLink(license.id) + u"<br>"_s;
    m_details->setHtml(html);
    m_details->document()->setBaseUrl(QUrl(u"qrc:/qbitra/legal/"_s));
    if (!applicable.isEmpty())
        showLicense(applicable.first());
    else
        m_reader->setPlainText(tr("Select a component to read its license."));
    emit contentChanged();
}
