// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include "releasesbom.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>

using namespace Qt::Literals::StringLiterals;

static void initializeSbomResources()
{
    Q_INIT_RESOURCE(qbitra_legal);
}

Remote::ReleaseSbom::ReleaseSbom(const QByteArray &json)
    : m_document {QJsonDocument::fromJson(json).object()}
{
}

Remote::ReleaseSbom Remote::ReleaseSbom::embedded()
{
    initializeSbomResources();
    QFile file(u":/qbitra/legal/Qbitra.spdx.json"_s);
    if (!file.open(QIODevice::ReadOnly))
        return ReleaseSbom({});
    return ReleaseSbom(file.readAll());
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
    QString projectLicense;
    QString translationsLicense;
    for (const auto &value : packages())
    {
        const auto package = value.toObject();
        const QString id = package.value(u"SPDXID"_s).toString();
        if (id == u"SPDXRef-Package-Qbitra")
            projectLicense = package.value(u"licenseConcluded"_s).toString();
        else if (id == u"SPDXRef-Package-QtTranslations")
            translationsLicense = package.value(u"licenseConcluded"_s).toString();
    }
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
