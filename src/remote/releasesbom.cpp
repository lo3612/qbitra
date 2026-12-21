// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include "releasesbom.h"

#include <algorithm>

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>

using namespace Qt::Literals::StringLiterals;

static void initializeSbomResources()
{
    Q_INIT_RESOURCE(qbitra_legal);
}

namespace
{
    QString displayText(const QString &key)
    {
        return key.isEmpty() ? QString()
            : QCoreApplication::translate("Remote::LicensePage", key.toUtf8().constData());
    }
}

Remote::ReleaseSbom::ReleaseSbom(const QByteArray &json)
    : m_document {QJsonDocument::fromJson(json).object()}
{
    buildPresentation();
}

Remote::ReleaseSbom Remote::ReleaseSbom::embedded()
{
    initializeSbomResources();
    QFile file(u":/qbitra/legal/Qbitra.spdx.json"_s);
    if (!file.open(QIODevice::ReadOnly))
        return ReleaseSbom({});
    return ReleaseSbom(file.readAll());
}

void Remote::ReleaseSbom::buildPresentation()
{
    initializeSbomResources();
    QFile file(u":/qbitra/legal/licensepresentation.json"_s);
    const QJsonObject presentationDocument = file.open(QIODevice::ReadOnly)
        ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();

    const QJsonObject componentMapping = presentationDocument.value(u"components"_s).toObject();
    for (const auto &value : packages())
    {
        const QJsonObject package = value.toObject();
        const QString id = package.value(u"SPDXID"_s).toString();
        const QJsonObject presentation = componentMapping.value(id).toObject();
        ReleaseComponent component;
        component.id = id;
        component.mapped = componentMapping.contains(id);
        component.rawName = package.value(u"name"_s).toString();
        const QString nameKey = presentation.value(u"name"_s).toString();
        const QString descriptionKey = presentation.value(u"description"_s).toString();
        component.name = !nameKey.isEmpty() ? displayText(nameKey)
            : (!component.rawName.isEmpty() ? component.rawName : id);
        component.groupKey = presentation.value(u"group"_s).toString();
        component.group = displayText(component.groupKey);
        component.description = displayText(descriptionKey);
        component.licenseConcluded = package.value(u"licenseConcluded"_s).toString();
        component.licenseDeclared = package.value(u"licenseDeclared"_s).toString();
        component.version = package.value(u"versionInfo"_s).toString();
        component.copyright = package.value(u"copyrightText"_s).toString();
        component.downloadLocation = package.value(u"downloadLocation"_s).toString();
        component.sourceInfo = package.value(u"sourceInfo"_s).toString();
        for (const auto &document : presentation.value(u"documents"_s).toArray())
            component.documents.append(document.toString());
        m_components.append(component);
        m_componentById.insert(id, component);
    }
    const auto order = [&componentMapping](const ReleaseComponent &component)
    {
        return componentMapping.value(component.id).toObject().value(u"order"_s).toInt(10000);
    };
    std::stable_sort(m_components.begin(), m_components.end(),
        [&order](const ReleaseComponent &left, const ReleaseComponent &right)
        {
            return order(left) < order(right);
        });

    QHash<QString, QString> extracted;
    for (const auto &value : m_document.value(u"hasExtractedLicensingInfos"_s).toArray())
    {
        const QJsonObject info = value.toObject();
        const QString id = info.value(u"licenseId"_s).toString();
        if (!id.isEmpty())
            extracted.insert(id, info.value(u"extractedText"_s).toString());
    }
    const QJsonObject licenseMapping = presentationDocument.value(u"licenses"_s).toObject();
    for (auto it = licenseMapping.begin(); it != licenseMapping.end(); ++it)
    {
        const QJsonObject entry = it.value().toObject();
        ReleaseLicense record;
        record.id = it.key();
        record.mapped = true;
        record.explanation = displayText(entry.value(u"explanation"_s).toString());
        record.documentPath = entry.value(u"document"_s).toString();
        if (extracted.contains(record.id))
        {
            record.hasExtractedText = true;
            record.extractedText = extracted.value(record.id);
        }
        m_licenses.append(record);
        m_licenseById.insert(record.id, record);
    }
    for (auto it = extracted.begin(); it != extracted.end(); ++it)
    {
        if (m_licenseById.contains(it.key()))
            continue;
        ReleaseLicense record;
        record.id = it.key();
        record.hasExtractedText = true;
        record.extractedText = it.value();
        m_licenseById.insert(record.id, record);
    }
}

QJsonArray Remote::ReleaseSbom::packages() const
{
    return m_document.value(u"packages"_s).toArray();
}

QJsonObject Remote::ReleaseSbom::document() const
{
    return m_document;
}

QString Remote::ReleaseSbom::releaseLicenseSummary() const
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("Remote::AboutDialog", text); };
    const QString projectLicense = component(u"SPDXRef-Package-Qbitra"_s).licenseConcluded;
    const QString translationsLicense = component(u"SPDXRef-Package-QtTranslations"_s).licenseConcluded;
    if (projectLicense.isEmpty() || translationsLicense.isEmpty())
        return tr("Release license information unavailable: %1").arg(u":/qbitra/legal/Qbitra.spdx.json"_s).toHtmlEscaped();
    const QString distribution = ((projectLicense == u"GPL-3.0-or-later") && (translationsLicense == u"GPL-3.0-only"))
        ? tr("Current distribution: GNU GPL version 3, without warranty.")
        : tr("Current distribution: see the release SBOM for applicable license terms.");
    return tr("Informal summary (not legal text)").toHtmlEscaped() + u"<br>"_s
        + distribution.toHtmlEscaped() + u"<br>"_s
        + tr("Qbitra-authored code: %1. Qt standard-control translations: %2. Other components retain their own terms.")
            .arg(projectLicense, translationsLicense).toHtmlEscaped();
}

QList<Remote::ReleaseComponent> Remote::ReleaseSbom::components() const
{
    return m_components;
}

Remote::ReleaseComponent Remote::ReleaseSbom::component(const QString &id) const
{
    const auto it = m_componentById.constFind(id);
    if (it != m_componentById.constEnd())
        return it.value();
    ReleaseComponent missing;
    missing.id = id;
    return missing;
}

bool Remote::ReleaseSbom::containsComponent(const QString &id) const
{
    return m_componentById.contains(id);
}

QList<Remote::ReleaseLicense> Remote::ReleaseSbom::licenses() const
{
    return m_licenses;
}

Remote::ReleaseLicense Remote::ReleaseSbom::license(const QString &id) const
{
    const auto it = m_licenseById.constFind(id);
    if (it != m_licenseById.constEnd())
        return it.value();
    ReleaseLicense missing;
    missing.id = id;
    return missing;
}

bool Remote::ReleaseSbom::containsLicense(const QString &id) const
{
    return m_licenseById.contains(id);
}
